// SPDX-License-Identifier: GPL-3.0-only
// FRAMESYNTH v1. FRAMERATE v2 clock, MIDIMASCHINE raw monophonic detector.
#include "llfx.h"
#include "midimaschine/pitch.h"
#define INLINE static inline
#include "../ettorebox/math.h"

enum { FOLLOW, FRAME, TRANSPOSE, QUANTIZE, RATE, DECAY = 6, HOLD,
       RANDOM, OFFSET, MIX, FLAGS };
enum { LIMIT = 2088, SEAM = 48, SCALE = 2048 };
_Static_assert(LLFX_SAMPLE_RATE == 48000, "native frame clock");

typedef struct {
    unsigned chance, triplets;
    float period;
} Controls;

typedef struct {
    float phase, origin, step;
    unsigned base, length;
} Voice;

typedef struct {
    float g, a, b;
} Filter;

typedef struct {
    // Two ping-pong buffers. Alternate ends on reuse: even at 100% decay
    // the next write cannot touch the still audible end of the same bank.
    int16_t pcm[2][2 * LIMIT];
    Voice voice[2];
    unsigned active, pending, duration, remaining, stride, index, length, base;
    unsigned fade, delay, splice, skip;
    float weight, slope, crossing, steepest, inverse_splice;
    float previous, z[4];
} Channel;

typedef struct {
    Channel ch[2];
    PitchDetector detector;
    uint32_t rate_rng;
    unsigned cycle_left, votes, stale, controls;
    float fraction, candidate, note, period, step, mix, target, delta, level;
    unsigned mix_left;
    uint8_t initialized, running, momentary, presses, cancel, blocked;
    Filter filter;
} Framesynth;

_Static_assert(sizeof(Framesynth) == 36312, "manifest state size");

static uint32_t draw(uint32_t *rng)
{
    *rng = *rng * 1664525u + 1013904223u;
    return *rng;
}

static unsigned cycle_duration(Framesynth *s, const Controls *c)
{
    float period = c->period;
    if (c->chance && (c->chance == 100 ||
            (draw(&s->rate_rng) >> 16) * 100u < c->chance * 65536u)) {
        unsigned choice = draw(&s->rate_rng) >> (c->triplets ? 29 : 30);
        unsigned exponent = choice & 3u;
        if (choice >= 4) period *= (float)(1u << exponent) * (1.f / 3.f);
        else period *= (float)(1u << (exponent + (exponent >= 2))) * .25f;
    }

    // Carry fractional frames across real cycle boundaries, including randomized ones.
    unsigned frames = (unsigned)period;
    s->fraction += period - (float)frames;
    if (s->fraction >= 1.f) {
        s->fraction -= 1.f;
        ++frames;
    }
    return frames ? frames : 1;
}

static unsigned storage_stride(unsigned n)
{
    // At 23 Hz the entire period fits at full rate. Longer manual
    // windows are multiples of 48, hence divisible by 2, 4 and 6.
    return n <= LIMIT ? 1 : n <= 2*LIMIT ? 2 : n <= 4*LIMIT ? 4 : 6;
}

// Four-pole Butterworth before storage. Long manual windows can be read
// hundreds of times faster than real time. Limit bandwidth before reducing
// their storage rate. Coefficients change only on pitch/control events.
static void configure(Framesynth *s, const uint8_t *p)
{
    s->controls = llfx_clock_word(p, 0);
    if (!s->period) return;
    float note = s->note;
    if (p[FOLLOW] && p[QUANTIZE])
        note += ((int)(note + .5f) - note) * (.01f * p[QUANTIZE]);
    s->step = (440.f / 48000.f) * eb_expf((note + p[TRANSPOSE] - 93.f) * (LN2_F / 12.f));
    float speed = s->step * (p[FOLLOW] ? s->period : 48.f * p[FRAME]);
    if (!p[FOLLOW]) speed = larger(speed, storage_stride(48u * p[FRAME]));
    Filter *f = &s->filter;
    f->g = 0.f;
    if (speed > 1.02f) {
        float angle = (.36f * PI_F) / speed;
        float g = eb_sinf(angle) / eb_cosf(angle);
        f->g = g;
        f->a = 1.f / (1.f + g * (g + 1.847759f));
        f->b = 1.f / (1.f + g * (g + .765367f));
    }
}

INLINE float lowpass(float x, float *z, float g, float a)
{
    float v = (z[0] + g * (x - z[1])) * a;
    float y = z[1] + g * v;
    z[0] = 2.f * v - z[0];
    z[1] = 2.f * y - z[1];
    return y;
}

static unsigned observe(Framesynth *s, Pitch pitch)
{
    // Reject aperiodic observations. Reconfirm a jump before updating the
    // common step. Keep the last good pitch through breath, noise and rests.
    float threshold = s->period && s->stale < 4800 ? .0008f : .006f;
    if (!pitch.period || pitch.confidence < .78f || s->level < threshold) {
        s->votes = 0;
        return 0;
    }
    float note = 69.f + (12.f * LOG2E_F) * eb_logf((DET_RATE / 440.f) / pitch.period);
    float distance = absv(note - s->note);
    if (!s->period || distance > .72f || s->stale > 4800) {
        if (absv(note - s->candidate) > .55f) s->votes = 0;
        s->candidate = note;
        unsigned need = pitch.confidence < .85f ? 4 : (distance > 5.f ? 3 : 2);
        if (++s->votes < need) return 0;
        // An attack can precede either channel's swap. Keep its old note
        // separately, even if a new lock arrives before capture completes.
        for (unsigned j = 0; j < 2; ++j) {
            Channel *c = s->ch + j;
            if (c->voice[c->active].length) c->previous = s->step;
        }
        s->note = note;
    } else {
        s->note += .45f * (note - s->note);
    }
    s->votes = s->stale = 0;
    s->period = (48000.f / 440.f) * eb_expf((69.f - s->note) * (LN2_F / 12.f));
    return 1;
}

static void capture(Channel *c, const Framesynth *s, const uint8_t *p)
{
    unsigned n = p[FOLLOW] ? (unsigned)(s->period + .5f) : 48u * p[FRAME];
    if (n < 2) n = 2;
    if (n > 9600) n = 9600;
    unsigned stride = storage_stride(n);
    c->duration = c->pending;
    c->stride = stride;
    c->remaining = n;
    c->length = n / stride;
    c->index = c->skip = 0;
    c->base = c->voice[!c->active].base ? 0 : LIMIT;
    c->crossing = c->steepest = 0;
    c->splice = c->length / 8;
    if (c->splice > 32) c->splice = 32;
    c->inverse_splice = 1.f / (1 + c->splice);
    c->pending = 0;
    // A shortened interval (retrig, offset or a new note) must finish
    // the previous crossfade continuously before its voice is recycled.
    if (c->fade > n) {
        c->fade = n;
        c->slope = c->weight / n;
    }
}

static void replace(Channel *c, const Framesynth *s, const uint8_t *p)
{
    Voice *old = &c->voice[c->active];
    old->step = c->previous ? c->previous : s->step;
    c->previous = 0;
    c->active ^= 1;
    Voice *v = &c->voice[c->active];
    v->base = c->base;
    v->length = c->length;
    // Align the strongest rising crossings so two copies of a steady
    // note don't cancel halfway through a long linear crossfade.
    v->origin = c->crossing / c->length;
    // Simultaneous frames must preserve the input's stereo phase, including
    // inverted channels. The left lane has already swapped on this sample.
    const Channel *left = &s->ch[0];
    if (c != left && !p[OFFSET] && left->weight == 1.f && left->fade &&
        left->voice[left->active].length == c->length)
        v->origin = left->voice[left->active].origin;
    v->phase = old->length ? old->phase - old->origin + v->origin : 0.f;
    if (v->phase < 0.f) v->phase += 1.f;
    if (v->phase >= 1.f) v->phase -= 1.f;
    unsigned fade = old->length ? (unsigned)(c->duration * (.01f * p[DECAY]) + .5f) : 0;
    c->fade = fade < SEAM ? SEAM : fade;
    c->weight = 1.f;
    c->slope = 1.f / c->fade;
}

INLINE float play(Channel *c, unsigned bank, float step)
{
    Voice *v = &c->voice[bank];
    const int16_t *src = c->pcm[bank] + v->base;
    float pos = v->phase * v->length;
    unsigned i = (unsigned)pos;
    if (i >= v->length) { i = 0; pos = 0; }
    unsigned j = i + 1 == v->length ? 0 : i + 1;
    float sample = src[i] + (pos - i) * (src[j] - src[i]);
    v->phase += step;
    if (v->phase >= 1.f) v->phase -= 1.f;
    return sample * SCALE;
}

static float process_channel(Channel *c, const Framesynth *s, const uint8_t *p, float dry)
{
    if (c->delay) --c->delay;
    else if (c->pending) {
        // Test availability at the actual (possibly delayed) channel tick.
        if (c->remaining) c->pending = 0;
        else capture(c, s, p);
    }
    float x = dry;
    const Filter *f = &s->filter;
    if (f->g) {
        x = lowpass(x, c->z, f->g, f->a);
        x = lowpass(x, c->z + 2, f->g, f->b);
    }
    float wet = dry;
    if (c->voice[c->active].length) {
        wet = play(c, c->active, s->step);
        if (c->fade) {
            Voice *tail = &c->voice[!c->active];
            float from = tail->length ? play(c, !c->active, p[HOLD] ? tail->step : s->step) : dry;
            wet += (from - wet) * c->weight;
            c->weight = (c->fade - 1) * c->slope;
            if (!--c->fade) c->weight = 0;
        }
    }
    if (c->remaining) {
        if (c->skip) --c->skip;
        else {
            c->skip = c->stride - 1;
            int16_t *dest = c->pcm[!c->active] + c->base;
            unsigned i = c->index++;
            x = smaller(32767.f, larger(-32768.f, x * (1.f / SCALE)));
            unsigned left = c->length - i;
            if (left <= c->splice) {
                float t = left * c->inverse_splice;
                x = dest[0] + (x - dest[0]) * (t*t*(3.f - 2.f*t));
            }
            if (i && x > 0 && dest[i-1] <= 0 && x - dest[i-1] > c->steepest) {
                c->steepest = x - dest[i-1];
                c->crossing = i - x / c->steepest;
            }
            dest[i] = (int16_t)(x + (x < 0 ? -.5f : .5f));
        }
        if (!--c->remaining) replace(c, s, p);
    }
    return wet;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Framesynth *s = state;
    const int32_t *raw = llfx_raw_input(p);
    unsigned momentary = p[FLAGS] >> 7;
    uint8_t presses = llfx_foot_presses(p, LLFX_FOOT_UP);
    unsigned held = llfx_foot_held(p, LLFX_FOOT_UP);
    unsigned fresh = !s->initialized;
    unsigned reset = p[LLFX_RESET];
    unsigned pressed = !fresh && !reset && s->cancel == p[LLFX_HOLD_CANCEL] && presses != s->presses;
    if (fresh) {
        s->rate_rng = 0xc651ab3bu;
        s->initialized = 1;
    }
    if (!fresh && (reset || s->cancel != p[LLFX_HOLD_CANCEL])) s->blocked = held;
    if (!held || pressed) s->blocked = 0;
    unsigned active = !momentary || (held && !s->blocked);
    unsigned restart = fresh || reset || !s->running || s->momentary != momentary || (momentary && pressed);
    s->momentary = momentary;
    s->presses = presses;
    s->cancel = p[LLFX_HOLD_CANCEL];
    s->running = active;
    if (reset) {
        forget_pitch(&s->detector);
        s->votes = s->stale = 0;
        s->level = s->period = s->step = s->filter.g = 0;
    }
    if (active && restart && (fresh || reset || !s->mix)) {
        s->cycle_left = 0;
        s->fraction = .5f;
        for (unsigned j = 0; j < 2; ++j) {
            Channel *c = s->ch + j;
            c->voice[0].length = c->voice[1].length = 0;
            c->remaining = c->fade = c->pending = c->delay = 0;
            c->previous = 0;
        }
    }
    unsigned changed = s->controls != llfx_clock_word(p, 0);
    const Controls ctl = {
        .period = llfx_sync_frames(p, 48.f * llfx_bits(p, RATE * 8, 16)),
        .chance = p[RANDOM], .triplets = (p[FLAGS] >> 1) & 1
    };
    unsigned attack = (p[FLAGS] & 1) ? p[LLFX_INPUT_ATTACK] : 0;
    float target = active ? .01f * p[MIX] : 0.f;
    if (fresh) s->mix = target;
    if (s->target != target) {
        s->target = target;
        s->mix_left = SEAM;
        s->delta = (target - s->mix) * (1.f / SEAM);
    }
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        if (raw) {
            float x = (llfx_raw_input_sample(raw,i,0) + llfx_raw_input_sample(raw,i,1)) *
                      (1.f / (2 * LLFX_FS));
            if (!s->period && s->level < .006f && absv(x) >= .006f) {
                forget_pitch(&s->detector);
                s->votes = 0;
            }
            s->level = larger(absv(x), s->level * .9998f);
            Pitch pitch;
            if (s->stale < 48000) ++s->stale;
            if (detect(&s->detector, x, 1, &pitch)) changed |= observe(s, pitch);
        }
        if (changed) {
            configure(s, p);
            changed = 0;
        }
        unsigned rephase = restart || attack == i + 1;
        if (active && s->period && (rephase || !s->cycle_left)) {
            if (rephase) s->fraction = .5f;
            restart = 0;
            s->cycle_left = cycle_duration(s, &ctl);
            for (unsigned j = 0; j < 2; ++j) {
                Channel *c = s->ch + j;
                // On an explicit attack discard only the unfinished write.
                // Regular ticks never truncate a capture longer than RATE.
                if (rephase) c->remaining = 0;
                c->pending = s->cycle_left;
                c->delay = j ? (unsigned)(s->cycle_left * (.005f * p[OFFSET]) + .5f) : 0;
            }
        }
        if (active && s->cycle_left) --s->cycle_left;
        if (active || s->mix_left) {
            for (unsigned j = 0; j < 2; ++j) {
                float dry = pcm[j];
                float wet = process_channel(&s->ch[j], s, p, dry);
                if (s->mix && dry != wet) pcm[j] = llfx_audio_sample(dry + (wet - dry) * s->mix);
            }
            if (s->mix_left) {
                s->mix += s->delta;
                if (!--s->mix_left) s->mix = s->target;
            }
        }
    }
}
