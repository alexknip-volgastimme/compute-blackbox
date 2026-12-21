// SPDX-License-Identifier: MIT
// FRAKTUR, adapted from Airwindows Fracture2. Copyright (c) 2018 Chris Johnson.
// Upstream source and MIT notice: web/modules/pedal-effects-v1/FRAKTUR-LICENSE.txt
#include "llfx.h"

#define INLINE static inline __attribute__((always_inline))
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz only");

typedef struct {
    float drive, threshold, volume, mix;
    unsigned ready;
} Fraktur;
_Static_assert(sizeof(Fraktur) == 20, "state_bytes");

// Far into the folds, float rounding in the cascade already changes the phase.
// Keep the significand and two exponent bits instead of flattening hot peaks.
// A magnitude below 2^15 stays below 2^121 through three consecutive stages.
INLINE float bound_phase(float x)
{
    if (x < 32768.f) return x;
    union { float f; uint32_t bits; } u = {x};
    u.bits = (u.bits & 0x01ffffffu) | (136u << 23); // [512,8192)
    return u.f;
}

// Odd polynomial fitted to sin(r)/r on the central half wave.
INLINE float half_wave(float r)
{
    float z = r*r;
    return r * (1.f + z * (-.16666660f + z * (.00833309741f +
               z * (-.000198124732f + z * .00000261287109f))));
}

INLINE float shape(float x, unsigned stages, float threshold)
{
    float a = __builtin_fabsf(x);
    while (stages >= 3) {
        a += a*a;
        a += a*a;
        a += a*a;
        a = bound_phase(a);
        stages -= 3;
    }
    if (stages) a += a*a;
    if (stages == 2) a += a*a;

    float y;
    if (a <= 1.570796327f) {
        y = half_wave(a);
    } else if (threshold == 0.f) {
        y = 1.f;
    } else {
        a = bound_phase(a);
        // Nearest half wave. The high part of pi times n is exact here.
        int n = (int)(a * .31830988618f + .5f);
        float r = (a - n * 3.140625f) - n * .000967653589793f;
        float sine = half_wave(r);
        if (n & 1) sine = -sine;
        y = 1.f + threshold * (sine - 1.f);
    }
    return x < 0.f ? -y : y;
}

void llfx_process(void *memory, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Fraktur *s = memory;
    unsigned stages = p[1] > 8 ? 8 : p[1];
    float drive = p[0] * (.1f / LLFX_FS);
    float threshold = p[2] * .01f;
    float volume = p[3] * (.01f * LLFX_FS);
    float mix = p[4] * .01f;

    // As in Fracture2, interpolate the continuous controls over one block.
    // The stage count switches immediately. Start cold at the saved values.
    float dd = s->drive - drive, dt = s->threshold - threshold;
    float dv = s->volume - volume, dm = s->mix - mix;
    int ramp = s->ready && (dd || dt || dv || dm);
    s->drive = drive;
    s->threshold = threshold;
    s->volume = volume;
    s->mix = mix;
    s->ready = 1;
    if (!ramp && mix == 0.f) return;
    float step = ramp && frames ? 1.f / frames : 0.f;
    while (frames) {
        --frames;
        if (ramp) {
            float t = frames * step;
            drive = s->drive + dd*t;
            threshold = s->threshold + dt*t;
            volume = s->volume + dv*t;
            mix = s->mix + dm*t;
        }
        if (mix != 0.f) {
            float dry = 1.f - mix;
            for (unsigned channel = 0; channel < 2; ++channel) {
                float input = pcm[channel];
                float wet = shape(input * drive, stages, threshold) * volume;
                float output = mix == 1.f ? wet : input * dry + wet * mix;
                pcm[channel] = llfx_audio_sample(output);
            }
        }
        pcm += 2;
    }
}
