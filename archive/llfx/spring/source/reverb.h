// SPDX-License-Identifier: GPL-3.0-or-later
// Pitschmaschine rv_front, rv_fdn and rv_plate. Each LLFX has a fixed
// topology; its tank layout becomes immediate offsets in native text.
#include "dsp.h"
#if SHIMMER
#define GRAIN_RING 2048
#define GRAIN_OFFSET 640
#define GRAIN_CORR 256
#define GRAIN_RESET 1
#include "grains.h"
#endif
_Static_assert(LLFX_WET_FRAMES == 32, "wet pipeline compensation assumes two 32-frame jobs");

#define RATE_RATIO (24000.f / 44100.f)
#define PLATE_RATIO (24000.f / 29761.f)
#define PLATE_SCALE (PLATE_RATIO * (16384.f / 18209.f) * .98f) // donor rv_layout second pass at 48 kHz
#define DIFF_SCALE ((PLATE ? PLATE_SCALE : PLATE_RATIO) * (SIZE < 1.f ? .4f + .6f * SIZE : 1.f))
#define DEPTH (PLATE ? 16.f * PLATE_RATIO : MODULATION * RATE_RATIO)
#define LENGTH(fdn, plate) (PLATE ? (plate) * PLATE_SCALE : (fdn) * SIZE * RATE_RATIO)
// Remove the worker's two-block transport from the pre-delay and ER taps.
enum {
    PRE_NOMINAL = 24 * PRE_MS + 1,
    PRE = PRE_NOMINAL > LLFX_WET_FRAMES ? PRE_NOMINAL - LLFX_WET_FRAMES : 1,
    SPAN = 24 * ER_MS,
    EXT = (int)(2.f * DEPTH) + 3,
    N0 = PRE + SPAN + 2,
    N1 = (int)(142 * DIFF_SCALE) + 1,
    N2 = (int)(107 * DIFF_SCALE) + 1,
    N3 = (int)(379 * DIFF_SCALE) + 1,
    N4 = (int)(277 * DIFF_SCALE) + 1,
    N5 = (int)LENGTH(1171, 672) + EXT,
    N6 = (int)LENGTH(1373, 4453) + (PLATE ? 0 : EXT),
    N7 = (int)LENGTH(1601, 1800) + (PLATE ? 0 : EXT),
    N8 = (int)LENGTH(1847, 3720) + (PLATE ? 0 : EXT),
    N9 = (int)LENGTH(2111, 908) + (PLATE ? EXT : 0),
    N10 = (int)LENGTH(2393, 4217),
    N11 = (int)LENGTH(2689, 2656),
    N12 = (int)LENGTH(3011, 3163),
    B0 = 0,
    B1 = N0 + 1,
    B2 = B1 + N1 + 1,
    B3 = B2 + N2 + 1,
    B4 = B3 + N3 + 1,
    B5 = B4 + N4 + 1,
    B6 = B5 + N5 + 1,
    B7 = B6 + N6 + 1,
    B8 = B7 + N7 + 1,
    B9 = B8 + N8 + 1,
    B10 = B9 + N9 + 1,
    B11 = B10 + N10 + 1,
    B12 = B11 + N11 + 1,
    END = B12 + N12 + 1,
    CAPACITY = END <= 4096    ? 4096
               : END <= 8192  ? 8192
               : END <= 16384 ? 16384
                              : 32768
};
_Static_assert(END <= CAPACITY, "tank layout exceeds ring");

typedef struct {
    unsigned cursor, age, side_write, controls;
    Filter hp, lp;
    Poles tone;
    float phase, rq, envelope, fade, held;
#if PLATE
    float bandwidth, left, right, damping[2], decay, damp, diffuser;
#else
    float phase2, line[8], gain[8], pole[8];
#endif
#if SPRING
    float spring[6];
#endif
#if GATED
    unsigned hold;
    float gate_env, gate;
#endif
#if SHIMMER
    Grain octave;
    float shift_lp, shift_hp, feedback;
#endif
} Tank;
typedef struct {
    Tank tank;
    int16_t ring[CAPACITY];
    float side[512];
#if SHIMMER
    History pitch;
#endif
} Reverb;
_Static_assert(sizeof(Reverb) == STATE_BYTES, "manifest state size");

// Each unit shares a rotating pointer. Its writes are never more than its
// allocated length away from its reads. Age masks only pre-reset samples.
INLINE float tap(Reverb *r, unsigned base, unsigned delay)
{
    Tank *s = &r->tank;
    if (delay > s->age) return 0.f;
    return r->ring[(s->cursor + base + delay) & (CAPACITY - 1)];
}
INLINE float moving_tap(Reverb *r, unsigned base, float delay)
{
    unsigned n = (unsigned)delay;
    float a = tap(r, base, n), b = tap(r, base, n + 1);
    return a + (delay - n) * (b - a);
}
INLINE void put(Reverb *r, unsigned base, float x)
{
    Tank *s = &r->tank;
    x += x < 0 ? -s->rq : s->rq;
    r->ring[(s->cursor + base) & (CAPACITY - 1)] = (int16_t)(x > 32767.f    ? 32767.f
                                                             : x < -32767.f ? -32767.f
                                                                            : x);
}
INLINE float diffuse(Reverb *r, unsigned base, unsigned n, float x, float g)
{
    float t = tap(r, base, n), w = x - g * t;
    put(r, base, w);
    return t + g * w;
}

#if !PLATE
INLINE float positive_root(float x)
{
    union {
        float f;
        unsigned u;
    } a = {x};
    a.u = (a.u >> 1) + 0x1fc00000u;
    float y = .5f * (a.f + x / a.f);
    return .5f * (y + x / y);
}

INLINE void line_decay(Tank *s, int i, float length, float lf, float hf)
{
    float gain = exp2_control(length * lf), ratio = exp2_control(length * hf);
    float a = 1.f - ratio * ratio, b = 1.f - .5f * ratio * ratio; // cos(2 pi 4k/24k)
    float pole = a / (b + positive_root((b - a) * (b + a)));
    s->pole[i] = pole;
    s->gain[i] = gain * (1.f - pole);
}
#endif

INLINE void configure(Tank *s, unsigned decay, unsigned tone)
{
    float rt = RT_MIN + RT_RANGE * (decay * .01f);
    float lf = -9.9657843f / (rt * 24000.f);
#if PLATE
    float trip = (672 + 4453 + 1800 + 3720 + 908 + 4217 + 2656 + 3163) * PLATE_SCALE + 2.f * DEPTH;
    s->decay = exp2_control(.25f * trip * lf);
    float d = s->decay + .15f;
    s->diffuser = d > .5f ? .5f : d < .25f ? .25f : d;
    s->damp = .35f - .003f * tone;
#else
    float hf = lf * (1.f / (HF_MIN + HF_RANGE * (tone * .01f)) - 1.f);
    s->gain[0] = LENGTH(1171, 0) + DEPTH;
    s->gain[1] = LENGTH(1373, 0) + DEPTH;
    s->gain[2] = LENGTH(1601, 0) + DEPTH;
    s->gain[3] = LENGTH(1847, 0) + DEPTH;
    s->gain[4] = LENGTH(2111, 0);
    s->gain[5] = LENGTH(2393, 0);
    s->gain[6] = LENGTH(2689, 0);
    s->gain[7] = LENGTH(3011, 0);
    for (int i = 0; i < 8; ++i) line_decay(s, i, s->gain[i], lf, hf);
#endif
    // RBJ lowpass at 48 kHz; w stays in [0,pi/2].
    float w = (SPRING ? 2500.f + 25.f * tone : 3000.f + 90.f * tone) * (6.28318531f / 48000.f);
    float z = w * w;
    float sn = w * (1.f + z * (-1.f / 6 + z * (1.f / 120 + z * (-1.f / 5040 + z / 362880))));
    float cs = 1.f + z * (-.5f + z * (1.f / 24 + z * (-1.f / 720 + z * (1.f / 40320 - z / 3628800))));
    float alpha = sn * (SPRING ? .625f : 1.f / 1.4f), inv = 1.f / (1.f + alpha);
    s->tone = (Poles){.5f * (1.f - cs) * inv, -2.f * cs * inv, (1.f - alpha) * inv};
}

INLINE float tank_tick(Reverb *r, float in)
{
    Tank *s = &r->tank;
    put(r, B0, in * 16384.f);
    float d = tap(r, B0, PRE);
#if PLATE
    s->bandwidth += .9995f * (d - s->bandwidth);
    d = s->bandwidth;
#endif
    d = diffuse(r, B1, N1, d, .75f);
    d = diffuse(r, B2, N2, d, .75f);
    d = diffuse(r, B3, N3, d, .625f);
    d = diffuse(r, B4, N4, d, .625f);
    s->phase = wrap1(s->phase + (PLATE ? 1.f : .53f) / 24000.f);
    float m0 = DEPTH * (1.f + lfo_sin(s->phase));
    float m1 = DEPTH * (1.f + lfo_sin(wrap1(s->phase + .25f)));
#if PLATE
    float l = moving_tap(r, B5, LENGTH(0, 672) + m0);
    float x = d + s->right + .7f * l;
    put(r, B5, x);
    put(r, B6, l - .7f * x);
    float t = tap(r, B6, N6);
    s->damping[0] = t + (s->damping[0] - t) * s->damp;
    put(r, B8, diffuse(r, B7, N7, s->damping[0] * s->decay, s->diffuser));
    float left = tap(r, B8, N8) * s->decay;
    l = moving_tap(r, B9, LENGTH(0, 908) + m1);
    x = d + s->left + .7f * l;
    put(r, B9, x);
    put(r, B10, l - .7f * x);
    t = tap(r, B10, N10);
    s->damping[1] = t + (s->damping[1] - t) * s->damp;
    put(r, B12, diffuse(r, B11, N11, s->damping[1] * s->decay, s->diffuser));
    s->left = left;
    s->right = tap(r, B12, N12) * s->decay;
#define PL_TAP(unit, n)                                                                                 \
    tap(r, B##unit, (int)((n) * PLATE_RATIO) < N##unit ? (int)((n) * PLATE_RATIO) : N##unit - 1)
    float o = PL_TAP(10, 266) + PL_TAP(10, 2974) - PL_TAP(11, 1913) + PL_TAP(12, 1996) -
              PL_TAP(6, 1990) - PL_TAP(7, 187) - PL_TAP(8, 1066) + PL_TAP(6, 353) + PL_TAP(6, 3627) -
              PL_TAP(7, 1228) + PL_TAP(8, 2673) - PL_TAP(10, 2111) - PL_TAP(11, 335) - PL_TAP(12, 121);
    return o * (.3f / 16384.f);
#else
    s->phase2 = wrap1(s->phase2 + .79f / 24000.f);
    float y[8];
    y[0] = moving_tap(r, B5, LENGTH(1171, 0) + m0);
    y[1] = moving_tap(r, B6, LENGTH(1373, 0) + m1);
    y[2] = moving_tap(r, B7, LENGTH(1601, 0) + DEPTH * (1.f + lfo_sin(s->phase2)));
    y[3] = moving_tap(r, B8, LENGTH(1847, 0) + DEPTH * (1.f + lfo_sin(wrap1(s->phase2 + .25f))));
    y[4] = tap(r, B9, N9);
    y[5] = tap(r, B10, N10);
    y[6] = tap(r, B11, N11);
    y[7] = tap(r, B12, N12);
    const float h = .35355339f;
    float o = (y[0] - y[1] + y[2] - y[3] + y[4] - y[5] + y[6] - y[7]) * h;
    if (ER_GAIN > 0.f)
        o += ER_GAIN *
             (.95f * tap(r, B0, PRE + (int)(.11f * SPAN)) - .72f * tap(r, B0, PRE + (int)(.31f * SPAN)) +
              .5f * tap(r, B0, PRE + (int)(.57f * SPAN)) - .33f * tap(r, B0, PRE + SPAN));
    for (unsigned i = 0; i < 8; ++i) s->line[i] = s->gain[i] * y[i] + s->pole[i] * s->line[i];
    float *v = s->line;
    float a0 = v[0] + v[1], a1 = v[0] - v[1], a2 = v[2] + v[3], a3 = v[2] - v[3];
    float a4 = v[4] + v[5], a5 = v[4] - v[5], a6 = v[6] + v[7], a7 = v[6] - v[7];
    float b0 = a0 + a2, b1 = a1 + a3, b2 = a0 - a2, b3 = a1 - a3;
    float b4 = a4 + a6, b5 = a5 + a7, b6 = a4 - a6, b7 = a5 - a7;
    put(r, B5, (b0 + b4) * h + d);
    put(r, B6, (b1 + b5) * h - d);
    put(r, B7, (b2 + b6) * h + d);
    put(r, B8, (b3 + b7) * h - d);
    put(r, B9, (b0 - b4) * h + d);
    put(r, B10, (b1 - b5) * h - d);
    put(r, B11, (b2 - b6) * h + d);
    put(r, B12, (b3 - b7) * h - d);
    return o / 16384.f;
#endif
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Reverb *r = state;
    Tank *s = &r->tank;
    if (p[16]) {
        // Clear only scalar/filter state. A deadline miss never triggers
        // a memset of the audio rings on the worker.
        volatile unsigned char *bytes = (volatile unsigned char *)s;
        for (unsigned i = 0; i < sizeof(*s); ++i) bytes[i] = 0;
#if SHIMMER
        r->pitch.valid = r->pitch.write = 0;
#endif
    }
    unsigned key = 1u + p[0] + (p[2] << 8);
    if (s->controls != key) {
        configure(s, p[0], p[2]);
        s->controls = key;
    }
    const Poles hp = SPRING ? (Poles){.977814777f, -1.95514694f, .956112166f}
                            : (Poles){.990694457f, -1.98130403f, .981473792f};
    const float scale = 1.4f * 8388608.f; // CPU0 applies both output faders.
    float first = 0.f;
#if GATED
    unsigned hold_frames=(unsigned)llfx_sync_frames(p,7200u+216u*p[0]);
#endif
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        float x = (pcm[0] + pcm[1]) * (.5f / 8388608.f);
        float in = .25f * x;
#if SHIMMER
        in += s->feedback;
#endif
#if SPRING
        float a = .5f + .0025f * p[6];
        for (unsigned k = 0; k < 6; ++k) {
            float y = s->spring[k] - a * in;
            s->spring[k] = in + a * y;
            in = y;
        }
#endif
        float acc = s->held;
        if (!(i & 1))
            first = in;
        else {
            float input = .5f * (first + in);
            float y = tank_tick(r, input);
            s->cursor = (s->cursor - 1) & (CAPACITY - 1);
            if (s->age < CAPACITY) ++s->age;
            float mag = __builtin_fabsf(y) + __builtin_fabsf(input);
            s->envelope = mag > s->envelope ? mag : s->envelope * .9999f;
            s->fade = s->envelope < 5.e-4f ? s->fade * .9997f : 1.f;
            s->rq = s->fade < .03f ? 0.f : .5f;
            s->held = filter(&s->hp, hp, y * s->fade * OUTPUT, -2.f);
            acc = .5f * (acc + s->held);
        }
        acc = filter(&s->lp, s->tone, acc, 2.f);
#if SHIMMER
        if (p[6]) {
            History *sh = &r->pitch;
            sh->ring[sh->write] = acc;
            s->octave.width = 1024.f;
            s->octave.inc = -1.f / 1024.f;
            float octave = grain_output(sh, advance_heads(&s->octave, sh));
            sh->write = (sh->write + 1) & MASK;
            if (sh->valid < RING) ++sh->valid;
            s->shift_lp += .480298f * (octave - s->shift_lp);
            s->shift_hp += .038509f * (s->shift_lp - s->shift_hp);
            s->feedback = (s->shift_lp - s->shift_hp) * (.008f * p[6]);
        } else s->feedback = 0.f;
#endif
#if GATED
        float mag = __builtin_fabsf(x);
        s->gate_env = mag > s->gate_env ? mag : mag + (s->gate_env - mag) * .999f;
        if (s->gate_env > .01f) s->hold = hold_frames;
        float target = s->hold ? 1.f : 0.f;
        if (s->hold) --s->hold;
        s->gate += (target - s->gate) * (target > s->gate ? .05f : .00104112f);
        acc *= s->gate;
#endif
        // Pitschmaschine's 9.8 ms stereo side return. Dry stays on CPU0.
        unsigned w = s->side_write;
        float side = s->age >= 236 ? .6f * r->side[(w - 471) & 511] : 0.f;
        r->side[w] = acc;
        s->side_write = (w + 1) & 511;
        pcm[0] = pcm24(scale * (acc + side));
        pcm[1] = pcm24(scale * (acc - side));
    }
}
