// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"
#define YIN_CLASSIC_RANGE
#include "polyharm/yin.h"
#undef YIN_CLASSIC_RANGE

enum { RATIO, FM_RATIO, FM_INDEX, DYNAMICS, MIX, VOLUME, DETUNE };
enum { QUIET_FRAMES=96, WET_FADE=240 };

typedef struct {
    Yin yin;
    float period, pending, rate, phase1, phase2, wet, env, index;
    float ratio1, ratio2, gain, mix, wanted_rate;
    float dc_x[2], dc_y[2];
    unsigned voiced, missed, quiet, running, initialized;
} BassOperator;
_Static_assert(sizeof(BassOperator)==1772, "manifest state size");

INLINE float bound(float x,float lo,float hi)
{
    return x<lo ? lo : x>hi ? hi : x;
}
INLINE float sine(float phase)
{
    float y=lfo_sin(wrap1(phase));
    return y+.225f*(y*__builtin_fabsf(y)-y);
}
INLINE void capture_reset(BassOperator *s)
{
    yin_reset(&s->yin);
    s->voiced=s->missed=0;
    s->pending=0.f;
}
INLINE void miss(BassOperator *s)
{
    if(s->missed<2) ++s->missed;
    if(s->missed>=2) s->voiced=0;
}
INLINE void observe(BassOperator *s,float period)
{
    if(period<34.f || period>1720.f || s->yin.error>.27f*s->yin.energy) {
        s->pending=0.f;
        miss(s);
        return;
    }
    // Require two agreeing observations when acquiring a note or making a
    // large jump. Reject isolated octave errors without resetting phase.
    if(!s->voiced || __builtin_fabsf(period-s->period)>.14f*s->period) {
        if(__builtin_fabsf(period-s->pending)>.09f*period) {
            s->pending=period;
            miss(s);
            return;
        }
    }
    s->period=period;
    s->wanted_rate=1.f/period;
    s->pending=0.f;
    s->missed=0;
    s->voiced=1;
}
void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    BassOperator *s=state;
    float ratio1=bound(p[RATIO],1.f,64.f)*.125f*
        exp2_control((bound(p[DETUNE],0.f,100.f)-50.f)*(1.f/1200.f));
    float ratio2=bound(p[FM_RATIO],1.f,64.f)*.125f;
    float index=bound(p[FM_INDEX],0.f,50.f)*.1f;
    float dynamics=(bound(p[DYNAMICS],0.f,200.f)-100.f)*.01f;
    float mix=bound(p[MIX],0.f,100.f)*.01f;
    float gain=exp2_control((bound(p[VOLUME],0.f,24.f)-12.f)*.166096405f);
    if(!s->initialized) {
        s->ratio1=ratio1; s->ratio2=ratio2; s->gain=gain; s->mix=mix;
        s->initialized=1;
    }
    // Frequency is measured on local, unmodified module input; no audio delay
    // or pitch-shift buffer. Both audio channels share one modulator.
    for(unsigned i=0;i<frames;++i,pcm+=2) {
        float x=(float)llfx_mono(pcm)*(1.f/LLFX_FS);
        float a=__builtin_fabsf(x);
        s->env+=(a-s->env)*(a>s->env ? .008f : .0005f);
        if(mix>0.f && s->env>=.0008f) {
            s->quiet=0;
            if(!s->running) {
                capture_reset(s);
                s->running=1;
            }
            float measured=yin_feed(&s->yin,x,0);
            if(measured>=0.f) observe(s,measured);
        } else if(s->quiet<QUIET_FRAMES) {
            if(++s->quiet==QUIET_FRAMES) {
                s->running=s->voiced=0;
            }
        }
        if(s->voiced && s->period>0.f) {
            // Period smoothing follows bends rather than quantizing notes.
            // The target is updated only on valid observations; phase never resets.
            float wanted=s->wanted_rate;
            if(!s->rate) s->rate=wanted;
            s->rate+=(wanted-s->rate)*.004f;
        }
        s->ratio1+=(ratio1-s->ratio1)*.004f;
        s->ratio2+=(ratio2-s->ratio2)*.004f;
        s->gain+=(gain-s->gain)*.004f;
        s->mix+=(mix-s->mix)*.004f;
        float wanted_index=bound(index*(1.f+dynamics*bound(s->env*8.f,0.f,1.f)),0.f,5.f);
        s->index+=(wanted_index-s->index)*.004f;
        float target=s->voiced && mix>0.f ? 1.f : 0.f;
        s->wet+=bound(target-s->wet,-1.f/WET_FADE,1.f/WET_FADE);
        // Keep both phases continuous across note changes and dropout.
        s->phase1=wrap1(s->phase1+s->rate*s->ratio1);
        s->phase2=wrap1(s->phase2+s->rate*s->ratio2);
        // Softly restrict oscillator PM bandwidth on high notes. This is
        // a guard, not an oversampled anti-aliasing filter for the input.
        float safe_index=s->index;
        float inc2=s->rate*s->ratio2;
        if(safe_index>0.f && inc2>0.f &&
           s->rate*s->ratio1+(safe_index+2.f)*inc2>.42f)
            safe_index=bound((.42f-s->rate*s->ratio1)/inc2-2.f,0.f,safe_index);
        float mod=sine(s->phase1+safe_index*.159154943f*sine(s->phase2));
        float w=s->wet*s->mix;
        for(unsigned ch=0;ch<2;++ch) {
            float in=(float)pcm[ch], y=in*mod;
            // Ring at integer ratios can produce DC; remove it from wet only.
            float ac=y-s->dc_x[ch]+.99935f*s->dc_y[ch];
            s->dc_x[ch]=y; s->dc_y[ch]=ac;
            if(w>0.f || s->gain!=1.f)
                pcm[ch]=pcm24(s->gain*(in+w*(ac-in)));
        }
    }
}
