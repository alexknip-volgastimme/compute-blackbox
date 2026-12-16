// SPDX-License-Identifier: GPL-3.0-or-later
#include "pitch-grains.h"
#include "../ettorebox/math.h"
#include "polyharm/yin.h"

enum { SNAP, SPEED, GLIDE, FORMANT, MIX, ROOT, SCALE, RANGE, TOLERANCE };
enum { GUITAR, BASS, VOCAL };
enum { SNAP_CENTER = 100 };
enum { CONTROL_HOP = 8, SPLICE_FRAMES = 48, WET_FADE = 192 };

typedef struct {
    float delay, drift;
} ReadHead;

typedef struct {
    History input;
    Yin yin;
    ReadHead head, tail;
    float period, pending_period, inverse_period;
    float correction, wanted, transition, transition_step, increment;
    float phase, start_delay, start_fraction, fade_step, wet, envelope;
    unsigned age, fade, glide, clock, missed, running, voiced, active;
    unsigned range, grid;
    int target;
} Pitschlock;

_Static_assert(sizeof(Pitschlock) == 18036, "manifest state size");

INLINE float bounds(float value, float low, float high)
{
    return value < low ? low : value > high ? high : value;
}

INLINE unsigned pitch_classes(const uint8_t *p)
{
    // Twelve low bits encode the semitones of each scale relative to ROOT.
    unsigned scale = p[SCALE];
    if (!scale) return 0xfff;
    unsigned pair = scale <= 2 ? 0x5adab5u : 0x4a9295u;
    unsigned mask = (pair >> (12 * ((scale - 1) & 1u))) & 0xfff;
    return ((mask | (mask << 12)) << p[ROOT] >> 12) & 0xfff;
}

INLINE int closest_note(float note, unsigned grid)
{
    // Five scale degrees per octave guarantee a match within +/- 2 semitones.
    // Scan out from the rounded note in pitch-distance order.
    int center = (int)(note + .5f);
    int direction = note < center ? -1 : 1;
    int pc = center % 12;
    unsigned scale = grid | (grid << 12) | (grid << 24);
    pc += 12;
    if ((scale >> pc) & 1u) return center;
    if ((scale >> (pc + direction)) & 1u) return center + direction;
    if ((scale >> (pc - direction)) & 1u) return center - direction;
    return ((scale >> (pc + 2 * direction)) & 1u) ? center + 2 * direction
                                                   : center - 2 * direction;
}

INLINE void update_note(Pitschlock *s, const uint8_t *p, unsigned grid)
{
    if (!grid) {
        s->target = 0;
        s->correction = s->wanted = s->transition = 0.f;
        s->glide = 0;
        return;
    }
    float note = 69.f + 17.31234f * eb_logf((48000.f / 440.f) * s->inverse_period);
    int target = closest_note(note, grid);
    int old = s->target;
    if (old && s->grid == grid &&
        __builtin_fabsf(note - old) <= __builtin_fabsf(note - target) + .008f * p[TOLERANCE])
        target = old;
    if (target != old) {
        if (old) {
            float step = (float)(target - old);
            s->correction += step;
            s->transition = p[GLIDE] ? s->transition - step : 0.f;
            s->glide = p[GLIDE] * (48 / CONTROL_HOP);
            if (s->glide) s->transition_step = -s->transition / s->glide;
        }
        s->target = target;
    }
    s->wanted = target - note;
}

INLINE void observe(Pitschlock *s, const uint8_t *p, unsigned grid, float period)
{
    unsigned range = p[RANGE];
    float lo = range == BASS ? 96.f : range == VOCAL ? 40.f : 34.f;
    float hi = range == BASS ? 1746.f : range == VOCAL ? 640.f : 745.f;
    float error_limit = range == BASS ? .11f : .27f;
    int credible = period >= lo && period <= hi && s->yin.error <= error_limit * s->yin.energy;

    if (!credible) {
        s->pending_period = 0.f;
        if (++s->missed >= 2) {
            s->missed = 2;
            s->voiced = 0;
        }
        return;
    }

    // Require two consistent observations on capture or a large jump. Keep the
    // old rate during a single anomalous estimate, including octave errors.
    if (!s->voiced || __builtin_fabsf(period - s->period) > .14f * s->period) {
        if (__builtin_fabsf(period - s->pending_period) > .09f * period) {
            s->pending_period = period;
            if (++s->missed >= 2) {
                s->missed = 2;
                s->voiced = 0;
            }
            return;
        }
        if (!s->voiced) {
            s->target = 0;
            s->wanted = s->correction = s->transition = 0.f;
            s->glide = 0;
        }
    }
    s->pending_period = 0.f;
    s->missed = 0;
    s->voiced = 1;
    float inverse = 1.f / period;
    s->increment = s->period ? s->increment * s->period * inverse : inverse;
    s->period = period;
    s->inverse_period = inverse;
    update_note(s, p, grid);
    s->grid = grid;
}

// The interval between launches determines f0. A grain's read-rate determines
// its spectral envelope. The previous anchor + one input period predicts the
// next source anchor. Reuse or skip periods to keep the read in past history.
INLINE void launch(Pitschlock *s, float rate, float fraction)
{
    float period = s->period;
    float drift = 1.f - rate;
    // Allow room for a faster reader through the cycle and the outgoing fade.
    // At unity read-rate the splice can start two frames behind the writer.
    float floor = 2.f;
    if (drift < 0.f) {
        floor -= drift * (1.20f / s->increment + SPLICE_FRAMES);
        // Leave room for a full period when wrapping the anchor into history.
        floor = bounds(floor, 2.f, RING - period - 3.f);
    }
    float delay = floor + 2.f;
    if (s->active) {
        delay = s->start_delay + s->age - period
              + s->start_fraction - fraction * rate;
        float cycles = (delay - floor) * s->inverse_period;
        delay -= (int)cycles * period;
        if (delay < floor) delay += period;
        s->tail = s->head;
        s->fade = (unsigned)bounds(.25f / s->increment, 4.f, SPLICE_FRAMES);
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

INLINE float render(Pitschlock *s, unsigned w, float rate)
{
    if (!s->active) {
        s->phase = 0.f;
        launch(s, rate, 0.f);
    } else {
        ++s->age;
        s->phase += s->increment;
        if (s->phase >= 1.f) {
            s->phase -= 1.f;
            launch(s, rate, s->phase / s->increment);
        }
    }
    float y = read_head(&s->input, w, &s->head);
    if (s->fade) {
        float x = s->fade * s->fade_step;
        float previous = read_head(&s->input, w, &s->tail);
        y += (previous - y) * x * x * (3.f - 2.f * x);
        --s->fade;
    }
    return y;
}

void llfx_process(void *state, const uint8_t *p, int32_t *stereo, unsigned frames)
{
    Pitschlock *s = state;
    int snap_amount = (int)p[SNAP] - SNAP_CENTER;
    int enabled = p[MIX] && (snap_amount || p[FORMANT] != 50);
    if (!enabled && !s->wet) {
        s->running = 0;
        return;
    }
    if (!enabled || !s->running || s->range != p[RANGE]) {
        if (s->running || enabled) yin_reset(&s->yin);
        s->running = enabled;
        s->range = p[RANGE];
        s->voiced = s->missed = 0;
        s->pending_period = s->envelope = 0.f;
    }

    unsigned grid = snap_amount ? pitch_classes(p) : 0;
    if (s->voiced && s->grid != grid) {
        update_note(s, p, grid);
        s->grid = grid;
    }
    float snap = snap_amount * .01f;
    float speed = p[SPEED] ? 1.f / (p[SPEED] * (48.f / CONTROL_HOP)) : 1.f;
    float formant = (int)p[FORMANT] - 50;
    float octaves = formant * .005f;
    // Keep the original curve through the middle half of the control and
    // add up to nine more semitones toward either end.
    float outer = (__builtin_fabsf(formant) - 25.f) * .04f;
    if (outer > 0.f) octaves += (formant < 0.f ? -.75f : .75f) * outer * outer;
    float rate = formant == 0.f ? 1.f : exp2_control(octaves);
    float mix = p[MIX] * .01f;
    unsigned w = s->input.write;
    for (unsigned i = 0; i < frames; ++i, stereo += 2) {
        float x = (float)llfx_mono(stereo);
        w = (w + 1) & MASK;
        s->input.ring[w] = x;
        if (enabled) {
            float detector = x * (1.f / LLFX_FS);
            s->envelope += .008f * (__builtin_fabsf(detector) - s->envelope);
            float measured = yin_feed(&s->yin, detector, s->range == BASS);
            if (measured >= 0.f) observe(s, p, grid, measured);
            if (s->envelope < .0008f) {
                s->pending_period = 0.f;
                s->voiced = 0;
            }
        }

        if (s->voiced && !(s->clock & (CONTROL_HOP - 1))) {
            float ratio = 1.f;
            if (snap_amount) {
                s->correction += (s->wanted - s->correction) * speed;
                if (s->glide) s->transition = --s->glide ? s->transition + s->transition_step : 0.f;
                float semitones = bounds(snap * (s->correction + s->transition), -3.f, 3.f);
                ratio = exp2_control(semitones * (1.f / 12.f));
            }
            s->increment = s->inverse_period * ratio;
        }
        ++s->clock;

        // Hysteresis keeps vibrato near the unity threshold from repeatedly
        // starting a splice. A steady in-tune note can return to direct dry.
        float threshold = s->active ? .0003f : .001f;
        int use_wet = s->voiced && s->increment > 0.f &&
                      (rate != 1.f || __builtin_fabsf(s->increment * s->period - 1.f) > threshold);
        float wanted_wet = use_wet ? mix : 0.f;
        s->wet += bounds(wanted_wet - s->wet, -1.f / WET_FADE, 1.f / WET_FADE);
        if (s->wet > 0.f) {
            float y = render(s, w, s->voiced ? rate : 1.f - s->head.drift);
            stereo[0] = pcm24(stereo[0] + s->wet * (y - stereo[0]));
            stereo[1] = pcm24(stereo[1] + s->wet * (y - stereo[1]));
        } else {
            s->active = s->fade = 0;
        }
    }
    s->input.write = w;
}
