// SPDX-License-Identifier: GPL-3.0-only
// PV52 DISTORTION v1. Keep the four-stage drive, omit the fitted head
// voicing and AMP controls. Output circuit follows MASS DISTORTION v2.
#define PV52_DISTORTION
#include "pv52-core.h"
#include "calibration.h"
#include "input-boost.h"
#include "megadrive-cal.h"
#define REAL float
#define ZERO 0.f
#define RATE LLFX_SAMPLE_RATE
#define LIMIT(x,l,h) ((x)<(l)?(l):((x)>(h)?(h):(x)))
#include "megadrive-core.h"

typedef struct {
    Amp pre;
    Coeff md;
    Memory mem;
    EqHistory mid;
    float boost, a1, a2, mix, level;
} Pedal;
_Static_assert(sizeof(Pedal)==484,"manifest state");

// The drive already includes the three-frame ADAA/FIR alignment.
// Recompute the MD network and the 800 Hz, Q=0.7 bell at 48 kHz.
#define MID_G .05240777928f
INL void controls(Pedal *s, const uint8_t *p)
{
    Amp *a = &s->pre;
    unsigned dirty = a->ready ? 0 : (1u<<KNOBS)-1;
    for (unsigned i=0; i<KNOBS; ++i) {
        int goal = p[i]>100 ? 100 : p[i];
        int delta = goal-a->knob[i];
        if (!delta) continue;
        a->knob[i] += a->ready ? LIMIT(delta,-1,1) : delta;
        dirty |= 1u<<i;
    }
    const uint8_t *v = a->knob;
    if (dirty & (1u<<GAIN)) gain(a,v[GAIN]);
    if (dirty & (1u<<BOOST)) s->boost = input_boost(v[BOOST]);
    if (dirty & (1u<<MIDDLE)) {
        float amp = eq_exp2((v[MIDDLE]-50)*(.2f*.0830482024f));
        float k = 1.f/(.7f*amp);
        s->a1 = 1.f/(1.f+MID_G*(MID_G+k));
        s->a2 = MID_G*s->a1;
        s->mix = k*(amp*amp-1.f);
    }
    if (dirty & ((1u<<BASS)|(1u<<TREBLE))) {
        const uint8_t md[] = {0,0,v[TREBLE],v[BASS],100};
        configure(&s->md,md);
    }
    // Put the MD level taper after output coupling so VOLUME zero
    // silences stored DC as well as new input.
    if (dirty & (1u<<VOLUME))
        s->level = taper(v[VOLUME],0.f,V25,V50,V75,1.f);
    a->ready = 1;
}

INL float tick(Pedal *s, float x)
{
    // The calibrated first knee folds back at excessive drive. Model
    // finite boost headroom above converter FS, including upstream boosts.
    // Unity slope through 1 FS, asymptotic to 1.2 FS with continuous slope.
    x *= s->boost;
    float level = __builtin_fabsf(x);
    if (level>1.f) x = __builtin_copysignf(1.2f-.04f/(level-.8f),x);
    // Volts per unit of drive, matched to MASS v2 on the SDK -18 dBFS stimulus.
    float drive = 1.612f*core(&s->pre,x);
    // 65 Hz AC coupling before the loaded pedal EQ also blocks the DC offset
    // of the asymmetric final knee.
    float ac = drive-s->mem.dc;
    s->mem.dc += .008472f*ac;
    float low;
    float band = eq_integrate(&s->mid,ac,MID_G,s->a1,s->a2,&low);
    return s->level*tone_stage(&s->mem,&s->md,ac+s->mix*band);
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Pedal *s = state;
    while (frames) {
        controls(s,p);
        unsigned n = frames>8 ? 8 : frames;
        frames -= n;
        for (; n; --n, pcm+=2) {
            __asm__ volatile("" ::: "memory");
            float x = llfx_mono(pcm)*(1.f/LLFX_FS);
            pcm[0] = pcm[1] = llfx_volts_to_pcm(tick(s,x));
        }
    }
}
