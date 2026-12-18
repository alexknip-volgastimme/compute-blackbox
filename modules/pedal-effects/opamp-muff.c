// SPDX-License-Identifier: GPL-3.0-only
// Op-amp and tone transfer functions, clip curve and gain from Dave Mollen's
// dm-BigMuff v0.0.9: https://github.com/davemollen/dm-BigMuff/tree/v0.0.9/big_muff
// The 2x polyphase resampler follows COMPUTE's MUFF PRO.
#include "dsp.h"

#define BLT (1.f / (2.f * LLFX_SAMPLE_RATE))
#define BLT2 (BLT * BLT)
#define BLT3 (BLT2 * BLT)

typedef struct {
    float z[3];
} Filter3;

typedef struct {
    float sustain, tone, volume;
} Knobs;

typedef struct {
    float input_z, clip_driver_z[2];
    Filter3 sustain_filter, tone_filter;
    float up[6], down[6];
    Knobs current, target, step;
    unsigned key, remaining;
} OpAmpMuff;
_Static_assert(sizeof(OpAmpMuff) == 128, "manifest state size");

INLINE float filter3(Filter3 *s, float x, float b0, float b1, float b2, float b3,
                     float a1, float a2, float a3)
{
    float y = b0 * x + s->z[0];
    s->z[0] = b1 * x - a1 * y + s->z[1];
    s->z[1] = b2 * x - a2 * y + s->z[2];
    s->z[2] = b3 * x - a3 * y;
    return y;
}

INLINE float input_stage(float *z, float x)
{
    // The series input capacitor gives a high-pass numerator, as in the
    // upstream LTspice/SciPy model. Its Rust recurrence uses a low-pass.
    const float b = -5.8928571428571f / (1.f + 119.04761904762f * BLT);
    const float a = (-1.f + 119.04761904762f * BLT) / (1.f + 119.04761904762f * BLT);
    float y = b * x + *z;
    *z = -b * x - a * y;
    return y;
}

INLINE float sustain_stage(Filter3 *s, float x, float sustain)
{
    const float r1 = 10000.f, r2 = 47000.f, r3 = 560000.f, r4 = 62000.f;
    const float r5 = 47.f, pot = 10000.f, rp = r5 + pot;
    const float c1 = 4.7e-9f, c2 = 1e-8f, c3 = 1e-5f;
    const float rc12 = c1 * c2 * r1 * r2, load = rp + r4 + r3;
    const float feedback = c3 * r4, rc_input = c2 * (r1 + r2);
    const float a0 = rc12 * feedback * rp;
    const float a1 = BLT * (rc12 * load + feedback * rc_input * rp - c1 * r1 * c3 * r3 * rp);
    const float a2 = BLT2 * (rc_input * load + feedback * rp);
    const float a3 = BLT3 * load;
    const float norm = 1.f / (a0 + a1 + a2 + a3);
    const float b0_offset = BLT2 * c3 * (r4 + r3) * r5 * norm;
    const float b0_range = BLT2 * c3 * (r4 + r3) * pot * norm;
    const float b1 = a3 * norm;
    float b0 = b0_offset + b0_range * sustain;
    return filter3(s, x, b0 + b1, b0 + 3.f * b1, -b0 + 3.f * b1, -b0 + b1,
                   (-3.f * a0 - a1 + a2 + 3.f * a3) * norm,
                   (3.f * a0 - a1 - a2 + 3.f * a3) * norm,
                   (-a0 + a1 - a2 + a3) * norm);
}

INLINE float clip_driver(float z[2], float x)
{
    const float a1 = 14210.344231102f * BLT, a2 = 368043.51746551f * BLT2;
    const float norm = 1.f / (1.f + a1 + a2);
    const float feedback1 = (-2.f + 2.f * a2) * norm;
    const float feedback2 = (1.f - a1 + a2) * norm;
    const float b0 = -813008.1300813f * BLT * norm;
    float b = b0 * x;
    float y = b + z[0];
    z[0] = z[1] - feedback1 * y;
    z[1] = -b - feedback2 * y;
    return y;
}

INLINE float allpass(float *z, float x, float a)
{
    float y = a * x + *z;
    *z = x - a * y;
    return y;
}

INLINE float even3(float *z, float x)
{
    return allpass(z + 2, allpass(z + 1, allpass(z, x, .062889286f), .424695820f), .782113520f);
}

INLINE float odd3(float *z, float x)
{
    return allpass(z + 2, allpass(z + 1, allpass(z, x, .224015205f), .616864442f), .927573355f);
}

INLINE float refine_inv_eighth_root(float power, float guess)
{
    float square = guess * guess;
    float fourth = square * square;
    return guess * (1.125f - .125f * power * fourth * fourth);
}

INLINE float clip(float x)
{
    // x / (1 + x^6)^(1/8), with a float exponent seed and two Newton steps.
    float square = x * x;
    union { float value; uint32_t bits; } seed = {1.f + square * square * square};
    float power = seed.value;
    seed.bits = 0x47700000u - (seed.bits >> 3);
    float inverse = refine_inv_eighth_root(power, seed.value);
    return x * refine_inv_eighth_root(power, inverse);
}

INLINE float tone_stage(Filter3 *s, float x, float tone)
{
    const float r1 = 1200.f, pot = 10000.f, r4 = 5600.f;
    const float c1 = 1e-6f, c2 = 1e-7f, c3 = 1.2e-7f;
    const float a0 = c1 * c2 * c3 * r1 * r4 * pot;
    const float b1_dark = c1 * c2 * r1 * (r4 + pot);
    const float b1_range = c2 * c3 * r1 * pot;
    const float a1 = BLT * (b1_dark + b1_range + c1 * c3 * r4 * (pot + r1));
    const float a2 = BLT2 * (c1 * (r1 + r4 + pot) + c2 * r1 + c3 * (r1 + pot));
    const float norm = 1.f / (a0 + a1 + a2 + BLT3);
    float b0 = (a0 * norm) * tone;
    float b1 = (BLT * b1_dark * norm) + (BLT * b1_range * norm) * tone;
    float b2 = (BLT2 * (c1 * r1 + c2 * r1) * norm) + (BLT2 * c1 * pot * norm) * (1.f - tone);
    return filter3(s, x, b0 + b1 + b2, -3.f * b0 - b1 + b2,
                   3.f * b0 - b1 - b2, -b0 + b1 - b2,
                   (-3.f * a0 - a1 + a2 + 3.f * BLT3) * norm,
                   (3.f * a0 - a1 - a2 + 3.f * BLT3) * norm,
                   (-a0 + a1 - a2 + BLT3) * norm);
}

INLINE void settle_knobs(OpAmpMuff *s)
{
    s->current.sustain = s->target.sustain;
    s->current.tone = s->target.tone;
    s->current.volume = s->target.volume;
}

INLINE void set_knobs(OpAmpMuff *s, const uint8_t *p)
{
    unsigned sustain = control(p, 0), tone = control(p, 1), volume = control(p, 2);
    unsigned key = 1u + sustain + (tone << 8) + (volume << 16);
    if (s->key == key) return;
    float level = volume * .01f;
    s->target.sustain = sustain * .01f;
    s->target.tone = tone * .01f;
    s->target.volume = level * level * level;
    if (s->key) {
        s->remaining = 128;
        s->step.sustain = (s->target.sustain - s->current.sustain) / 128.f;
        s->step.tone = (s->target.tone - s->current.tone) / 128.f;
        s->step.volume = (s->target.volume - s->current.volume) / 128.f;
    } else {
        settle_knobs(s);
    }
    s->key = key;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    OpAmpMuff *s = state;
    set_knobs(s, p);
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        if (s->remaining) {
            s->current.sustain += s->step.sustain;
            s->current.tone += s->step.tone;
            s->current.volume += s->step.volume;
            if (!--s->remaining) settle_knobs(s);
        }
        float x = input_stage(&s->input_z, llfx_mono(pcm) * (1.f / LLFX_FS));
        x = sustain_stage(&s->sustain_filter, x, s->current.sustain);
        // Map the ideal op-amp gain to the clipper knee at instrument levels.
        x = (.875f * .025f) * clip_driver(s->clip_driver_z, x);
        float even = clip(even3(s->up, x));
        float odd = clip(odd3(s->up + 3, x));
        float wet = .5f * (even3(s->down, odd) + odd3(s->down + 3, even));
        wet = tone_stage(&s->tone_filter, wet, s->current.tone);
        pcm[0] = pcm[1] = pcm24(wet * (LLFX_FS * .926916f) * s->current.volume);
    }
}
