// SPDX-License-Identifier: GPL-3.0-only
// 48 kHz stereo impulse, 10 ms energy bins. Include one build at a time.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "schimverb.c"

enum { BINS = 2400, FRAMES = 480 };
static Reverb tank;

static double measure(unsigned decay, unsigned pitch, unsigned shimmer)
{
    uint8_t p[44] = {decay,65,50,pitch,shimmer,53,0,20,40,30,1};
    double energy[BINS] = {0}, low[2] = {0}, high[2] = {0};
    double first = 0, late = 0, lr = 0, ll = 0, rr = 0, peak = 0;
    memset(&tank, 0, sizeof(tank));
    for (unsigned bin = 0; bin < BINS; ++bin) {
        for (unsigned j = 0; j < FRAMES; j += 8) {
            int32_t x[16] = {0};
            if (!bin && !j) x[0] = x[1] = 8000000;
            llfx_process(&tank, p, x, 8);
            for (unsigned i = 0; i < 16; ++i) {
                unsigned ch = i & 1;
                double v = x[i] / 8000000.;
                peak = fmax(peak, fabs(v));
                if (bin < 50) first += v*v;
                if (bin >= 300 && bin < 400) late += v*v;
                if (bin >= 50 && bin < 200 && ch) {
                    double l = x[i-1] / 8000000.;
                    ll += l*l;
                    rr += v*v;
                    lr += l*v;
                }
                // Differenced 100 Hz and 1 kHz one-poles isolate the low mids.
                low[ch] += .013005 * (v - low[ch]);
                high[ch] += .122694 * (v - high[ch]);
                double mid = high[ch] - low[ch];
                energy[bin] += mid*mid;
            }
        }
    }
    for (int i = BINS-2; i >= 0; --i) energy[i] += energy[i+1];
    unsigned a = 0, b = 0;
    while (a < BINS && energy[a] > .316227766 * energy[0]) ++a;
    while (b < BINS && energy[b] > .003162278 * energy[0]) ++b;
    assert(a < b && b < BINS && first > 0 && ll > 0 && rr > 0);
    double rt = .03 * (b-a);
    printf("SCHIMVERB decay=%u st=%d shimmer=%u RT60=%.2fs early=%.2fdB late=%.2fdB corr=%.3f peak=%.3f\n",
           decay, (int)pitch-12, shimmer, rt, 10*log10(first), 10*log10(late),
           lr/sqrt(ll*rr), peak);
    return rt;
}

int main(void)
{
    double factory = measure(60,24,50);
    double plain = measure(60,24,0);
    double dark = measure(60,0,50);
    double short_tail = measure(15,24,50);
    double long_tail = measure(100,24,50);
    assert(short_tail < factory && long_tail > factory);
#ifndef BASELINE
    assert(factory >= 8 && plain >= 15 && dark >= 7);
    // The upper DECAY steps used to hit the gain ceiling in small rooms.
    for (unsigned size = 0; size <= 100; ++size) {
        float last = 0.f;
        for (unsigned d = 0; d <= 100; ++d) {
            uint8_t p[44] = {d, size};
            Control s = {0};
            update(&s, p);
            assert(s.gain > last && s.gain <= .9955f);
            last = s.gain;
        }
    }
#endif
}
