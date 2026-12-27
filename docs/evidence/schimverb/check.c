// SPDX-License-Identifier: GPL-3.0-only
// Build from the repository root with and without -DSCHIMVERB_F3.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "schimverb.c"

static Reverb a, b;
static const uint8_t defaults[44] = {60,65,50,24,50,53,61,20,40,30,1};

static double block(Reverb *r, uint8_t *p, int l, int right)
{
    int32_t pcm[32] = {l, right};
    llfx_process(r, p, pcm, 16);
    double e = 0;
    for (unsigned i = 0; i < 32; ++i) e += (double)pcm[i] * pcm[i];
    return e;
}

static double tail(unsigned pitch, unsigned size, unsigned bright, unsigned shimmer)
{
    uint8_t p[44];
    memcpy(p, defaults, sizeof(p));
    p[SIZE] = size;
    p[PITCH] = pitch;
    p[DECAY] = 100;
    p[TONE] = bright;
    p[SHIMMER] = shimmer;
    p[PRE] = 0;
    p[DEPTH] = bright ? 0 : 100;
    p[RATE] = 100;
    p[DRY] = 0;
    p[WET] = 61;
    p[LLFX_RESET] = 1;
    block(&a, p, 8000000, -3300000);
    p[LLFX_RESET] = 0;
    double start = 0, end = 0;
    for (unsigned i = 0; i < 36000; ++i) {
        double energy = block(&a, p, 0, 0);
        if (i >= 600 && i < 3600) start += energy;
        if (i >= 33000) end += energy;
    }
    assert(start > 0 && end < .1 * start);
    assert(isfinite(a.s.peak));
    return end / start;
}

int main(void)
{
    uint8_t p[44], q[44];
    memcpy(p, defaults, sizeof(p));
    memcpy(q, defaults, sizeof(q));
    p[SHIMMER] = 0;
    q[PITCH] = 12;
    for (unsigned i = 0; i < 5000; ++i) {
        int32_t x[32] = {0}, y[32] = {0};
        x[0] = y[0] = i ? 0 : 8000000;
        x[1] = y[1] = i ? 0 : -1234567;
        llfx_process(&a, p, x, 16);
        llfx_process(&b, q, y, 16);
        assert(!memcmp(x, y, sizeof(x)));
        if (!i) assert(x[0] == 8000000 && x[1] == -1234567);
    }
    Shift silent = {0};
    assert(!memcmp(&a.s.shift, &silent, sizeof(silent)));
    assert(!memcmp(&b.s.shift, &silent, sizeof(silent)));
    // Switch on a ringing tank, cross unison and fade out.
    p[DECAY] = 100;
    p[DRY] = 0;
    p[SHIMMER] = 100;
    for (int semitone = -12; semitone <= 12; ++semitone) {
        p[PITCH] = semitone + 12;
        double e = 0;
        for (unsigned i = 0; i < 300; ++i)
            e += block(&a, p, 0, 0);
        assert(e > 0 && isfinite(a.s.peak));
    }
    p[SHIMMER] = 0;
    for (unsigned i = 0; i < 400; ++i) block(&a, p, 0, 0);
    assert(!a.s.shift.amount);
    Shift stopped = a.s.shift;
    for (unsigned i = 0; i < 400; ++i) block(&a, p, 0, 0);
    assert(!memcmp(&a.s.shift, &stopped, sizeof(stopped)));
    double worst = 0;
    for (unsigned i = 0; i <= 24; ++i) {
        double ratio = tail(i, 100, 100, 100);
        if (ratio > worst) worst = ratio;
        ratio = tail(i, 0, 0, 50);
        if (ratio > worst) worst = ratio;
    }
    printf("state %zu, worst change in late energy %.2f dB\n", sizeof(a), 10 * log10(worst));

    // Poison a reused instance. A logical reset must invalidate all rings.
    memset(&a, 0x55, sizeof(a));
    memcpy(p, defaults, sizeof(p));
    p[LLFX_RESET] = 1;
    for (unsigned i = 0; i < 2000; ++i) {
        assert(block(&a, p, 0, 0) == 0);
        p[LLFX_RESET] = 0;
    }
}
