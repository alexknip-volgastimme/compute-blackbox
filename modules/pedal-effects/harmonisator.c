// SPDX-License-Identifier: GPL-3.0-or-later
#include "pitch-ramp.h"

enum { PITCH_A, DELAY, FEEDBACK, MIX, PITCH_B, GLIDE, SENS, TRIG };
enum {
    WET_RATE = LLFX_SAMPLE_RATE / 2,
    MS = WET_RATE / 1000,
    DELAY_LENGTH = 80 * MS,
    PITCH_LENGTH = 1024,
    SWEEP = 30 * MS,
    MIN_TAP = 4,
    SPLICE_RANGE = 280,
    SPLICE_FADE = 64,
    DELAY_FADE = 12 * MS,
    CONTROL_FADE = 8 * MS,
    ATTACK_TICK = 16,             // 48 kHz frames per RAW peak observation
    ATTACK_HOLD = 60,             // 20 ms; covers the rectified low-B period
    ATTACK_COOLDOWN = 96,         // 32 ms
    EDGE_HOLD = 24                // 8 ms to corroborate a transient
};

typedef struct {
    float fast, slow, floor, edge_ref;
    int32_t prev_l, prev_r, slope_l, slope_r;
    unsigned peak, edge;
    uint8_t frames, hold, cooldown, armed, prime, edge_age, edge_ready;
} RawAttack;

typedef struct {
    Ramp pitch, feedback, mix;
    Filter input_filter, wet_filter;
    RawAttack attack;
    uint32_t phase;
    int32_t phase_step;
    float wet, dc_input, dc_output;
    float pitch_a, pitch_b;
    unsigned glide, delay, delay_next, delay_target, fade_left;
    unsigned delay_write, pitch_write, filled;
    float splice_error;
    uint16_t splice_ref, splice_tap, search, best, refine, offset, splice_left, splice_length;
    uint8_t last[8], half, use_b, ready;
    uint8_t head;
} Controls;

typedef struct {
    Controls c;
    float pitch[PITCH_LENGTH];
    int16_t delay[DELAY_LENGTH];
} Harmonizer;

_Static_assert(sizeof(Harmonizer) == 8140, "HARMONISATOR state size");
_Static_assert(SWEEP + MIN_TAP + SPLICE_RANGE + 1 < PITCH_LENGTH, "pitch taps must fit history");

INLINE float smoothstep(float x) { return x * x * (3.f - 2.f * x); }

static __attribute__((noinline)) float pitch_octaves(unsigned value)
{
    int offset = (int)value - 27;
    unsigned n = offset < 0 ? -offset : offset;
    unsigned cents;
    if (n >= 16) cents = (n - 15) * 100;
    else if (n <= 6) cents = n;
    else if (n <= 9) cents = 2 * (n - 3);
    else if (n <= 13) cents = 5 * (n - 7);
    else cents = 10 * (n - 10);
    return (offset < 0 ? -(float)cents : (float)cents) * (1.f / 1200.f);
}

static __attribute__((noinline)) unsigned glide_ticks(unsigned value)
{
    // Same detents as the manifest. The 0 ms setting takes 1 ms to dezipper.
    if (!value) return MS;
    if (value <= 10) return value * MS;
    if (value <= 25) return (10 + 2 * (value - 10)) * MS;
    if (value <= 41) return (40 + 5 * (value - 25)) * MS;
    if (value <= 59) return (120 + 10 * (value - 41)) * MS;
    if (value <= 74) return (300 + 20 * (value - 59)) * MS;
    return (600 + 50 * (value - 74)) * MS;
}

static __attribute__((noinline)) int32_t phase_step(float octaves)
{
    return (int32_t)((1.f - exp2_control(octaves)) * (4294967296.f / SWEEP));
}

static __attribute__((noinline)) void configure(Controls *c, const uint8_t *v, int reset)
{
    unsigned dirty = reset ? 255u : 0;
    for (unsigned i = 0; i < 8; ++i) {
        dirty |= (unsigned)(c->last[i] != v[i]) << i;
        c->last[i] = v[i];
    }
    if (dirty & (1u << PITCH_A)) c->pitch_a = pitch_octaves(v[PITCH_A]);
    if (dirty & (1u << PITCH_B)) c->pitch_b = pitch_octaves(v[PITCH_B]);
    if (dirty & (1u << GLIDE)) c->glide = glide_ticks(v[GLIDE]);
    if (dirty & (1u << SENS))
        c->attack.floor = 131072.f * exp2_control(v[SENS] * -.06f);
    if (dirty & (1u << DELAY)) c->delay_target = v[DELAY] * MS;
    if (dirty & (1u << FEEDBACK))
        ramp_to(&c->feedback, v[FEEDBACK] * .01f, reset ? 0 : CONTROL_FADE);
    if (dirty & (1u << MIX))
        ramp_to(&c->mix, v[MIX] * .01f, reset ? 0 : 2 * CONTROL_FADE);
    if (dirty & (1u << TRIG)) {
        c->use_b = 0;
        c->attack.fast = c->attack.slow = 0.f;
        c->attack.edge_ref = 0.f;
        c->attack.prev_l = c->attack.prev_r = c->attack.slope_l = c->attack.slope_r = 0;
        c->attack.edge = c->attack.edge_age = c->attack.edge_ready = 0;
        c->attack.peak = c->attack.frames = c->attack.hold = c->attack.cooldown = 0;
        c->attack.armed = 1;
        c->attack.prime = reset ? 0 : ATTACK_HOLD;
    }
    float target = c->use_b ? c->pitch_b : c->pitch_a;
    if (reset) {
        c->ready = 1;
        c->delay = c->delay_next = c->delay_target;
        c->pitch.value = c->pitch.target = target;
        c->phase = UINT32_C(0x80000000);
        c->phase_step = phase_step(target);
    } else if (target != c->pitch.target) {
        // Panel tweaks dezipper quickly. Returning to A on TRIG OFF uses GLIDE.
        ramp_to(&c->pitch, target, dirty & (1u << TRIG) ? c->glide : CONTROL_FADE);
    }
}

INLINE unsigned magnitude(int32_t sample) { return sample < 0 ? -sample : sample; }

INLINE void raw_frame(RawAttack *d, const int32_t *raw)
{
    int32_t l = llfx_raw_input_sample(raw, 0, 0), r = llfx_raw_input_sample(raw, 0, 1);
    unsigned a = magnitude(l), b = magnitude(r);
    unsigned peak = a > b ? a : b;
    if (peak > d->peak) d->peak = peak;

    // Measure transient curvature per channel; a stereo peak selector would
    // turn changes of the loudest channel into false edges.
    int32_t dl = l - d->prev_l, dr = r - d->prev_r;
    if (d->edge_ready == 2) {
        a = magnitude(dl - d->slope_l);
        b = magnitude(dr - d->slope_r);
        unsigned edge = a > b ? a : b;
        if (edge > d->edge) d->edge = edge;
    } else ++d->edge_ready;
    d->prev_l = l;
    d->prev_r = r;
    d->slope_l = dl;
    d->slope_r = dr;
}

static __attribute__((noinline)) int onset(RawAttack *d)
{
    float peak = (float)d->peak, prior = d->fast, edge = (float)d->edge;
    d->frames = 0;
    d->peak = d->edge = 0;
    // ENV SHAPER peak hold/fast-slow hysteresis and POLY24's held reference
    // for reattack. Require a rise over the held crest as well as over baseline.
    if (peak >= prior) {
        d->fast = peak;
        d->hold = ATTACK_HOLD;
    } else if (d->hold) --d->hold;
    else d->fast += .032f * (peak - prior);

    if (d->cooldown) --d->cooldown;
    if (edge > d->edge_ref * 1.55f) d->edge_age = EDGE_HOLD;
    else if (d->edge_age) --d->edge_age;
    d->edge_ref += (edge - d->edge_ref) * (edge > d->edge_ref ? .2f : .002f);
    if (d->prime) {                  // Establish the crest when enabling TRIG live.
        --d->prime;
        d->slow = d->fast;
        return 0;
    }
    if (prior < 1.08f * d->slow + .35f * d->floor) d->armed = 1;
    int fire = !d->cooldown && d->armed && peak > 1.04f * prior + .45f * d->floor &&
               peak > 1.12f * d->slow + d->floor && (d->edge_age || prior < d->floor);
    if (fire) {
        d->armed = 0;
        d->cooldown = ATTACK_COOLDOWN;
        d->edge_age = 0;
    }
    d->slow += (d->fast - d->slow) * (d->fast > d->slow ? .025f : .0075f);
    return fire;
}

INLINE float delay_read(const Harmonizer *s, unsigned tap, float input)
{
    if (!tap) return input;
    if (tap > s->c.filled) return 0.f;
    int index = (int)s->c.delay_write - (int)tap;
    if (index < 0) index += DELAY_LENGTH;
    return s->delay[index] * (1.f / 8192.f);
}

INLINE float predelay(Harmonizer *s, float input)
{
    Controls *c = &s->c;
    if (!c->fade_left && c->delay != c->delay_target) {
        c->delay_next = c->delay_target;
        c->fade_left = DELAY_FADE;
    }
    float sample = delay_read(s, c->delay, input);
    if (c->fade_left) {
        float blend = smoothstep(1.f - --c->fade_left * (1.f / DELAY_FADE));
        sample += blend * (delay_read(s, c->delay_next, input) - sample);
        if (!c->fade_left) c->delay = c->delay_next;
    }
    // Q13 gives the pre-delay +/-12 dBFS range. The swept history is float.
    s->delay[c->delay_write] = (int16_t)(input * 8192.f + (input < 0.f ? -.5f : .5f));
    if (++c->delay_write == DELAY_LENGTH) c->delay_write = 0;
    return sample;
}

INLINE float pitch_tap(float phase) { return MIN_TAP + SWEEP * phase; }

INLINE float pitch_read(const Harmonizer *s, float tap)
{
    unsigned whole = (unsigned)tap;
    if (whole > s->c.filled) return 0.f;
    unsigned index = s->c.pitch_write - whole;
    float near = s->pitch[index & (PITCH_LENGTH - 1)];
    float far = whole < s->c.filled ? s->pitch[(index - 1) & (PITCH_LENGTH - 1)] : 0.f;
    return near + (tap - whole) * (far - near);
}

INLINE float splice_error(const Harmonizer *s, unsigned candidate, unsigned ref)
{
    unsigned mask = PITCH_LENGTH - 1;
    float a = s->pitch[candidate & mask] - s->pitch[ref & mask];
    float b = s->pitch[(candidate - 3) & mask] - s->pitch[(ref - 3) & mask];
    float c = s->pitch[(candidate - 10) & mask] - s->pitch[(ref - 10) & mask];
    float d = s->pitch[(candidate - 23) & mask] - s->pitch[(ref - 23) & mask];
    return a*a + b*b + c*c + d*d;
}

static __attribute__((noinline)) void splice_search(Harmonizer *s)
{
    Controls *c = &s->c;
    enum { COARSE = SPLICE_RANGE / 8 + 1, FINE = 15 };
    // Two candidates per wet tick. A single fixed set of waveform samples
    // serves the whole search. Neither the read rates nor note content are analyzed.
    for (unsigned i = 0; i < 2; ++i) {
        unsigned n = c->search - 1;
        unsigned offset = n < COARSE ? n * 8 : c->refine + n - COARSE;
        float error = splice_error(s, c->splice_tap - offset, c->splice_ref);
        if (error < c->splice_error) {
            c->splice_error = error;
            c->best = offset;
        }
        if (++c->search == COARSE + 1) {
            unsigned start = c->best < 7 ? 0 : c->best - 7;
            c->refine = start > SPLICE_RANGE - FINE + 1 ? SPLICE_RANGE - FINE + 1 : start;
        }
        if (c->search == COARSE + FINE + 1) {
            c->search = 0;
            c->splice_left = c->splice_length = SPLICE_FADE;
            break;
        }
    }
}

INLINE float transpose(Harmonizer *s, float sample)
{
    Controls *c = &s->c;
    if (c->pitch.left) {
        // Compute from remaining time so a 2 s glide cannot accumulate rounding error.
        c->pitch.value = c->pitch.target - c->pitch.step * --c->pitch.left;
        c->phase_step = phase_step(c->pitch.value);
    }
    // Both read speeds are 2^pitch. Only the silent head wraps or is aligned.
    c->phase += (uint32_t)c->phase_step;
    // A wrapping Q32 accumulator preserves small rates around unison.
    uint32_t active = c->phase ^ ((uint32_t)c->head << 31);
    float a = (active >> 8) * (1.f / 16777216.f);
    float b = a < .5f ? a + .5f : a - .5f;
    s->pitch[c->pitch_write] = sample;
    float tap = pitch_tap(a) + c->offset;
    float wet = pitch_read(s, tap);
    if (c->splice_left) {
        // A time-domain fade finishes even when GLIDE brings the sweep to zero.
        float blend = smoothstep(1.f - --c->splice_left * (c->splice_length == SPLICE_FADE ?
                                 1.f / SPLICE_FADE : 2.f / SPLICE_FADE));
        wet += blend * (pitch_read(s, pitch_tap(b) + c->best) - wet);
        if (!c->splice_left) {
            c->head ^= 1;
            c->offset = c->best;
        }
    } else if (c->search) splice_search(s);
    else if ((a < .25f && c->phase_step < 0) || (a > .75f && c->phase_step > 0)) {
        c->best = 0;
        if (c->filled < PITCH_LENGTH || a < .2f || a > .8f) {
            // Startup or a fast reversal close to wrap: both taps are still valid.
            c->splice_left = c->splice_length = SPLICE_FADE / 2;
        } else {
            c->splice_ref = c->pitch_write - (unsigned)tap;
            c->splice_tap = c->pitch_write - (unsigned)pitch_tap(b);
            c->splice_error = 1.e9f;
            c->search = 1;
        }
    }
    c->pitch_write = (c->pitch_write + 1) & (PITCH_LENGTH - 1);
    if (c->filled < DELAY_LENGTH) ++c->filled;
    return wet;
}

static __attribute__((noinline)) float wet_step(Harmonizer *s, float input)
{
    Controls *c = &s->c;
    float regen = tick(&c->feedback) * c->dc_output;
    regen = regen > 1.2f ? 1.2f : regen < -1.2f ? -1.2f : regen;
    regen *= 1.f - regen * regen * (1.f / 4.32f);
    float sum = input + regen;
    sum = sum > 3.99975586f ? 3.99975586f : sum < -4.f ? -4.f : sum;
    float shifted = transpose(s, predelay(s, sum));
    // 6.5 kHz Butterworth at 24 kHz. Each repeat passes this filter again.
    float wet = filter(&c->wet_filter, (Poles){.332301015f, .153464772f, .175739289f}, shifted, 2.f);
    c->dc_output = wet - c->dc_input + .995f * c->dc_output;
    c->dc_input = wet;
    return wet;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Harmonizer *s = state;
    Controls *c = &s->c;
    int reset = p[LLFX_RESET] || !c->ready;
    if (reset) {
        // The valid-history count invalidates both rings without a bulk clear in the IRQ.
        volatile uint32_t *words = (volatile uint32_t *)c;
        for (unsigned i = 0; i < sizeof(*c) / sizeof(*words); ++i) words[i] = 0;
    }
    const uint8_t *v = llfx_parameter_data(p);
    configure(c, v, reset);
    const int32_t *raw = v[TRIG] ? llfx_raw_input(p) : 0;
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        if (raw) {
            raw_frame(&c->attack, raw);
            raw += 2;
            if (++c->attack.frames == ATTACK_TICK && onset(&c->attack)) {
                c->use_b ^= 1;
                ramp_to(&c->pitch, c->use_b ? c->pitch_b : c->pitch_a, c->glide);
            }
        }
        // 6 kHz Butterworth anti-alias at 48 kHz, followed by 2:1 decimation.
        float input = filter(&c->input_filter, (Poles){.097631073f, -.942809042f, .333333333f},
                             llfx_mono(pcm) * (1.f / LLFX_FS), 2.f);
        float wet = c->wet;
        if (c->half) {
            c->wet = wet_step(s, input);
            wet = .5f * (wet + c->wet);
        }
        c->half ^= 1;
        float mix = tick(&c->mix);
        if (mix > 0.f) {
            float out = wet * (LLFX_FS * mix);
            float dry = 1.f - mix;
            pcm[0] = llfx_audio_sample(pcm[0] * dry + out);
            pcm[1] = llfx_audio_sample(pcm[1] * dry + out);
        }
    }
}
