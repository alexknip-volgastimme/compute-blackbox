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
        for (unsigned c = 0; c <= 100; ++c) {
            uint8_t p[16] = {c, n, 100, 100, 12};
            configure(&s, p);
            double l = 0, r = 0;
            for (unsigned i = 0; i < n; ++i) {
                const Voice *v = &s.voice[i];
                double pos = n == 1 ? 1 : 1. - (i & ~1u)/(n - 1.);
                double target = c * pos;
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
    printf("Pitch step max error %.7f cent\n", worst);
    assert(worst < .0004);
}

static void routing(void)
{
    uint8_t p[16] = {100,9,100,0,12};
    Unison s = {0};
    int32_t x[16], original[16];
    for (int j = 0; j < 16; ++j) original[j] = (j&1) ? LLFX_BUS_FS-1-j : j-LLFX_BUS_FS;
    memcpy(x, original, sizeof(x));
    llfx_process(&s, p, x, 8);
    assert(!memcmp(x, original, sizeof(x)));
    for (int i = 0; i < 9; ++i)
        for (int j = 0; j < i; ++j) {
            assert(s.voice[i].phase != s.voice[j].phase);
        }
    p[3] = 100;
    memset(&s, 0, sizeof(s));
    for (int k = 0; k < 500; ++k) {
        for (int j = 0; j < 16; j += 2) {
            x[j] = k*1000+j;
            x[j+1] = -x[j];
        }
        llfx_process(&s,p,x,8);
        for (int j = 0; j < 16; ++j) assert(x[j] == 0);
    }
    p[2] = 0;
    for (int k = 0; k < 1200; ++k) {
        for (int j = 0; j < 16; ++j) x[j] = (j&1) ? k*500 : 10000;
        llfx_process(&s,p,x,8);
        if (k >= RAMP/8)
            for (int j = 0; j < 16; j += 2) assert(x[j] == x[j+1]);
    }
    assert(x[0]);
    p[1] = 1;
    for (int k = 0; k < RAMP/8; ++k) {
        p[2] = k;
        llfx_process(&s,p,x,8);
    }
    assert(s.live == 1);
    Voice dormant = s.voice[1];
    p[3] = 0;
    memcpy(x, original, sizeof(x));
    llfx_process(&s,p,x,8);
    assert(!memcmp(x,original,sizeof(x)));
    assert(!memcmp(&dormant,&s.voice[1],sizeof(dormant)));
}

static void level(void)
{
    // At every gain the common trim scales both paths, including pure dry.
    for (int mix = 0; mix <= 100; mix += 50) {
        for (int db = -12; db <= 12; ++db) {
            Unison s = {0};
            uint8_t p[16] = {0,1,100,mix,db+12};
            int32_t x[16];
            for (int k = 0; k < 150; ++k) {
                for (int j = 0; j < 16; ++j) x[j] = j&1 ? -200000 : 600000;
                llfx_process(&s,p,x,8);
            }
            double gain = pow(10., db/20.);
            double wet = mix == 50 ? sqrt(.5) : mix/100.;
            double dry = mix == 50 ? sqrt(.5) : 1.-wet;
            assert(fabs(x[0] - gain*(600000*dry + 200000*wet)) < 26.);
            assert(fabs(x[1] - gain*(-200000*dry + 200000*wet)) < 26.);
        }
    }
    Unison s = {0};
    uint8_t p[16] = {100,9,100,0,12};
    int32_t x[16];
    configure(&s,p);
    int prev = 1000000;
    for (int direction = 1; direction >= -1; direction -= 2) {
        p[4] = direction == 1 ? 24 : 12;
        for (int k = 0; k < RAMP/8; ++k) {
            for (int j = 0; j < 16; ++j) x[j] = 1000000;
            llfx_process(&s,p,x,8);
            for (int j = 0; j < 16; j += 2) {
                int delta = direction*(x[j]-prev);
                assert(delta > 0 && delta < 24000);
                prev = x[j];
            }
        }
    }
    assert(prev == 1000000);
    puts("LEVEL -12..+12 dB OK, MIX 0/50/100, smooth trim and exact unity");
}

static void wraps(void)
{
    // Continuity on a linear ramp. Simultaneous wrap and write-counter rollover.
    Unison s = {0};
    uint8_t p[16] = {100,8,100,100,12};
    configure(&s,p);
    s.write = UINT32_MAX-3;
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
    level();
    wraps();
    puts("UNISON host OK");
    return 0;
}
