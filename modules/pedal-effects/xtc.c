// SPDX-License-Identifier: GPL-3.0-only
// XTC AMP. Blue, normal mode. Empirical converter-FS model.
// Offline references and calibration procedure in XTC.md.
#include "amp-volume.h"
#include "xtc-core.h"
#define OUTPUT_LEVEL 1.55955250f
_Static_assert(sizeof(Amp) == 216, "XTC state");

#include "amp-relative.h"

INL float output(Amp *s, float x)
{
    x = relative_tone(s,x);
    x = drive_bell(s->fixed+1,x,4.687222519e-03f,9.933380726e-01f,4.655996582e-03f,8.736361814e+00f);
    x = drive_bell(s->fixed+2,x,5.979128622e-01f,2.775360820e-01f,1.659423931e-01f,1.186470596e+01f);
    x = low(x,s->z+12,5.485334212e-01f);
    x = feedback_tone(s,x);
    return (-2.500197139e-02f)*x;
}

INL void controls(Amp *s, const uint8_t *p)
{
    unsigned cold = !s->volume.phase;
    uint8_t *v = s->knob;
    if (!cold && unchanged(s->knob,p,KNOBS)) return;

    unsigned dirty = cold ? 255 : 0;
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
    for (unsigned i=0; i<KNOBS; ++i) {
        int target = i==BOOST ? !!p[i] : (p[i]>100 ? 100 : p[i]);
        int d = target-v[i];
        if (!d) continue;
        if (!cold && i!=VOLUME) d = d>1 ? 1 : (d< -1 ? -1 : d);
        v[i] += d;
        dirty |= 1u<<i;
    }
    if (dirty & (1u<<VOLUME)) amp_volume_set(&s->volume,v[VOLUME],OUTPUT_LEVEL);
    if (dirty & (1u<<GAIN)) {
        xtc_gain(s,v[GAIN]);
    }
    if (dirty & (1u<<BOOST)) {
        if (cold) s->boost = v[BOOST];
        else {
            s->boost_step = (v[BOOST]-s->boost)*(1.f/256.f);
            s->ramp = 256;
        }
    }
    if (dirty & 124u) relative_setup(s,v,70);
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Amp *s = state;
    while (frames) {
        controls(s,p);
        unsigned n = frames>8 ? 8 : frames;
        frames -= n;
        for (; n; --n, pcm+=2) {
            __asm__ volatile("" ::: "memory");
            float x = llfx_mono(pcm)*(1.f/LLFX_FS);
            if (s->ramp)
                s->boost = --s->ramp ? s->boost+s->boost_step : s->knob[BOOST];
            float y = output(s,blue(s,x,s->boost));
            pcm[0] = pcm[1] = llfx_audio_sample(y*llfx_volume_tick(&s->volume)*LLFX_FS);
        }
    }
}
