// SPDX-License-Identifier: GPL-3.0-only
// Build with -DLLFX_SAMPLE_RATE=48000 -DLLFX_HEADROOM=1 -Isdk/llfx -lm.
#undef NDEBUG
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../modules/pedal-effects/unison.c"

static void grid(void)
{
    Unison s = {0};
    double worst = 0;
    for (unsigned n = 1; n <= 9; ++n) {
        for (unsigned d = 0; d <= 100; ++d) {
            for (unsigned c = 0; c <= 50; ++c) {
                uint8_t p[16] = {c, n, d, 100, 0, 100};
                configure(&s, p);
                double l = 0, r = 0;
                for (unsigned i = 0; i < n; ++i) {
                    const Voice *v = &s.voice[i];
                    double pos = n == 1 ? 1 : 1. - (i & ~1u)/(n - 1.);
                    double target = c * pow(pos, 1 + .02*d);
                    double sign = i & 1 ? -1 : 1;
                    double got = 1200 * log2(1 + sign * v->step / 4194304.);
                    worst = fmax(worst, fabs(got-sign*target));
                    if (!target) assert(v->step == 0);
                    if (i && (i & 1)) assert(v->target_l == s.voice[i-1].target_r);
                    if (i >= 2 && pos) assert((v->target_l == 0) != (s.voice[i-2].target_l == 0));
                    if (!pos || n == 1) assert(v->target_l == v->target_r);
                    l += v->target_l*v->target_l;
                    r += v->target_r*v->target_r;
                }
                assert(fabs(l-r) < 1e-6);
                assert(fabs(l - (n == 1 ? 1. : .89*.89)) < .00002);
            }
        }
    }
    printf("Pitch step max error %.7f cent\n", worst);
    assert(worst < .0004);
}

static void routing(void)
{
    uint8_t p[16] = {50,9,100,100,100,0};
    Unison s = {0};
    int32_t x[16], original[16];
    for (int j = 0; j < 16; ++j) original[j] = (j&1) ? LLFX_BUS_FS-1-j : j-LLFX_BUS_FS;
    memcpy(x, original, sizeof(x));
    llfx_process(&s, p, x, 8);
    assert(!memcmp(x, original, sizeof(x)));
    assert(s.choir == 576.f);
    for (int i = 0; i < 9; ++i)
        for (int j = 0; j < i; ++j) {
            assert(s.voice[i].spread != s.voice[j].spread);
            assert(s.voice[i].phase != s.voice[j].phase);
        }
    p[5] = 100;
    memset(&s, 0, sizeof(s));
    for (int k = 0; k < 500; ++k) {
        for (int j = 0; j < 16; j += 2) {
            x[j] = k*1000+j;
            x[j+1] = -x[j];
        }
        llfx_process(&s,p,x,8);
        for (int j = 0; j < 16; ++j) assert(x[j] == 0);
    }
    p[3] = p[4] = 0;
    for (int k = 0; k < 1200; ++k) {
        for (int j = 0; j < 16; ++j) x[j] = (j&1) ? k*500 : 10000;
        float old = s.choir;
        llfx_process(&s,p,x,8);
        assert(old >= s.choir && old-s.choir <= .5f);
        if (k >= RAMP/8)
            for (int j = 0; j < 16; j += 2) assert(x[j] == x[j+1]);
    }
    assert(s.choir == 0.f && x[0]);
    p[1] = 1;
    for (int k = 0; k < RAMP/8; ++k) {
        p[3] = k;
        llfx_process(&s,p,x,8);
    }
    assert(s.live == 1);
    Voice dormant = s.voice[1];
    p[5] = 0;
    memcpy(x, original, sizeof(x));
    llfx_process(&s,p,x,8);
    assert(!memcmp(x,original,sizeof(x)));
    assert(!memcmp(&dormant,&s.voice[1],sizeof(dormant)));
}

static void wraps(void)
{
    // Continuity on a linear ramp. Simultaneous wrap and write-counter rollover.
    Unison s = {0};
    uint8_t p[16] = {50,8,83,100,100,100};
    configure(&s,p);
    s.write = UINT32_MAX-3;
    s.choir = 576.f;
    for (unsigned i = 1; i <= 2048; ++i) s.ring[(s.write-i)&MASK] = (2048-i)*1000.f;
    for (unsigned i = 0; i < 8; ++i) s.voice[i].phase = 0u - s.voice[i].step;
    int32_t prev[2] = {0};
    for (int k = 0; k < 40; ++k) {
        int32_t x[16];
        for (int j = 0; j < 16; ++j) x[j] = (2048+k*8+j/2)*1000;
        llfx_process(&s,p,x,8);
        for (int j = 0; j < 16; ++j) {
            if (k || j >= 2) assert(fabs((double)x[j]-prev[j%2]) < 14000);
            prev[j%2] = x[j];
        }
        if (!k)
            for (int i = 0; i < 8; ++i) assert(s.voice[i].fade == FADE-7);
    }
    for (int i = 0; i < 8; ++i) assert(!s.voice[i].fade);
}

int main(void)
{
    grid();
    routing();
    wraps();
    puts("UNISON host OK");
    return 0;
}
