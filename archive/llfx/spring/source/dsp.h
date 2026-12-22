// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "llfx.h"

#define INLINE static inline __attribute__((always_inline))
_Static_assert(LLFX_SAMPLE_RATE == 48000, "coefficients assume 48 kHz");

// All processors use ABI 1.2 (little-endian u16 controls).
INLINE unsigned control(const uint8_t *p, unsigned index)
{
    return p[2 * index] | ((unsigned)p[2 * index + 1] << 8);
}

INLINE int32_t pcm24(float x)
{
    return llfx_audio_sample(x);
}

INLINE float wrap1(float phase) { return phase < 0 ? phase + 1.f : phase >= 1.f ? phase - 1.f : phase; }

INLINE float lfo_sin(float phase)
{
    if (phase < .5f) return 16.f * phase * (.5f - phase);
    phase -= .5f;
    return -16.f * phase * (.5f - phase);
}

// Control-rate 2^x, |x| < 32. Split into integer exponent and a small
// Taylor remainder to avoid libm calls and separate lookup sections.
INLINE float exp2_control(float x)
{
    int n = (int)(x + (x < 0 ? -.5f : .5f));
    union {
        unsigned bits;
        float value;
    } scale = {(unsigned)(n + 127) << 23};
    float z = (x - n) * .69314718f;
    return scale.value * (1.f + z * (1.f + z * (.5f + z * (1.f / 6 + z * (1.f / 24 + z / 120)))));
}

typedef struct {
    float z1, z2;
} Filter;
typedef struct {
    float b0, a1, a2;
} Poles;

// RBJ low/high-pass with b2=b0 and b1=+/-2*b0.
INLINE float filter(Filter *s, Poles p, float x, float sign)
{
    float b = p.b0 * x;
    float y = b + s->z1;
    s->z1 = sign * b - p.a1 * y + s->z2;
    s->z2 = b - p.a2 * y;
    return y;
}
