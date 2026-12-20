// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../archive/llfx/pitschlens/source/pitschlens.c"

enum { BLOCK = 8, FRAMES = 96000 };
static Pitschlens state;
static int32_t audio[2 * BLOCK];
static float phase;

static void play(float hz, float level)
{
    for (unsigned i = 0; i < BLOCK; ++i) {
        phase += TWOPI_F * hz / LLFX_SAMPLE_RATE;
        if (phase > TWOPI_F) phase -= TWOPI_F;
        audio[2 * i] = audio[2 * i + 1] = (int32_t)(level * sinf(phase) * LLFX_FS);
    }
}

int main(void)
{
    uint8_t depth[] = {10}; // 2x
    float low = 0.f, high = 0.f;
    double target_re = 0., target_im = 0., dry_re = 0., dry_im = 0.;
    const float dry_hz = 220.f * exp2f(30.f / 1200.f);
    const float target_hz = 220.f * exp2f(60.f / 1200.f);
    unsigned crossings = 0;
    int side = 0;
    for (unsigned i = 0; i < FRAMES; i += BLOCK) {
        float t = (float)i / LLFX_SAMPLE_RATE;
        float cents = t < .3f ? 0.f : t < 1.3f ? 12.f * sinf(TWOPI_F * (t - .3f)) : 30.f;
        play(220.f * exp2f(cents / 1200.f), .25f);
        llfx_process(&state, depth, audio, BLOCK);
        if (t >= .3f && t < 1.3f) {
            assert(state.voiced);
            float motion = 1200.f * log2f(state.increment * LLFX_SAMPLE_RATE / 220.f);
            if (motion < low) low = motion;
            if (motion > high) high = motion;
            int next = motion > 6.f ? 1 : motion < -6.f ? -1 : side;
            if (next != side) ++crossings;
            side = next;
        }
        if (t >= 1.55f) {
            for (unsigned j = 0; j < BLOCK; ++j) {
                double time = (double)(i + j) / LLFX_SAMPLE_RATE;
                double target_phase = 6.283185307179586 * target_hz * time;
                double dry_phase = 6.283185307179586 * dry_hz * time;
                target_re += audio[2 * j] * cos(target_phase);
                target_im += audio[2 * j] * sin(target_phase);
                dry_re += audio[2 * j] * cos(dry_phase);
                dry_im += audio[2 * j] * sin(dry_phase);
            }
        }
    }
    assert(low < -21.f && low > -27.f && high > 21.f && high < 27.f);
    assert(crossings == 2);
    assert(target_re * target_re + target_im * target_im > 5. * (dry_re * dry_re + dry_im * dry_im));

    // A new note after a short gap is centered on its own actual pitch.
    for (unsigned i = 0; i < 960; i += BLOCK) {
        memset(audio, 0, sizeof audio);
        llfx_process(&state, depth, audio, BLOCK);
    }
    for (unsigned i = 0; i < 12000; i += BLOCK) {
        play(266.f, .25f);
        llfx_process(&state, depth, audio, BLOCK);
    }
    assert(state.voiced && fabsf(LLFX_SAMPLE_RATE / state.anchor_period - 266.f) < .8f);
    assert(__builtin_fabsf(state.correction) < .03f);

    depth[0] = 0; // 1x is exact dry once any wet fade ends.
    for (unsigned i = 0; i < 384; i += BLOCK) {
        play(266.f, .25f);
        llfx_process(&state, depth, audio, BLOCK);
    }
    int32_t original[2 * BLOCK];
    play(266.f, .25f);
    memcpy(original, audio, sizeof audio);
    llfx_process(&state, depth, audio, BLOCK);
    assert(!memcmp(original, audio, sizeof audio));
    printf("PASS PITSCHLENS at 2x: 1 Hz input +/-12 cents -> %.1f/+%.1f cents; shifted audio, recapture and 1x dry\n",low,high);
}
