// SPDX-License-Identifier: GPL-3.0-only
// RED LLAMA experimental, 48 kHz. Excursions in volts from the DC solution.
#include "volume.h"
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz only");

typedef struct {
    LlfxVolume level;
    float drive, target;
    unsigned config;
    float input, feedback, coupling, output, previous, charge, sag;
} Llama;
_Static_assert(sizeof(Llama)==56, "state_bytes");

#ifdef LLAMA_FIT
float fit[12];
#define K(index, value) fit[index]
#else
#define K(index, value) value
#endif

#define INLINE static inline __attribute__((always_inline))
INLINE float inverter(float u)
{
    const float kneeP = K(2, 1.249999550e+00f);
    const float kneeN = K(3, 1.807501506e+00f);
    const float high = K(4, 3.001611832e+00f);
    const float low = K(5, 2.254897214e+00f);
    float y = u;
    if (u>kneeP) {
        float excess=u-kneeP;
        float room=high-kneeP;
        y=kneeP+room*excess/(2.4f*room+excess);
    } else if (u< -kneeN) {
        float excess=-u-kneeN;
        float room=low-kneeN;
        y=-kneeN-room*excess/(5.f*room+excess);
    }
    return y;
}

INLINE float tick(Llama *s, float x, float loop, float bw)
{
    const float slope = K(1, 2.600000006e+01f);
    const float link = K(6, 5.372999734e-04f);
    const float scale = K(8, 1.581820403e-01f);
    const float dc = K(9, 9.000000000e-03f);
    const float hp = K(10, 2.700000000e-03f);
    const float sag = K(11, 1.378988758e-01f);

    // Stage 1. Finite open-loop gain shunts the feedback impedance.
    s->drive += .025f*(s->target-s->drive);
    float base = x-s->input;
    s->input += hp*(base+loop*s->feedback);
    float a = s->drive*(bw*s->feedback-base);
    s->feedback = 2.f*a-s->feedback;
    // Distinct limits near the positive and negative rails.
    if (a>1.3f) a=2.8f-2.25f/(a+.2f);
    if (a< -1.9f) a=-2.46f+.3136f/(-a-1.34f);

    // Stage 2. Integrate the charge shared by C3/C4 using the actual
    // clipped drain swing. C5 load shifts the switching threshold.
    float e = a-s->coupling;
    float u = slope*(dc*s->output-e);
    // Two-point Gauss-Legendre quadrature of the nonlinear curve on
    // a line segment. No quotient near identical input samples.
    float du = .2113248654f*(u-s->previous);
    float y = .5f*(inverter(u-du)+inverter(s->previous+du));
    s->previous = u;
    s->coupling += link*(.5f*(e+s->charge)-y);
    s->charge = e;
    // Reduced rail rise as average inverter current falls (R5/C6).
    float power=a*a;
    s->sag += .0000661f*((power>1.f ? 1.f : power)-s->sag);
    float wet = y*(1.f+sag*s->sag)-s->output;
    s->output += .0002423f*wet;
    float v = llfx_volume_tick(&s->level);
    return wet*scale*v*v;
}

void llfx_process(void *memory,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Llama *s=memory;
    const float loop = K(0, 2.233573484e-02f);
    const float bw = K(7, 3.700000002e-01f);
    if (s->config!=1u+p[0]) {
        float ratio=1.0006f+.100457f*p[0];
        s->target=ratio/(1.f+loop+(loop+bw)*ratio);
        if (!s->config) s->drive=s->target;
        s->config=1u+p[0];
    }
    llfx_volume_set(&s->level,p[1]);
    for (;frames; --frames,pcm+=2) {
        float y=tick(s,llfx_mono(pcm)*(1.f/8388608.f),loop,bw);
        pcm[0]=pcm[1]=llfx_audio_sample(y*8388608.f);
    }
}
