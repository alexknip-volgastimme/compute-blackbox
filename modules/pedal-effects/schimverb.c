// SPDX-License-Identifier: GPL-3.0-only
// SCHIMVERB v2. SCHWARZLOCH's BLACKHOLE diffusion and moving feedback
// rotations in the original three banks, with SOLA inside the tank.
#ifdef SCHIMVERB_F3
#include "dsp.h"
#else
#define PITCH_SEARCH_FRAMES 256
#include "pitch-grains.h"
#endif
#include "levels.h"

enum { CONTROL_FRAMES = 32, TICKS = CONTROL_FRAMES / 2 };
enum { DECAY, SIZE, TONE, PITCH, SHIMMER, WET, DRY, PRE, DEPTH, RATE };

// One descending cursor for three banks. Reserve a write slot in each
// arc, including one extra sample for interpolated allpass reads.
enum {
    B1 = 8192, B2 = B1 + 4096, BANKS = B2 + 512, PRED = 3000,
    PRE_L = 0, PRE_R = PRED + 1, F3 = PRE_R + PRED + 1, AP3 = F3 + 1852,
    F2 = B1, F1 = F2 + 1434, F0 = F1 + 1124, AP2 = F0 + 888,
    AP1 = AP2 + 304, AP0 = AP1 + 210,
    IN_L1 = B2, IN_L2 = IN_L1 + 54, IN_R1 = IN_L2 + 128, IN_R2 = IN_R1 + 80
};
_Static_assert(AP3 + 332 <= B1 && AP0 + 114 <= B2 && IN_R2 + 164 <= BANKS, "delay arcs");
#ifdef SCHIMVERB_F3
enum { WIDTH = 1248, START = 300, RANGE = 296 };
_Static_assert(START > RANGE && START + WIDTH + RANGE + 2 < AP3 - F3, "moving heads stay inside F3");
#else
enum { HISTORY = 1280, WIDTH = 880 };
_Static_assert(WIDTH + OFFSET + WINDOW + 4 + OFFSET / 8 + 20 <= HISTORY, "SOLA anchors");
#endif

typedef struct {
    unsigned pred;
    uint16_t len[4];
} Taps;

typedef struct {
    float in[4], out[4], dc;
} Channel;

typedef struct { float c, s; } Rotation;

typedef struct {
#ifdef SCHIMVERB_F3
    float phase, ratio, amount, dc;
    Filter aa[2];
    float offset[2], last_source, last_mix, source_age, mix_age;
#else
    Grain heads;
    Filter lp[3];
    float dc, ratio, amount;
    unsigned write, valid;
#endif
} Shift;

typedef struct {
    Taps taps[2];
    uint16_t base[4], mask[4];
    unsigned bank, geometry, cursor, age;
    float fade, gain, damping, depth, rate, inject;
    float phase_l, phase_r, peak, travel_l, travel_r, step_l, step_r;
    float pole[4], ratio, amount;
    Channel channel[2];
    Rotation sum_rotation, diff_rotation;
    Shift shift;
    LlfxLevels levels;
} Control;

typedef struct {
    Control s;
    float ring[BANKS];
#ifndef SCHIMVERB_F3
    float history[HISTORY + WINDOW];
#endif
} Reverb;
#ifdef SCHIMVERB_F3
_Static_assert(sizeof(Reverb) == 51508, "F3 state size");
#else
_Static_assert(sizeof(Reverb) == 56936, "SOLA state size");
#endif

INLINE unsigned bank_mask(unsigned base)
{
    unsigned size = base < B1 ? 8192 : base < B2 ? 4096 : 512;
    return size - 1;
}

INLINE unsigned address(const Reverb *r, unsigned base, unsigned mask, unsigned n)
{
    return (base & ~mask) + ((r->s.cursor + base + n) & mask);
}

INLINE float read_tap(const Reverb *r, unsigned base, unsigned n)
{
    return n <= r->s.age ? r->ring[address(r, base, bank_mask(base), n)] : 0.f;
}

INLINE void write_tap(Reverb *r, unsigned base, float x)
{
    r->ring[address(r, base, bank_mask(base), 0)] = x;
}

INLINE float blended(const Reverb *r, unsigned base, unsigned old, unsigned next)
{
    float a = read_tap(r, base, old);
    if (r->s.fade == 0.f) return a;
    return a + r->s.fade * (read_tap(r, base, next) - a);
}

INLINE float diffuser(Reverb *r, unsigned base, unsigned n, float x, float g)
{
    float y = read_tap(r, base, n);
    float w = x - g * y;
    write_tap(r, base, w);
    return y + g * w;
}

// Linear interpolation keeps moving reads inside the range of adjacent taps.
INLINE float fractional(const Reverb *r, unsigned base, float delay)
{
    unsigned n = (unsigned)delay;
    if (n > r->s.age) return 0.f;
    unsigned i = address(r, base, bank_mask(base), n);
    float a = r->ring[i];
    float fraction = delay - (float)n;
    if (!fraction) return a;
    float b = n == r->s.age ? 0.f : r->ring[address(r, base, bank_mask(base), n + 1)];
    return a + fraction * (b - a);
}

INLINE float moving_diffuser(Reverb *r, unsigned base, float delay, float x, float g)
{
    float y = fractional(r, base, delay);
    float w = x - g * y;
    write_tap(r, base, w);
    return y + g * w;
}

// Ramp between control-rate positions at the tank rate. Limit read speed
// during parameter edits as well as during normal oscillation.
INLINE float travel_step(float position, float target)
{
    float step = (target - position) * (2.f / CONTROL_FRAMES);
    return step < -.014f ? -.014f : step > .014f ? .014f : step;
}

// Half-band polyphase IIR. The two cascades approximate a half-sample
// relative delay over 0..9.65 kHz. Reverse the commutator on reconstruction.
INLINE float section(float *history, float x, float g)
{
    float y = *history + g * x;
    *history = x - g * y;
    return y;
}

INLINE float slow(float *s, float x)
{
    return section(s + 1, section(s, x, .075617f), .5337595f);
}

INLINE float fast(float *s, float x)
{
    return section(s + 1, section(s, x, .2729425f), .8290067f);
}

INLINE float down(Channel *c, int32_t even, int32_t odd)
{
    float x = .5f * (fast(c->in + 2, (float)even) + slow(c->in, (float)odd));
    c->dc += .003f * (x - c->dc);
    return x - c->dc;
}

INLINE float magnitude(float x) { return __builtin_fabsf(x); }
INLINE float larger(float x, float y) { return x > y ? x : y; }

// Link both channels after reconstruction, including filter overshoots.
// Instant attack, 140 ms recovery; normal levels pass at unity.
INLINE void stereo_return(Control *s, int32_t *pcm, float l, float r)
{
    float wet[4], peak = 0.f;
    for (unsigned ch = 0; ch < 2; ++ch) {
        float x = ch ? r : l;
        float *out = s->channel[ch].out;
        wet[ch] = slow(out, x);
        wet[ch+2] = fast(out + 2, x);
        peak = larger(peak, larger(magnitude(wet[ch]), magnitude(wet[ch+2])));
    }
    s->peak = larger(peak, s->peak * .9997f);
    // Calibrate the return after tank protection, before the WET fader.
    const float return_gain = 2.51188643f;  // +8 dB
    float trim = s->peak > 7460000.f ? (7460000.f * return_gain) / s->peak : return_gain;
    // Keep the integral wet boundary before the SDK level ramp.
    for (unsigned i = 0; i < 4; ++i) {
        if (!(i & 1)) llfx_levels_tick(&s->levels);
        float x = pcm[i] * s->levels.dry;
        if (s->levels.wet != 0.f)
            x += (int32_t)(wet[i] * trim) * s->levels.wet;
        pcm[i] = llfx_bus_sample(x);
    }
}

INLINE float approach(float x, float target, float k)
{
    return x + k * (target - x);
}

// Bilinear parametrization of a rotation. Each butterfly includes the
// normalization of the preceding sum/difference, independent of either LFO.
INLINE Rotation rotation(float t)
{
    float square = t * t;
    float norm = .70710678f / (1.f + square);
    return (Rotation){norm * (1.f - square), norm * (2.f * t)};
}

INLINE float limit_line(float x)
{
    return x < -134217728.f ? -134217728.f : x > 134217728.f ? 134217728.f : x;
}

#ifdef SCHIMVERB_F3
// Two sub-samples per 24 kHz tick. Even at +12 the distance between
// reads is at most one sample. Apply a fourth-order elliptic low-pass
// (7.2 kHz passband at 48 kHz) before decimation. Only the moving
// taps see that filter, leaving F3's ordinary read unchanged.
INLINE float antialias(Shift *v, float x)
{
    x = filter(v->aa, (Poles){.03788522f, -.93958333f, .30497078f}, x, 1.49687613f);
    return filter(v->aa+1, (Poles){1.f, -.89242472f, .72789944f}, x, .26483665f);
}

INLINE float transpose(Reverb *r, float x)
{
    Control *s = &r->s;
    Shift *v = &s->shift;
    v->ratio = approach(v->ratio, s->ratio, .003f);
    v->amount = s->amount ? approach(v->amount, s->amount, .004f)
                          : larger(0.f, v->amount - 1.f / 192.f);
    float phase = wrap1(v->phase + (1.f - v->ratio) / WIDTH);
    // A silent head starts near one of two fixed taps. Match its
    // distance from a rising zero crossing to the sounding head.
    // No waveform search or period estimate. Only change the offset
    // of the restarting head, never move an audible tap abruptly.
    float source = read_tap(r, F3, v->ratio > 1.f ? START + WIDTH : START);
    if (source > 0.f && v->last_source <= 0.f)
        v->source_age = source / (source - v->last_source);
    else v->source_age += 1.f;
    v->last_source = source;
    v->mix_age += v->ratio;
    if ((phase < .5f) != (v->phase < .5f)) {
        float offset = v->source_age - v->mix_age;
        unsigned head = magnitude(phase - v->phase) < .5f;
        v->offset[head] = magnitude(offset) <= RANGE ? offset : 0.f;
    }
    v->phase = phase;
    float a = START + WIDTH * phase + v->offset[0];
    float b = START + WIDTH * wrap1(phase + .5f) + v->offset[1];
    float t = 1.f - magnitude(2.f * phase - 1.f);
    float mix = t * t * (3.f - 2.f * t);
    float half = .5f * v->ratio;
    float even = approach(fractional(r, F3, b + half), fractional(r, F3, a + half), mix);
    float odd = approach(fractional(r, F3, b), fractional(r, F3, a), mix);
    if (odd > 0.f && v->last_mix <= 0.f)
        v->mix_age = v->ratio * odd / (odd - v->last_mix);
    v->last_mix = odd;
    antialias(v, even);
    float y = antialias(v, odd);
    v->dc += .012f * (y - v->dc);
    return v->amount * (.96f * (y - v->dc) - x);
}

#else
INLINE float head(const float *h, unsigned write, float delay)
{
    unsigned n = (unsigned)delay;
    unsigned i = write + HISTORY - n;
    if (i >= HISTORY) i -= HISTORY;
    float a = h[i], b = h[i ? i - 1 : HISTORY - 1];
    return a + (delay - n) * (b - a);
}

// Pre-filter only the transposed component. A 6th-order Butterworth
// at 3.9 kHz limits octave folding. Bleed sub-bass on every descent.
INLINE float bandpass(Shift *v, float x)
{
    v->dc += .018f * (x - v->dc);
    x = filter(v->lp, (Poles){.00381415f, -.5730448f, .09673946f}, x - v->dc, 2.f);
    x = filter(v->lp+1, (Poles){1.f, -.65193845f, .24773253f}, x, 2.f);
    return filter(v->lp+2, (Poles){1.f, -.85607821f, .63843169f}, x, 2.f);
}

INLINE float transpose(Shift *v, float *h, float x, float ratio, float amount)
{
    unsigned w = v->write;
    h[w] = bandpass(v, x);
    if (w < WINDOW) h[w + HISTORY] = h[w];
    v->write = w + 1 == HISTORY ? 0 : w + 1;
    // Do not align against invalid samples after reset or reactivation.
    if (v->valid < HISTORY) {
        ++v->valid;
        v->ratio = ratio;
        return x;
    }
    v->ratio = approach(v->ratio, ratio, .003f);
    v->amount = approach(v->amount, amount, .004f);
    PitchHeads p = pitch_heads_ring(&v->heads, h, HISTORY, w, WIDTH, (1.f - v->ratio) / WIDTH);
    float a = head(h, w, p.first), b = head(h, w, p.second);
    return approach(b, a, p.gain);
}

#endif
INLINE void update(Control *s, const uint8_t *p)
{
    unsigned first = !s->geometry;
    if (first) {
        s->base[0] = F0; s->base[1] = F1; s->base[2] = F2; s->base[3] = F3;
        s->mask[0] = bank_mask(F0); s->mask[1] = bank_mask(F1);
        s->mask[2] = bank_mask(F2); s->mask[3] = bank_mask(F3);
    }
    unsigned key = 1u + p[SIZE] + ((unsigned)p[PRE] << 8);
    // Spend more of the SIZE travel near the longest available lines.
    float room = .01f * p[SIZE];
    float size = .38f + .62f * room * (1.75f - .75f * room);
    if (key != s->geometry && !s->fade) {
        Taps *t = &s->taps[s->bank ^ !first];
        t->pred = 24u * p[PRE];
        t->len[0] = (unsigned)(887.f * size);
        t->len[1] = (unsigned)(1123.f * size);
        t->len[2] = (unsigned)(1433.f * size);
        t->len[3] = (unsigned)(1851.f * size);
        if (!first) s->fade = 1.f / 1024.f;
        s->geometry = key;
    }
    float smooth = first ? 1.f : .032f;
    float d = .01f * p[DECAY];
    // BLACKHOLE's quadratic decay law, scaled for the shorter SOLA tank.
    // 220 is the mean allpass length. Include its low-frequency delay.
    float mean = 1323.5f * size + 220.f * (.35f / 1.65f);
    // Short rooms need a shorter maximum to keep the last DECAY steps
    // below the safety ceiling instead of flattening the upper range.
    float rt = .65f + __builtin_fminf(69.f, .062f * mean) * d * d;
    float gain = exp2_control((-9.9657843f / 24000.f) * mean / rt);
    s->gain = approach(s->gain, gain < .9955f ? gain : .9955f, smooth);
    s->inject = .18f + .40f * (1.f - s->gain);
    float tone = .01f * p[TONE];
    s->damping = approach(s->damping, .11f + .87f * tone * (1.6f - .6f * tone), smooth);
    s->depth = approach(s->depth, p[DEPTH] * .01f, smooth);
    float rate = .01f * p[RATE];
    s->rate = approach(s->rate, .12f + .54f * rate + .78f * rate * rate, smooth);
    s->phase_l = wrap1(s->phase_l + s->rate * (TICKS / 24000.f));
    s->phase_r = wrap1(s->phase_r + s->rate * (.619f * TICKS / 24000.f));
    float l = lfo_sin(s->phase_l), r = lfo_sin(wrap1(s->phase_r + .39f));
    // At 0.12 Hz the travel is at most 33.88 samples. Both moving
    // diffusers still have room for the second interpolation tap.
    float excursion = 42.f * s->depth / (1.f + 2.f * s->rate);
    s->step_l = travel_step(s->travel_l, excursion * l);
    s->step_r = travel_step(s->travel_r, excursion * r);
    s->sum_rotation = rotation(.32f + .61f * s->depth * l);
    s->diff_rotation = rotation(.32f + .61f * s->depth * r);
    s->amount = p[PITCH] == 12 ? 0.f : p[SHIMMER] * .01f;
    if (s->amount) {
        s->ratio = exp2_control(((int)p[PITCH] - 12) / 12.f);
#ifdef SCHIMVERB_F3
        if (!s->shift.amount) s->shift.ratio = s->ratio;
#endif
    }
}

// As in SCHWARZLOCH, share the tap loop across all four arms. The
// geometry and bank indices fit in 16 bits, with no extra state.
INLINE float tank_read(const Reverb *r, unsigned base, unsigned mask, unsigned delay)
{
    return delay <= r->s.age ? r->ring[address(r, base, mask, delay)] : 0.f;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Reverb *r = state;
    Control *s = &r->s;
    if (p[LLFX_RESET]) {
        // Logical reset: invalidate every old tap without touching the audio ring.
        typedef unsigned __attribute__((may_alias)) Word;
        volatile Word *words = (volatile Word *)s;
        for (unsigned i = 0; i < sizeof(*s)/sizeof(Word); ++i) words[i] = 0;
    }
    llfx_levels_set(&s->levels, p[DRY], p[WET]);
    for (unsigned i = 0; i < frames; i += 2, pcm += 4) {
        // Count tank ticks, including a control boundary inside a slice
        // after a live change of DMA size. Unsigned wrap preserves phase.
        if (!(s->cursor % TICKS)) update(s, p);
        Taps *a = &s->taps[s->bank], *b = &s->taps[s->bank ^ 1];
        const float g = .65f;
        float in[2];
        for (unsigned ch = 0; ch < 2; ++ch) {
            unsigned pre = ch ? PRE_R : PRE_L;
            float x = down(&s->channel[ch], pcm[ch], pcm[ch+2]);
            write_tap(r, pre, x);
            in[ch] = blended(r, pre, a->pred, b->pred);
        }
        float in_l = diffuser(r, IN_L2, 127, diffuser(r, IN_L1, 53, in[0], g), g);
        float in_r = diffuser(r, IN_R2, 163, diffuser(r, IN_R1, 79, in[1], g), g);
        for (unsigned j = 0; j < 4; ++j) {
            unsigned base = s->base[j], mask = s->mask[j];
            float x = tank_read(r, base, mask, a->len[j]);
            if (s->fade != 0.f)
                x = approach(x, tank_read(r, base, mask, b->len[j]), s->fade);
            s->pole[j] = approach(s->pole[j], x, s->damping);
        }
        float y0 = s->pole[0], y1 = s->pole[1], y2 = s->pole[2], y3 = s->pole[3];
        float plus0 = y0 + y2, plus1 = y1 + y3, diff0 = y0 - y2, diff1 = y1 - y3;
        // Stagger the stereo reflections between the input diffusers and
        // the late field. Output taps only, outside the feedback matrix.
        float wet_l = .60f * (diff0 + plus1) + .32f * read_tap(r, F1, 149)
                      - .27f * read_tap(r, F3, 601);
        float wet_r = .60f * (plus0 - diff1) - .32f * read_tap(r, F2, 211)
                      + .27f * read_tap(r, F0, 463);

#ifdef SCHIMVERB_F3
        // Change just the F3 coordinate before the orthogonal matrix.
        // On disable, finish the envelope in at most 8 ms, then skip
        // both moving reads and the whole filter bank.
        if (s->amount || s->shift.amount) {
            float delta = transpose(r, y3);
            plus1 += delta;
            diff1 -= delta;
            if (!s->shift.amount) {
                s->shift.dc = 0.f;
                for (unsigned j = 0; j < 2; ++j)
                    s->shift.aa[j].z1 = s->shift.aa[j].z2 = 0.f;
            }
        }
#else
        // Replace the unit projection u=(1,1,1,1)/2. Both pair sums
        // receive the same delta; the three orthogonal components survive.
        Shift *v = &s->shift;
        if (s->amount || v->amount > .0001f) {
            float x = .5f * (plus0 + plus1);
            float shifted = transpose(v, r->history, x, s->ratio, s->amount);
            // Preserve the unshifted field as the octave builds. For
            // decorrelated returns the squared weights sum to
            // 1 - .16 m^2 (1 - m^2). The old linear fade lost half the
            // power in this projection at mid travel on every pass.
            float m = v->amount;
            float delta = .8f * m * (shifted - .5f * m * x);
            plus0 += delta;
            plus1 += delta;
        } else if (v->valid) {
            v->valid = v->heads.step = v->heads.pending = 0;
            v->amount = v->dc = 0.f;
            for (unsigned j = 0; j < 3; ++j) v->lp[j].z1 = v->lp[j].z2 = 0.f;
        }
#endif
        Rotation sum_rotation = s->sum_rotation, diff_rotation = s->diff_rotation;
        float inject = s->inject;
        s->travel_l += s->step_l;
        s->travel_r += s->step_r;
        float w0 = sum_rotation.c * plus0 - sum_rotation.s * plus1;
        float w1 = diff_rotation.c * diff0 - diff_rotation.s * diff1;
        float w2 = sum_rotation.s * plus0 + sum_rotation.c * plus1;
        float w3 = diff_rotation.s * diff0 + diff_rotation.c * diff1;
        float il = in_l * inject, ir = in_r * inject;
        write_tap(r, F0, limit_line(diffuser(r, AP0, 113, il + s->gain * w0, g)));
        write_tap(r, F1, limit_line(moving_diffuser(r, AP1, 173.f + s->travel_l, ir + s->gain * w1, g)));
        write_tap(r, F2, limit_line(moving_diffuser(r, AP2, 263.f + s->travel_r, -ir + s->gain * w2, g)));
        write_tap(r, F3, limit_line(diffuser(r, AP3, 331, il + s->gain * w3, g)));
        stereo_return(s, pcm, .10f * in_l + wet_l, .10f * in_r + wet_r);
        --s->cursor;
        if (s->age < PRED) ++s->age;
        if (s->fade > 0.f) {
            s->fade += 1.f / 1024.f;
            if (s->fade >= 1.f) {
                s->fade = 0.f;
                s->bank ^= 1;
            }
        }
    }
}
