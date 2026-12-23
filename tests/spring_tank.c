// SPDX-License-Identifier: GPL-3.0-or-later
// Host regression for hot input, wet headroom and WIDTH mono compatibility.
#include "../modules/pedal-effects/spring-tank.c"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void check_overload(double amplitude)
{
    const unsigned rate = 48000, block = 8, frequency = 3503, alias = 1491;
    const double radians = 6.283185307179586 / rate;
    Spring mono = {0}, wide = {0};
    uint8_t mono_controls[LLFX_PROCESS_BYTES] = {0};
    uint8_t wide_controls[LLFX_PROCESS_BYTES] = {0};
    double fundamental_re = 0, fundamental_im = 0, alias_re = 0, alias_im = 0;
    int32_t peak = 0;
    // WET=0 dB, DRY off, DECAY=2.2 s, DWELL=100%, TONE=100%.
    const uint64_t controls = 61u | 13u << 7 | 100u << 12 | 100u << 19;
    const uint64_t wide_values = controls | (uint64_t)100 << 26;
    for (unsigned i = 0; i < 5; ++i) {
        mono_controls[i] = controls >> (8*i);
        wide_controls[i] = wide_values >> (8*i);
    }
    assert(LLFX_HEADROOM == 1);

    for (unsigned at = 0; at < 3 * rate; at += block) {
        int32_t a[16], b[16];
        for (unsigned i = 0; i < block; ++i)
            a[2*i] = a[2*i+1] = amplitude * LLFX_FS * sin(radians * frequency * (at+i));
        memcpy(b, a, sizeof b);
        llfx_process(&mono, mono_controls, a, block);
        llfx_process(&wide, wide_controls, b, block);

        for (unsigned i = 0; i < block; ++i) {
            int32_t left = b[2*i], right = b[2*i+1];
            assert(a[2*i] == a[2*i+1]);
            assert(abs(left + right - 2 * a[2*i]) <= 2);
            if (abs(left) > peak) peak = abs(left);
            if (abs(right) > peak) peak = abs(right);
            if (at < 2 * rate) continue;
            double t = radians * (at + i);
            fundamental_re += left * cos(frequency * t);
            fundamental_im += left * sin(frequency * t);
            alias_re += left * cos(alias * t);
            alias_im += left * sin(alias * t);
        }
    }

    double signal = hypot(fundamental_re, fundamental_im);
    double fold = hypot(alias_re, alias_im);
    double rejection = 20 * log10(fold / signal);
    assert(signal > 0 && peak > LLFX_FS / 4 && peak < .93 * LLFX_FS);
    assert(rejection < -30);
    printf("SPRING at %.2f FS: wet peak %.3f FS, folded third %.1f dBc\n",
           amplitude, peak / (double)LLFX_FS, rejection);
}

int main(void)
{
    check_overload(.5);
    check_overload(.85);
    return 0;
}
