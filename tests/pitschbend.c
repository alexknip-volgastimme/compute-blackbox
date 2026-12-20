// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../archive/llfx/pitschbend/source/pitschbend.c"

enum { BLOCK = 16, HOLD = 9600 };
static Pitschbend state;
static uint8_t params[16];
static float phase, envelope, base_hz = 220.f;

static void controls(int shift, unsigned threshold, unsigned glide, unsigned mix, unsigned mode)
{
    uint64_t bits = (unsigned)(shift + 24) | threshold << 6 | glide << 14 |
                    (uint64_t)mix << 25 | (uint64_t)mode << 32;
    for (unsigned i = 0; i < 5; ++i) params[i] = bits >> (8 * i);
}

static void input(int32_t *audio, unsigned frames, float first, float last, float level)
{
    for (unsigned i = 0; i < frames; ++i) {
        float motion = first + (last - first) * i / frames;
        phase += TWOPI_F * base_hz * exp2f(motion / 12.f) / LLFX_SAMPLE_RATE;
        if (phase > TWOPI_F) phase -= TWOPI_F;
        envelope += bounds(level - envelope, -.003f, .003f);
        audio[2 * i] = (int32_t)(envelope * LLFX_FS * sinf(phase));
        audio[2 * i + 1] = audio[2 * i] * 3 / 4;
    }
}

static float play(float first, float last, unsigned frames, float level, int dry)
{
    float first_cross = 0.f, last_cross = 0.f;
    unsigned crossings = 0;
    int32_t previous = 0;
    assert(frames % BLOCK == 0);
    for (unsigned i = 0; i < frames; i += BLOCK) {
        int32_t audio[2 * BLOCK], original[2 * BLOCK];
        float start = first + (last - first) * i / frames;
        float end = first + (last - first) * (i + BLOCK) / frames;
        input(audio, BLOCK, start, end, level);
        memcpy(original, audio, sizeof audio);
        llfx_process(&state, params, audio, BLOCK);
        if (dry) assert(!memcmp(original, audio, sizeof audio));
        for (unsigned j = 0; j < BLOCK; ++j) {
            int32_t current = audio[2 * j];
            if (i || j) assert(abs(current - previous) < .09f * LLFX_FS);
            if (i + j >= frames / 2 && current >= 0 && previous < 0) {
                last_cross = (float)(i + j) - (float)current / (current - previous);
                if (!crossings++) first_cross = last_cross;
            }
            previous = current;
        }
    }
    return crossings > 1 ? LLFX_SAMPLE_RATE * (crossings - 1) / (last_cross - first_cross) : 0.f;
}

static void fresh(int shift, unsigned glide, unsigned mode)
{
    memset(&state, 0, sizeof state);
    controls(shift, 70, glide, 100, mode);
    play(0.f, 0.f, HOLD, .25f, 1);
    assert(state.anchor_period && fabsf(LLFX_SAMPLE_RATE / state.anchor_period - base_hz) < .006f * base_hz);
}

static void check_pitch(float hz, float shift)
{
    assert(hz > 0.f);
    float cents = 1200.f * log2f(hz / base_hz) - 100.f * shift;
    if (fabsf(cents) >= 18.f) fprintf(stderr, "%.2f Hz, wanted %+g st (%+.1f cents)\n", hz, shift, cents);
    assert(fabsf(cents) < 18.f);
}

static void jump_target(int shift, float bend)
{
    fresh(shift, 20, JUMP);
    float anchor = state.anchor_period;
    play(0.f, bend, HOLD, .25f, 0);
    assert(state.latched && state.anchor_period == anchor);
    check_pitch(play(bend, bend, HOLD, .25f, 0), shift);
    play(bend, bend + .4f, HOLD, .25f, 0);
    check_pitch(play(bend + .4f, bend + .4f, HOLD, .25f, 0), shift);
    play(bend + .4f, 0.f, HOLD, .25f, 0);
    play(0.f, 0.f, HOLD, .25f, 0);
    assert(!state.latched && state.anchor_period == anchor && !state.wet);
    play(0.f, 0.f, BLOCK, .25f, 1);
}

static void retrigger_and_loss(void)
{
    fresh(12, 0, JUMP);
    play(0.f, 1.2f, 5 * HOLD, .25f, 0); // One-second bend.
    float anchor = state.anchor_period, period = state.period;
    play(1.2f, 1.2f, HOLD, .025f, 0);
    play(1.2f, 1.2f, 96, .3f, 0);
    assert(state.reattack && state.latched && state.anchor_period == anchor);
    observe(&state, .5f * period);
    observe(&state, .5f * period);
    assert(state.tracking == TRACKING && state.latched && state.anchor_period == anchor);
    check_pitch(play(1.2f, 1.2f, HOLD, .3f, 0), 12.f);

    // Check an unvoiced hop and consecutive false octaves in sustained tracking.
    observe(&state, 0.f);
    observe(&state, .5f * period);
    observe(&state, 2.f * period);
    assert(state.tracking == TRACKING && state.latched && state.anchor_period == anchor);
    assert(fabsf(state.period - period) < 1.f);
    observe(&state, period);
    assert(!state.missed);
    for (unsigned i = 0; i < LOST_HOPS; ++i) observe(&state, 0.f);
    assert(state.tracking == WAIT_ATTACK);
    play(1.2f, 1.2f, HOLD, .3f, 0);
    assert(!state.wet);
    play(1.2f, 1.2f, BLOCK, .3f, 1);

    play(0.f, 0.f, 1920, 0.f, 0);
    play(3.f, 3.f, HOLD, .25f, 1);
    check_pitch(LLFX_SAMPLE_RATE / state.anchor_period, 3.f);
}

static void hysteresis_and_reverse(void)
{
    fresh(12, 20, JUMP);
    for (unsigned i = 0; i < 4; ++i) {
        play(.4f, .64f, HOLD / 2, .25f, 1);
        play(.64f, .4f, HOLD / 2, .25f, 1);
    }
    play(.4f, .92f, HOLD / 2, .25f, 0);
    for (unsigned i = 0; i < 4; ++i) {
        play(.92f, .45f, HOLD / 2, .25f, 0);
        play(.45f, .92f, HOLD / 2, .25f, 0);
        assert(state.latched && state.wet == 1.f);
    }
    play(.92f, .25f, HOLD, .25f, 0);
    play(.25f, .25f, HOLD / 2, .25f, 0);
    assert(!state.latched && !state.wet);

    // Reverse twice mid-GLIDE using observations at the control cadence.
    float anchor = state.anchor_period;
    state.deviation = .8f;
    update_bend(&state, JUMP, 12.f, .7f, 9600, 0.f, 0.f, RING);
    for (unsigned i = 0; i < 2400; ++i) tick(&state.jump);
    float rising = state.jump.value;
    state.deviation = .25f;
    update_bend(&state, JUMP, 12.f, .7f, 9600, 0.f, 0.f, RING);
    assert(state.jump.value == rising);
    assert(fabsf(state.jump.step + 1.f / 9600) < 1e-7f);
    for (unsigned i = 0; i < 1200; ++i) tick(&state.jump);
    float falling = state.jump.value;
    assert(fabsf(falling - .125f) < .0001f);
    state.deviation = .9f;
    update_bend(&state, JUMP, 12.f, .7f, 9600, 0.f, 0.f, RING);
    assert(state.jump.value == falling && state.jump.step > 0.f && state.anchor_period == anchor);
}

static void high_bend(void)
{
    base_hz = 1318.51f;
    fresh(12, 20, JUMP);
    float anchor = state.anchor_period;
    for (unsigned i = 0; i < 2 * HOLD; i += BLOCK) {
        int32_t audio[2 * BLOCK];
        float start = bounds(2.f * i / HOLD, 0.f, 2.f);
        float end = bounds(2.f * (i + BLOCK) / HOLD, 0.f, 2.f);
        input(audio, BLOCK, start, end, .2f);
        llfx_process(&state, params, audio, BLOCK);
    }
    assert(state.tracking == TRACKING && state.latched && state.anchor_period == anchor);
    assert(fabsf(state.deviation - 2.f) < .17f);
    base_hz = 220.f;
}

static void stretch(int shift)
{
    fresh(shift, 20, STRETCH);
    play(0.f, .08f, HOLD, .25f, 1);
    play(.08f, .41f, HOLD, .25f, 0);
    check_pitch(play(.41f, .41f, HOLD, .25f, 0), .5f * (DEAD_ZONE + shift));
    play(.41f, 1.6f, HOLD, .25f, 0);
    check_pitch(play(1.6f, 1.6f, HOLD, .25f, 0), shift);
    play(1.6f, .41f, HOLD, .25f, 0);
    check_pitch(play(.41f, .41f, HOLD, .25f, 0), .5f * (DEAD_ZONE + shift));
    play(.41f, 0.f, HOLD, .25f, 0);
    play(0.f, 0.f, BLOCK, .25f, 1);
}

static void stretch_ceiling(void)
{
    fresh(12, 2000, STRETCH);
    play(0.f, 1.f, HOLD, .25f, 0);
    play(1.f, 1.f, 16 * HOLD, .25f, 0);
    check_pitch(play(1.f, 1.f, HOLD, .25f, 0), 12.f);
    play(1.f, 3.f, 2400, .25f, 0);
    check_pitch(play(3.f, 3.f, HOLD, .25f, 0), 12.f);
}

static void dma_and_mix(void)
{
    static Pitschbend dma8;
    memset(&state, 0, sizeof state);
    controls(24, 70, 20, 100, JUMP);
    for (unsigned i = 0; i < 4 * HOLD; i += BLOCK) {
        float bend = i < HOLD ? 0.f : i < 2 * HOLD ? 2.f * (i - HOLD) / HOLD :
                     i < 3 * HOLD ? 2.f : 2.f * (4 * HOLD - i) / HOLD;
        int32_t a[2 * BLOCK], b[2 * BLOCK];
        input(a, BLOCK, bend, bend, .25f);
        memcpy(b, a, sizeof a);
        llfx_process(&state, params, a, BLOCK);
        llfx_process(&dma8, params, b, 8);
        llfx_process(&dma8, params, b + 16, 8);
        assert(!memcmp(a, b, sizeof a));
    }
    play(0.f, 2.f, HOLD, .25f, 0);
    check_pitch(play(2.f, 2.f, HOLD, .25f, 0), 24.f);
    controls(24, 70, 20, 0, JUMP);
    play(2.f, 2.f, 2 * WET_FADE, .25f, 0);
    unsigned clock = state.clock;
    play(2.f, 2.f, HOLD, .25f, 1);
    assert(!state.valid && clock == state.clock);
}

int main(void)
{
    jump_target(12, 1.f);
    jump_target(12, 2.f);
    jump_target(-12, 2.f);
    jump_target(24, 2.f);
    jump_target(0, 2.f);
    base_hz = 82.41f;
    jump_target(-24, 2.f);
    base_hz = 220.f;
    retrigger_and_loss();
    hysteresis_and_reverse();
    high_bend();
    stretch(12);
    stretch(-12);
    stretch(0);
    stretch_ceiling();
    dma_and_mix();
    puts("PASS PITSCHBEND pitch, glide, anchor, tracking loss, stereo dry and DMA8/16 PCM");
}
