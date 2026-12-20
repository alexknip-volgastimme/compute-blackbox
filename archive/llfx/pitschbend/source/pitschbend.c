// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../../../modules/pedal-effects/pitch-ramp.h"
#include "../../../../modules/pedal-effects/pitch-splice.h"
#include "attack.h"
#include "../../../../modules/ettorebox/math.h"
#define YIN_BEND_RANGE
#include "../../../../modules/pedal-effects/polyharm/yin.h"
#undef YIN_BEND_RANGE

enum { JUMP, STRETCH };
enum { READY, TRACKING, WAIT_ATTACK };
enum { CONTROL_HOP = 8, WET_FADE = 192, QUIET_FRAMES = 96, LOST_HOPS = 6,
       MIN_GLIDE = 96, REATTACK_FRAMES = 4 * YIN_HOP };
#define QUIET_LEVEL (.0008f * LLFX_FS)
#define DEAD_ZONE .12f

typedef struct {
    History input;
    Yin yin;
    PitchSplice splice;
    Ramp jump;
    float period, inverse_period, pending_period, anchor_period, inverse_anchor;
    float deviation, correction, increment, increment_step, rate, wet, fast, slow;
    unsigned cooldown, clock, missed, quiet, reattack, valid, glide;
    uint8_t armed, tracking, latched, mode, render;
} Pitschbend;

_Static_assert(sizeof(Pitschbend) == 18384, "manifest state size");

INLINE void start_capture(Pitschbend *s)
{
    yin_reset(&s->yin);
    s->tracking = TRACKING;
    s->missed = s->reattack = s->latched = s->render = 0;
    s->anchor_period = s->pending_period = 0.f;
    s->deviation = s->correction = 0.f;
    s->jump = (Ramp){0};
}

INLINE void miss_pitch(Pitschbend *s)
{
    if (s->anchor_period && ++s->missed >= LOST_HOPS) s->tracking = WAIT_ATTACK;
}

INLINE void observe(Pitschbend *s, float period)
{
    if (period < 28.f || period > 8.f * FAST_MAX_LAG || s->yin.error > .27f * s->yin.energy) {
        s->pending_period = 0.f;
        miss_pitch(s);
        return;
    }
    int new_anchor = !s->anchor_period;
    int distant = !new_anchor && __builtin_fabsf(period - s->period) > .14f * s->period;
    if (distant && ((period > .41f * s->period && period < .61f * s->period) ||
                    (period > 1.65f * s->period && period < 3.65f * s->period))) {
        // A harmonic or subharmonic from a picked bend is ambiguous even at
        // reattack. Keep the last pitch and let the usual dropout timer run.
        s->pending_period = 0.f;
        miss_pitch(s);
        return;
    }
    if (new_anchor || distant) {
        // Require two agreeing observations at onset or at a large jump.
        if (!s->pending_period || __builtin_fabsf(period - s->pending_period) > .09f * period) {
            s->pending_period = period;
            miss_pitch(s);
            return;
        }
        if (new_anchor || (distant && s->reattack)) {
            s->anchor_period = .5f * (period + s->pending_period);
            s->inverse_anchor = 1.f / s->anchor_period;
            s->latched = 0;
            s->correction = 0.f;
            s->jump = (Ramp){0};
            s->reattack = 0;
        }
    }
    s->pending_period = 0.f;
    s->missed = 0;
    s->period = period;
    s->inverse_period = 1.f / period;
    s->deviation = 17.31234f * eb_logf(s->anchor_period * s->inverse_period);
}

INLINE void track(Pitschbend *s, const int32_t *stereo, float input)
{
    int attack = llfx_attack(stereo, &s->fast, &s->slow, &s->cooldown, &s->armed);
    if (__builtin_fabsf(input) >= QUIET_LEVEL) s->quiet = 0;
    else if (s->quiet < QUIET_FRAMES) ++s->quiet;
    if (s->quiet == QUIET_FRAMES || s->fast < QUIET_LEVEL) {
        s->tracking = READY;
        return;
    }
    if (attack || s->tracking == READY) {
        int bending = s->latched || s->jump.value > 0.f || s->render || s->wet > 0.f;
        if (s->tracking != TRACKING || !s->anchor_period || !bending) {
            start_capture(s);
        } else {
            // Keep the anchor through a picked bend. A confirmed, distant
            // pitch following this onset can still establish a new note.
            s->reattack = REATTACK_FRAMES;
            s->pending_period = 0.f;
        }
        s->armed = 0;
        s->cooldown = LLFX_ATTACK_COOLDOWN;
    }
    if (s->tracking == TRACKING) {
        if (s->reattack) --s->reattack;
        float measured = yin_feed(&s->yin, input * (1.f / LLFX_FS), 0);
        if (measured >= 0.f) observe(s, measured);
    }
}

INLINE void update_bend(Pitschbend *s, unsigned mode, float shift, float threshold,
                        unsigned glide, float stretch_span, float stretch_alpha, unsigned valid)
{
    if (mode == JUMP) {
        float target = s->latched ? s->deviation >= .5f * threshold : s->deviation > threshold;
        if (s->mode != JUMP || s->glide != glide) {
            // Force a new duration on a live GLIDE edit while keeping the position.
            s->jump.target = -1.f;
        }
        if (s->jump.target != target) {
            unsigned left = (unsigned)(__builtin_fabsf(target - s->jump.value) * glide + .5f);
            ramp_to(&s->jump, target, left);
        }
        s->latched = target;
        s->render = s->latched || s->jump.value > 0.f;
        s->correction = s->jump.value * (shift - s->deviation);
    } else {
        float position = bounds((s->deviation - DEAD_ZONE) * stretch_span, 0.f, 1.f);
        float wanted = position > 0.f ? DEAD_ZONE + position * (shift - DEAD_ZONE) - s->deviation : 0.f;
        if (s->mode != STRETCH) {
            s->jump = (Ramp){0};
            s->latched = 0;
        }
        s->correction += (wanted - s->correction) * stretch_alpha;
        // The input can keep climbing while the correction is still catching up.
        // Limit the rendered pitch and keep the filter state at that boundary.
        float limit = shift - s->deviation;
        if (position > 0.f && (shift > 0.f ? s->correction > limit : s->correction < limit))
            s->correction = limit;
        if (!wanted && __builtin_fabsf(s->correction) < .005f) s->correction = 0.f;
        s->render = position > 0.f || s->correction != 0.f;
    }
    s->mode = mode;
    s->glide = glide;
    if (!s->render || valid <= s->period + 4.f) {
        s->render = 0;
        return;
    }

    // Work in pitch relative to the anchor. At full JUMP the phase increment
    // stays constant as the input pitch moves. Interpolate between fixed
    // control hops at audio rate, irrespective of how DMA splits the stream.
    float output = s->deviation + s->correction;
    float increment = s->inverse_anchor * exp2_control(output * (1.f / 12.f));
    s->increment_step = (increment - s->increment) * (1.f / CONTROL_HOP);
    if (!s->splice.active) {
        s->increment = increment;
        s->increment_step = 0.f;
    }

    // Reading near the output rate keeps wide shifts periodic. Limit how
    // far a head can drift over one cycle and its fade using the same ring.
    float ratio = increment * s->period;
    float room = (valid - s->period - 4.f) * increment;
    float guard = 1.20f + SPLICE_FRAMES * increment;
    if (__builtin_fabsf(ratio - 1.f) * guard > room) {
        float limit = room / guard;
        ratio = bounds(ratio, 1.f - limit, 1.f + limit);
    }
    s->rate = ratio;
}

void llfx_process(void *state, const uint8_t *p, int32_t *stereo, unsigned frames)
{
    Pitschbend *s = state;
    float mix = .01f * llfx_bits(p, 25, 7);
    if (!mix && !s->wet) {
        s->tracking = READY;
        s->valid = s->quiet = s->cooldown = s->armed = 0;
        s->fast = s->slow = 0.f;
        return;
    }

    int shift = (int)llfx_bits(p, 0, 6) - 24;
    float threshold = .01f * llfx_bits(p, 6, 8);
    unsigned glide = 48 * llfx_bits(p, 14, 11);
    unsigned mode = llfx_bits(p, 32, 1);
    if (glide < MIN_GLIDE) glide = MIN_GLIDE;
    // A one-pole filter approaches the requested correction in both directions.
    float stretch_span = mode == STRETCH ? 1.f / (threshold - DEAD_ZONE) : 0.f;
    float stretch_alpha = mode == STRETCH ? 1.f / (1.f + glide * (1.f / (6 * CONTROL_HOP))) : 0.f;
    unsigned w = s->input.write, valid = s->valid;
    for (unsigned i = 0; i < frames; ++i, stereo += 2) {
        float x = (float)llfx_mono(stereo);
        w = (w + 1) & MASK;
        s->input.ring[w] = x;
        if (valid < RING) ++valid;
        if (mix) track(s, stereo, x);
        int ready = mix && s->tracking == TRACKING && s->anchor_period > 0.f;
        if (ready && !(s->clock & (CONTROL_HOP - 1)))
            update_bend(s, mode, shift, threshold, glide, stretch_span, stretch_alpha, valid);
        tick(&s->jump);
        ++s->clock;

        float wanted = ready && s->render ? mix : 0.f;
        s->wet += bounds(wanted - s->wet, -1.f / WET_FADE, 1.f / WET_FADE);
        if (s->wet > 0.f) {
            if (ready && s->render) s->increment += s->increment_step;
            float y = pitch_splice_render(&s->splice, &s->input, w, s->period, s->inverse_period,
                                          s->increment, s->rate);
            stereo[0] = pcm24(stereo[0] + s->wet * (y - stereo[0]));
            stereo[1] = pcm24(stereo[1] + s->wet * (y - stereo[1]));
        } else {
            s->splice.active = s->splice.fade = 0;
        }
    }
    s->input.write = w;
    s->valid = valid;
}
