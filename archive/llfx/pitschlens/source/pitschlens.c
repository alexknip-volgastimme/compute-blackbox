// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../../../modules/pedal-effects/pitch-splice.h"
#include "attack.h"
#include "../../../../modules/ettorebox/math.h"
#define YIN_CLASSIC_RANGE
#include "../../../../modules/pedal-effects/polyharm/yin.h"
#undef YIN_CLASSIC_RANGE

enum { CONTROL_HOP = 8, WET_FADE = 192, QUIET_FRAMES = 96 };

typedef struct {
    History input;
    Yin yin;
    PitchSplice splice;
    float period, inverse_period, increment, pending_period, anchor_period;
    float deviation, correction, wet, fast, slow;
    unsigned cooldown, clock, missed, quiet;
    uint8_t capturing, voiced, armed;
} Pitschlens;

_Static_assert(sizeof(Pitschlens) == 18432, "manifest state size");

INLINE void start_capture(Pitschlens *s)
{
    yin_reset(&s->yin);
    s->capturing = 1;
    s->voiced = s->missed = 0;
    s->anchor_period = s->pending_period = 0.f;
    s->deviation = s->correction = 0.f;
}

INLINE void observe(Pitschlens *s, float period)
{
    if (period < 34.f || period > 1746.f || s->yin.error > .27f * s->yin.energy) {
        s->pending_period = 0.f;
        if (++s->missed >= 2) {
            s->missed = 2;
            s->voiced = 0;
        }
        return;
    }
    // A new attack or an implausibly large jump requires two agreeing periods.
    if (!s->voiced || __builtin_fabsf(period - s->period) > .14f * s->period) {
        if (__builtin_fabsf(period - s->pending_period) > .09f * period) {
            s->pending_period = period;
            return;
        }
        if (!s->anchor_period) s->anchor_period = .5f * (period + s->pending_period);
    }
    s->pending_period = 0.f;
    s->missed = 0;
    s->voiced = 1;
    s->period = period;
    s->inverse_period = 1.f / period;
    // Keep the first reliable pitch until the next attack. Even very slow
    // motion must not drag the center of the magnification along with it.
    s->deviation = 17.31234f * eb_logf(s->anchor_period * s->inverse_period);
}

void llfx_process(void *state, const uint8_t *p, int32_t *stereo, unsigned frames)
{
    Pitschlens *s = state;
    float extra_depth = p[0] * .1f;
    if (!extra_depth && !s->wet) {
        s->capturing = s->voiced = s->armed = 0;
        s->fast = s->slow = 0.f;
        s->cooldown = s->quiet = 0;
        return;
    }

    unsigned w = s->input.write;
    for (unsigned i = 0; i < frames; ++i, stereo += 2) {
        float x = (float)llfx_mono(stereo);
        w = (w + 1) & MASK;
        s->input.ring[w] = x;
        if (extra_depth) {
            int attack = llfx_attack(stereo, &s->fast, &s->slow, &s->cooldown, &s->armed);
            if (__builtin_fabsf(x) >= .0008f * LLFX_FS) s->quiet = 0;
            else if (s->quiet < QUIET_FRAMES) ++s->quiet;
            if (s->quiet == QUIET_FRAMES || s->fast < .0008f * LLFX_FS) {
                s->capturing = s->voiced = 0;
            } else {
                if (!s->capturing || attack) {
                    start_capture(s);
                    s->armed = 0;
                    s->cooldown = LLFX_ATTACK_COOLDOWN;
                }
                float measured = yin_feed(&s->yin, x * (1.f / LLFX_FS), 0);
                if (measured >= 0.f) observe(s, measured);
            }
        }

        if (extra_depth && s->voiced && !(s->clock & (CONTROL_HOP - 1))) {
            float wanted = bounds(extra_depth * s->deviation, -3.f, 3.f);
            s->correction += (wanted - s->correction) * (1.f / 18.f);
            s->increment = s->inverse_period * exp2_control(s->correction * (1.f / 12.f));
        }
        ++s->clock;

        float threshold = s->splice.active ? .005f : .017f;
        int use_wet = extra_depth && s->voiced && s->increment > 0.f &&
                      __builtin_fabsf(s->correction) > threshold;
        s->wet += bounds(use_wet - s->wet, -1.f / WET_FADE, 1.f / WET_FADE);
        if (s->wet > 0.f) {
            float y = pitch_splice_render(&s->splice, &s->input, w, s->period, s->inverse_period,
                                          s->increment, 1.f);
            stereo[0] = pcm24(stereo[0] + s->wet * (y - stereo[0]));
            stereo[1] = pcm24(stereo[1] + s->wet * (y - stereo[1]));
        } else {
            s->splice.active = s->splice.fade = 0;
        }
    }
    s->input.write = w;
}
