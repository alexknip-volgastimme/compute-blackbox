// SPDX-License-Identifier: GPL-3.0-only
#include "../dsp.h"
#include "levels.h"

// Keep the v9 control interval independent of the host slice size.
enum { CONTROL_FRAMES = 32, TICKS = CONTROL_FRAMES / 2 };

// Disjoint rotating delay lines grouped into power-of-two banks. The
// cursor decrements once per tank tick. Each arc includes its write tap.
enum {
    B1 = 8192, B2 = B1 + 4096, B3 = B2 + 2048, B4 = B3 + 1024, B5 = B4 + 512,
    RING = B5 + 256, PRED = 3000,
    PRE_L = 0, PRE_R = PRE_L + PRED + 1, F2 = PRE_R + PRED + 1, IN_R1 = F2 + 2082,
    F3 = B1, F0 = F3 + 2588, IN_R2 = F0 + 1278, IN_L1 = IN_R2 + 164,
    F1 = B2, VOICE_L = F1 + 1622,
    VOICE_R = B3, AP3 = VOICE_R + 490, IN_L2 = AP3 + 380,
    AP2 = B4, AP0 = AP2 + 356,
    AP1 = B5
};
// Voice reads include up to 135 samples of travel and a second interpolation tap.
_Static_assert(IN_R1 + 80 <= B1 && IN_L1 + 54 <= B2 && VOICE_L + 408 <= B3 &&
               IN_L2 + 128 <= B4 && AP0 + 114 <= B5 && AP1 + 246 <= RING, "delay arcs");

typedef struct {
    unsigned pred, len[4];
} Taps;

typedef struct {
    float in[4], out[4], dc;
} Channel;

typedef struct { float c, s; } Rotation;

typedef struct {
    Taps taps[2];
    unsigned bank, geometry, cursor, age;
    float fade;
    float gain, damping, diffusion, early, depth, rate, angle;
    float phase_l, phase_r, peak;
    float travel_l, travel_r;
    float pole[4];
    unsigned base[4], mask[4];
    Channel channel[2];
    float step_l, step_r, pole_coeff, shelf, trim, voice, center, inject;
    Rotation sum_rotation, diff_rotation;
    LlfxLevels levels;
} Control;

typedef struct {
    Control s;
    float ring[RING];
} Reverb;
_Static_assert(sizeof(Reverb) == 64820, "manifest state size");

INLINE unsigned bank_mask(unsigned base)
{
    unsigned size = base < B1 ? 8192 : base < B2 ? 4096 : base < B3 ? 2048 :
                    base < B4 ? 1024 : base < B5 ? 512 : 256;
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
    // Match the async return's integer boundary and the host's per-frame ramp.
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

INLINE void geometry(Taps *t, const uint8_t *p)
{
    float scale = (.38f + .0062f * p[1]) * (p[0] == 0 ? .49f : p[0] == 1 ? .76f : 1.f);
    t->pred = 24u * p[6];  // no async send/return to subtract
    t->len[0] = (unsigned)(1277.f * scale);
    t->len[1] = (unsigned)(1621.f * scale);
    t->len[2] = (unsigned)(2081.f * scale);
    t->len[3] = (unsigned)(2587.f * scale);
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

INLINE float feedback_tap(const Reverb *r, unsigned base, unsigned mask, unsigned n)
{
    return n <= r->s.age ? r->ring[address(r, base, mask, n)] : 0.f;
}

INLINE void update(Control *s, const uint8_t *p)
{
    unsigned first = !s->geometry;
    if (first) {
        s->base[0] = F0; s->base[1] = F1; s->base[2] = F2; s->base[3] = F3;
        s->mask[0] = bank_mask(F0); s->mask[1] = bank_mask(F1);
        s->mask[2] = bank_mask(F2); s->mask[3] = bank_mask(F3);
    }
    unsigned key = 1u + p[0] + ((unsigned)p[1] << 8) + ((unsigned)p[6] << 16);
    unsigned bank = s->bank;
    Taps *a = &s->taps[bank], *b = &s->taps[bank ^ 1];
    if (key != s->geometry && s->fade == 0.f) {
        geometry(first ? a : b, p);
        if (!first) s->fade = 1.f / 1024.f;
        s->geometry = key;
    }
    float smooth = first ? 1.f : .032f;  // about 20 ms at the 32-frame job rate
    unsigned plate = p[0] == 0, hall = p[0] == 1;
    float size = .38f + .0062f * p[1];
    float decay = .01f * p[2];
    float rt = plate ? .45f + 8.f * decay * decay :
               hall ? .85f + 20.f * decay * decay : 3.f + 97.f * decay * decay;
    float diffusion = plate ? .71f : hall ? .56f : .65f;
    float mean = 1891.5f * size * (plate ? .49f : hall ? .76f : 1.f);
    // Low-frequency group delay of the feedback allpasses.
    mean += 234.f * (1.f - diffusion) / (1.f + diffusion);
    float feedback = exp2_control((-9.9657843f / 24000.f) * mean / rt);
    s->gain = approach(s->gain, feedback < .9985f ? feedback : .9985f, smooth);
    // Wire range 0..200, displayed as -100..+100%. At the centre
    // reproduce the old DAMPING=0 coefficient, including its rounding.
    const float neutral = .08f + .9f;
    int damping = (int)p[3] - 100;
    float bright = 1.f - .0089f * (damping > 0 ? damping : 0);
    float target = damping < 0 ? neutral - .01f * damping : .08f + .9f * bright * bright;
    s->damping = approach(s->damping, target, smooth);
    float pole = s->damping, shelf = 0.f, trim = 1.f;
    if (pole > neutral) {
        // A first-order high shelf in each feedback arm, not an output EQ.
        // Parameterize its DC and Nyquist gains, then cap the maximum
        // combined feedback magnitude to keep even BLACKHOLE stable.
        float t = pole - neutral;
        pole = neutral - .90f * t / (.15f + .85f * t);
        float low_nyquist = pole / (2.f - pole);
        float high_nyquist = neutral / (2.f - neutral) + .40f * t;
        shelf = (high_nyquist - low_nyquist) / (1.f - low_nyquist);
        float ceiling = 1.f - (1.f - s->gain) * (1.f - .75f * t);
        if (ceiling > .9985f) ceiling = .9985f;
        float loop_peak = s->gain * larger(1.f, high_nyquist);
        if (loop_peak > ceiling) trim = ceiling / loop_peak;
    }
    s->diffusion = approach(s->diffusion, diffusion, smooth);
    s->early = approach(s->early, plate ? .52f : hall ? .27f : .08f, smooth);
    s->angle = approach(s->angle, plate ? .41f : hall ? .53f : .32f, smooth);
    s->depth = approach(s->depth, p[4] * .01f, smooth);
    float rate = .01f * p[5];
    s->rate = approach(s->rate, llfx_sync_hz(p,(.12f + .54f * rate + .78f * rate * rate) * (plate ? 1.f : hall ? .91f : .69f)), smooth);
    const float dt = CONTROL_FRAMES * (1.f / 48000.f);
    s->phase_l = wrap1(s->phase_l + s->rate * dt);
    s->phase_r = wrap1(s->phase_r + s->rate * (.737f * dt));
    if (!s->depth && !s->travel_l && !s->travel_r) {
        s->step_l = s->step_r = 0.f;
        s->sum_rotation = s->diff_rotation = rotation(s->angle);
    } else {
        float matrix_depth = s->depth * (plate ? .13f : hall ? .37f : .61f);
        float excursion = s->depth * (plate ? 72.f : hall ? 112.f : 135.f) / (1.f + 2.f * s->rate);
        float lfo_l = lfo_sin(s->phase_l);
        float goal_l = excursion * lfo_l;
        float goal_r = excursion * lfo_sin(wrap1(s->phase_r + .46f));
        if (first) { s->travel_l = goal_l; s->travel_r = goal_r; }
        s->step_l = travel_step(s->travel_l, goal_l);
        s->step_r = travel_step(s->travel_r, goal_r);
        s->sum_rotation = rotation(s->angle + matrix_depth * lfo_l);
        s->diff_rotation = rotation(s->angle + matrix_depth * lfo_sin(wrap1(s->phase_r + .311f)));
    }
    s->voice = .72f * s->depth;
    s->center = 1.f - .31f * s->depth;
    s->inject = .12f + .56f * (1.f - s->gain);
    s->pole_coeff = pole;
    s->shelf = shelf;
    s->trim = trim;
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
    llfx_levels_set(&s->levels, p[8], p[7]);
    for (unsigned i = 0; i < frames; i += 2, pcm += 4) {
        // Count tank ticks, including a control boundary inside a slice
        // after a live change of DMA size. Unsigned wrap preserves phase.
        if (!(s->cursor % TICKS)) update(s, p);
        Taps *a = &s->taps[s->bank], *b = &s->taps[s->bank ^ 1];
        float pole = s->pole_coeff, shelf = s->shelf, trim = s->trim;
        Rotation sum_rotation = s->sum_rotation, diff_rotation = s->diff_rotation;
        float voice = s->voice, center = s->center;
        float inject = s->inject;
        float g = s->diffusion;
        float in[2];
        for (unsigned ch = 0; ch < 2; ++ch) {
            unsigned pre = ch ? PRE_R : PRE_L;
            float x = down(&s->channel[ch], pcm[ch], pcm[ch+2]);
            write_tap(r, pre, x);
            in[ch] = (a->pred || s->fade) ? blended(r, pre, a->pred, b->pred) : x;
        }
        float in_l = in[0], in_r = in[1];
        // The centre and two detuned voices excite the input diffusers.
        // Two feedback arms move in the opposite direction on every return.
        s->travel_l += s->step_l;
        s->travel_r += s->step_r;
        write_tap(r, VOICE_L, in_l);
        write_tap(r, VOICE_R, in_r);
        if (voice != 0.f) {
            in_l = center * in_l + voice * fractional(r, VOICE_L, 271.f + s->travel_l);
            in_r = center * in_r + voice * fractional(r, VOICE_R, 353.f + s->travel_r);
        }
        in_l = diffuser(r, IN_L2, 127, diffuser(r, IN_L1, 53, in_l, g), g);
        in_r = diffuser(r, IN_R2, 163, diffuser(r, IN_R1, 79, in_r, g), g);

        float y[4];
        for (unsigned arm = 0; arm < 4; ++arm) {
            unsigned base = s->base[arm], mask = s->mask[arm];
            float x = feedback_tap(r, base, mask, a->len[arm]);
            if (s->fade != 0.f)
                x += s->fade * (feedback_tap(r, base, mask, b->len[arm]) - x);
            float z = approach(s->pole[arm], x, pole);
            s->pole[arm] = z;
            y[arm] = shelf == 0.f ? z : trim * (z + shelf * (x - z));
        }
        float y0 = y[0], y1 = y[1], y2 = y[2], y3 = y[3];
        float plus0 = y0 + y2, plus1 = y1 + y3, diff0 = y0 - y2, diff1 = y1 - y3;
        float w0 = sum_rotation.c * plus0 - sum_rotation.s * plus1;
        float w1 = diff_rotation.c * diff0 - diff_rotation.s * diff1;
        float w2 = sum_rotation.s * plus0 + sum_rotation.c * plus1;
        float w3 = diff_rotation.s * diff0 + diff_rotation.c * diff1;
        float il = in_l * inject, ir = in_r * inject;
        write_tap(r, F0, limit_line(diffuser(r, AP0, 113, il + s->gain * w0, g)));
        write_tap(r, F1, limit_line(moving_diffuser(r, AP1, 173.f - .52f * s->travel_l, ir + s->gain * w1, g)));
        write_tap(r, F2, limit_line(moving_diffuser(r, AP2, 271.f - .60f * s->travel_r, -ir + s->gain * w2, g)));
        write_tap(r, F3, limit_line(diffuser(r, AP3, 379, il + s->gain * w3, g)));

        // Different projections of all four histories; both inputs excite the tank.
        float wet_l = .56f * (diff0 + plus1) + .31f * read_tap(r, F1, 149);
        float wet_r = .56f * (plus0 - diff1) - .31f * read_tap(r, F2, 211);
        stereo_return(s, pcm, s->early * in_l + wet_l,
                      s->early * in_r + wet_r);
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
