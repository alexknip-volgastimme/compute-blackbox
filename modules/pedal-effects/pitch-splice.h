// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "pitch-grains.h"

enum { SPLICE_FRAMES = 48 };

typedef struct {
    float delay, drift;
} ReadHead;

typedef struct {
    ReadHead head, tail;
    float phase, start_delay, start_fraction, fade_step;
    unsigned age, fade, active;
} PitchSplice;

INLINE float bounds(float value, float low, float high)
{
    return value < low ? low : value > high ? high : value;
}

// The interval between launches determines f0. A grain's read-rate determines
// its spectral envelope. The previous anchor + one input period predicts the
// next source anchor. Reuse or skip periods to keep the read in past history.
INLINE void pitch_splice_launch(PitchSplice *s, float period, float inverse_period,
                               float increment, float rate, float fraction)
{
    float drift = 1.f - rate;
    // Allow room for a faster reader through the cycle and the outgoing fade.
    // At unity read-rate the splice can start two frames behind the writer.
    float floor = 2.f;
    if (drift < 0.f) {
        floor -= drift * (1.20f / increment + SPLICE_FRAMES);
        // Leave room for a full period when wrapping the anchor into history.
        floor = bounds(floor, 2.f, RING - period - 3.f);
    }
    float delay = floor + 2.f;
    if (s->active) {
        delay = s->start_delay + s->age - period
              + s->start_fraction - fraction * rate;
        float cycles = (delay - floor) * inverse_period;
        delay -= (int)cycles * period;
        if (delay < floor) delay += period;
        s->tail = s->head;
        s->fade = (unsigned)bounds(.25f / increment, 4.f, SPLICE_FRAMES);
        s->fade_step = 1.f / s->fade;
    }
    s->head = (ReadHead){delay, drift};
    s->start_delay = delay;
    s->start_fraction = fraction * rate;
    s->age = 0;
    s->active = 1;
}

INLINE float read_head(const History *input, unsigned w, ReadHead *head)
{
    // A rapid change in synthesis period can extend a grain beyond its initial
    // guard. Clamp reads at the writer until the next grain replaces it.
    float delay = bounds(head->delay, 0.f, RING - 2.f);
    head->delay += head->drift;
    return pitch_read(input, w, delay);
}

INLINE float pitch_splice_render(PitchSplice *s, const History *input, unsigned w,
                                 float period, float inverse_period, float increment, float rate)
{
    if (!s->active) {
        s->phase = 0.f;
        pitch_splice_launch(s, period, inverse_period, increment, rate, 0.f);
    } else {
        ++s->age;
        s->phase += increment;
        if (s->phase >= 1.f) {
            s->phase -= 1.f;
            pitch_splice_launch(s, period, inverse_period, increment, rate, s->phase / increment);
        }
    }
    float y = read_head(input, w, &s->head);
    if (s->fade) {
        float x = s->fade * s->fade_step;
        float previous = read_head(input, w, &s->tail);
        y += (previous - y) * x * x * (3.f - 2.f * x);
        --s->fade;
    }
    return y;
}

