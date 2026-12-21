// SPDX-License-Identifier: GPL-3.0-only
// Pitschmaschine's Green Russian Muff with RAT output filter (54.3).
// ADAA diode primitive adapted there from Pocket-Onyx fx_drive.c by 28spawn.
#include "dsp.h"

typedef struct {
    float last, primitive;
} Diode;
typedef struct {
    float input_lp, mid, tone;
    float up[6], down[6];
    Diode diode[2];
} Channel;
typedef struct {
    Channel channel;
    unsigned controls;
    float gain, level, dry_level, mid_k, tone_k, blend;
} Muff;
_Static_assert(sizeof(Muff) == 104, "manifest state size");

// First-order ADAA: integral of the rational tanh, linear past saturation.
INLINE float primitive(float x)
{
    float a = __builtin_fabsf(x);
    if (a > 3.f) return a - .65163f;
    float v = x * x, arg = 1.f + v / 3.f, bias = 0.f;
    if (arg >= 2.f) {
        arg *= .5f;
        bias = .69314718f;
    }
    if (arg >= 2.f) {
        arg *= .5f;
        bias += .69314718f;
    }
    float z = (arg - 1.f) / (arg + 1.f), z2 = z * z;
    float ln = bias + 2.f * z * (1.f + z2 * (1.f / 3 + z2 * (.2f + z2 * (1.f / 7 + z2 / 9))));
    return v / 18.f + (4.f / 3) * ln;
}

INLINE float diode(Diode *s, float x)
{
    float f = primitive(x), delta = x - s->last;
    float y;
    if (__builtin_fabsf(delta) > .001f)
        y = (f - s->primitive) / delta;
    else {
        float mid = .5f * (x + s->last), sq = mid * mid;
        y = mid >= 3.f ? 1.f : mid <= -3.f ? -1.f : mid * (27.f + sq) / (27.f + 9.f * sq);
    }
    s->last = x;
    s->primitive = f;
    return y;
}

// Transposed allpass uses one state word per section of the donor's
// 2x polyphase oversampler. No interleaved scratch or per-block copies.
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
INLINE float clip2(Channel *c, const Muff *s, float x)
{
    float a = .65f * diode(c->diode, x * (1.f / .65f));
    c->mid += s->mid_k * (a - c->mid);
    float b = .65f * diode(c->diode + 1, c->mid * (3.3f / .65f));
    c->tone += s->tone_k * (b - c->tone);
    return c->tone;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Muff *s = state;
    unsigned key = 1u + p[0] + (p[2] << 8) + (p[4] << 16);
    if (s->controls != key) {
        s->controls = key;
        float dr = p[0] * .01f, level = p[4] * .01f;
        float trim = dr < .25f ? -28.f - 12.f * dr : dr < .75f ? -33.f + 8.f * dr : -36.f + 12.f * dr;
        float boost = level > .5f ? 16.f * (level - .5f) : 0.f;
        s->gain = exp2_control((9.f + 54.f * dr) * .1660964f);
        s->dry_level = 2.f * level * exp2_control(boost * .1660964f);
        s->level = 2.f * level * exp2_control((trim + 14.f + boost) * .1660964f);
        float pot = 1.f - p[2] * .01f;
        float resistance = 1500.f + 1250.f * (exp2_control(6.33985f * pot) - 1.f);
        s->tone_k = 1.f - exp2_control(-1.442695f / (2.f * LLFX_SAMPLE_RATE * resistance * 3.3e-9f));
        float bright = pot < .4f ? (.4f - pot) * 2.5f : 0.f;
        s->mid_k = 1.f - exp2_control(-(1.f + 4.f * bright * bright) * (1.442695f / 22.56f));
    }
    float blend = p[6] * .01f;
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        s->blend += .009f * (blend - s->blend);
        if (__builtin_fabsf(blend - s->blend) < .00001f) s->blend = blend;
        Channel *c = &s->channel;
        float input = llfx_mono(pcm) * (1.f / 8388608.f);
        c->input_lp += .00261457f * (input - c->input_lp);
        float x = (input - c->input_lp) * s->gain;
        float even = clip2(c, s, even3(c->up, x));
        float odd = clip2(c, s, odd3(c->up + 3, x));
        float wet = .5f * (even3(c->down, odd) + odd3(c->down + 3, even)) * s->level;
        for (unsigned ch = 0; ch < 2; ++ch) {
            float dry = pcm[ch] * (s->dry_level / 8388608.f);
            pcm[ch] = pcm24((dry + s->blend * (wet - dry)) * 8388608.f);
        }
    }
}
