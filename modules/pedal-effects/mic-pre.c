// SPDX-License-Identifier: GPL-3.0-or-later
// MIC PRE: linear gain, close-vocal EQ, stereo-linked peak compression.
#include "dsp.h"

typedef struct { float b0, b1, b2, a1, a2; } Biquad;
typedef struct {
    Biquad shape[3];
    Filter z[2][4];
    float gain, threshold, slope, makeup, envelope;
    uint8_t gain_key, eq, squash;
} MicPre;
_Static_assert(sizeof(MicPre) == 148, "manifest state size");

// Bilinear transform of (h*s^2 + b*s + l)/(s^2 + k*s + 1).
// g = tan(pi*fc/48000) with the RBJ shelf frequency correction.
INLINE void section(Biquad *c, float g, float k, float h, float b, float l)
{
    float gg = g*g, norm = 1.f/(1.f + k*g + gg);
    c->b0 = (h + b*g + l*gg)*norm;
    c->b1 = 2.f*(l*gg - h)*norm;
    c->b2 = (h - b*g + l*gg)*norm;
    c->a1 = 2.f*(gg - 1.f)*norm;
    c->a2 = (1.f - k*g + gg)*norm;
}

INLINE void vocal_eq(Biquad *c, float amount)
{
    const float k = 1.41421356f;
    float root = exp2_control(-9.f*.0415241012f*amount);
    float a = root*root;
    section(c, .0360129725f/root, k, 1.f, k*a, a*a);        // 550 Hz
    a = exp2_control(-4.5f*.0830482024f*amount);
    section(c+1, .2539676465f, 1.f/(1.05f*a), 1.f, a/1.05f, 1.f); // 3800 Hz
    root = exp2_control(5.f*.0415241012f*amount);
    a = root*root;
    section(c+2, 1.067689134f*root, k, a*a, k*a, 1.f);    // 12500 Hz
}

INLINE float tick(Filter *z, const Biquad *c, float x)
{
    float y = c->b0*x + z->z1;
    z->z1 = c->b1*x - c->a1*y + z->z2;
    z->z2 = c->b2*x - c->a2*y;
    return y;
}

INLINE float equalize(Filter *z, const Biquad *c, float x, unsigned eq)
{
    // 70 Hz, two-pole Butterworth high pass.
    x = filter(z, (Poles){.9935417403f, -1.987041771f, .9871251901f}, x, -2.f);
    if (eq == 1) return x;
    return tick(z+3, c+2, tick(z+2, c+1, tick(z+1, c, x)));
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    MicPre *s = state;
    unsigned gain = p[0], eq = p[1], squash = p[2];
    if (eq != s->eq) {
        if (eq > 1) vocal_eq(s->shape, (eq-1)*(1.f/99.f));
        else {
            // Clear only stages being bypassed, once, to avoid stale tails on re-entry.
            for (unsigned j = eq; j < 4; ++j) {
                s->z[0][j].z1 = s->z[0][j].z2 = 0.f;
                s->z[1][j].z1 = s->z[1][j].z2 = 0.f;
            }
        }
        s->eq = eq;
    }
    if (squash != s->squash) {
        if (squash) {
            float x = squash*.01f;
            s->threshold = LLFX_FS*exp2_control(-30.f*.166096405f*x);
            s->slope = x;
            s->makeup = exp2_control(20.f*.166096405f*x*x);
        } else s->envelope = 0.f;
        s->squash = squash;
    }
    if (gain+1 != s->gain_key) {
        s->gain = exp2_control(gain*.166096405f);
        s->gain_key = gain+1;
    }
    if (!eq && !squash && !gain) return;
    float env = s->envelope;
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        float l = pcm[0]*s->gain, r = pcm[1]*s->gain;
        if (eq) {
            l = equalize(s->z[0], s->shape, l, eq);
            r = equalize(s->z[1], s->shape, r, eq);
        }
        if (squash) {
            float left = __builtin_fabsf(l), right = __builtin_fabsf(r);
            float peak = left > right ? left : right;
            // 1-exp(-1/(48000*tau)), attack 0.5 ms, release 90 ms.
            env += (peak-env)*(peak > env ? .0408105429f : .00023145469f);
            float level = s->makeup;
            // Hard knee, progressive ratio. At 100% the gain is makeup*T/env.
            if (env > s->threshold)
                level *= s->threshold/(s->threshold + s->slope*(env-s->threshold));
            l *= level;
            r *= level;
        }
        pcm[0] = pcm24(l);
        pcm[1] = pcm24(r);
    }
    if (squash) s->envelope = env;
}
