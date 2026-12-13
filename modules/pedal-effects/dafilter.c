// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

// DAFILTER. Original inspiration: Niko Conte's Yah Filter (JSFX).
// Two independently moving vocal resonances, mono left excitation, stereo dry.
enum { TICK=16 };
typedef struct {
    float band, low, g, delta, a;
} Formant;
typedef struct {
    Formant first, second;
    float peak, fast, background, env, opening, position, low;
    float articulation, knee, knee_target;
    float base, depth, sensitivity, attack, release, smooth;
    float spacing, spacing_target, damping, damping_target;
    float gain, mix, gain_target, mix_target;
    unsigned key[4], tick, lockout, initialized;
} Dafilter;
_Static_assert(sizeof(Dafilter)==164,"DAFILTER state");

INLINE unsigned limit(unsigned x,unsigned hi) { return x>hi?hi:x; }
INLINE unsigned u16(const uint8_t *p) { return p[0]|((unsigned)p[1]<<8); }
INLINE float clampf(float x,float lo,float hi) { return x<lo?lo:x>hi?hi:x; }
INLINE float pole(unsigned ms)
{
    return 1.f-exp2_control(-.480898347f/(float)(ms?ms:1));
}
INLINE float slew(float x,float target,float rate)
{
    float d=target-x;
    float next=x+rate*d;
    // A stalled float ramp must reach exact endpoints, especially MIX=100.
    return next==x || __builtin_fabsf(d)<.000001f?target:next;
}
INLINE void configure(Dafilter *s,const uint8_t *p)
{
    unsigned k0=llfx_clock_word(p,0),k1=llfx_clock_word(p,4);
    unsigned k2=llfx_clock_word(p,8),k3=llfx_clock_word(p,12);
    if(s->initialized && s->key[0]==k0 && s->key[1]==k1 &&
       s->key[2]==k2 && s->key[3]==k3) return;
    s->key[0]=k0;s->key[1]=k1;s->key[2]=k2;s->key[3]=k3;
    s->spacing_target=limit(p[0],150)*(1.f/150.f);
    s->damping_target=.095f+.00031f*limit(u16(p+1),1200);
    s->base=limit(p[3],150)*(1.f/150.f);
    s->smooth=pole(limit(u16(p+4),500));
    s->depth=limit(p[6],150)*(p[7]&1u?-1.f:1.f)/100.f;
    s->sensitivity=exp2_control(.055f*limit(p[8],100));
    s->attack=1.f/(3.f*clampf(p[9],1.f,100.f));
    s->release=pole(limit(u16(p+10),1000));
    s->gain_target=exp2_control(((int)limit(p[12],48)-24)*.166096405f);
    s->mix_target=.01f*limit(p[13],100);
    if(!s->initialized) {
        s->gain=s->gain_target;s->mix=s->mix_target;
        s->damping=s->damping_target;s->spacing=s->spacing_target;
        s->position=s->base;
    }
}

// TPT state variable bandpass. Ramp the tuning, cache the implicit
// integrator correction at the midpoint of each 16-frame ramp.
INLINE void tune(Formant *f,float hz,float damping,unsigned first)
{
    float x=hz*(3.14159265f/48000.f);
    float g=x*(1.f+x*x*(.33333333f+.13333333f*x*x));
    if(first) f->g=g;
    f->delta=(g-f->g)*(1.f/TICK);
    float mid=.5f*(g+f->g);
    f->a=1.f/(1.f+mid*(mid+damping));
}
INLINE float resonate(Formant *f,float in,float damping)
{
    f->g+=f->delta;
    float band=(f->band+f->g*(in-f->low))*f->a;
    f->low+=2.f*f->g*band;
    f->band=2.f*band-f->band;
    return damping*band;
}
INLINE void control_tick(Dafilter *s)
{
    // Compare against the previous note body, so a pick can articulate
    // again while the previous release is still high.
    float x=s->peak;
    s->peak=0.f;
    s->fast*=.976f;
    if(x>s->fast) s->fast=x;
    if(s->lockout) --s->lockout;
    if(!s->lockout && s->fast>1.85f*s->background+.025f/s->sensitivity) {
        s->opening=0.f;
        s->articulation=1.f;
        s->env=0.f;
        s->lockout=255;
    }
    s->background+=.014f*(s->fast-s->background);
    // Keep the exciter's knees proportional to note level on quiet notes.
    // Round the drive off for hot inputs before they excite the resonances.
    s->knee_target=(s->fast+.006f)/(1.f+.82f*s->fast*s->fast);
    float drive=s->fast*s->sensitivity;
    float target=drive/(.55f+drive);
    s->env+= (target-s->env)*(target>s->env?.14f:s->release);
    s->opening=clampf(s->opening+s->attack,0.f,1.f);
    if(s->opening>=1.f) s->articulation+=s->release*(.28f-s->articulation);
    float gesture=s->articulation*s->opening*s->opening*(3.f-2.f*s->opening);
    float pos=clampf(s->base+s->depth*gesture*s->env,0.f,1.f);
    s->position=slew(s->position,pos,s->smooth);
    s->spacing=slew(s->spacing,s->spacing_target,.05f);
    s->damping=slew(s->damping,s->damping_target,.05f);

    // /i/ -> /a/: F1 rises as F2 falls. Keep the two centres separated
    // even at minimum spacing and full excursion.
    float t=s->position;
    float f1=265.f+675.f*t;
    float f2=2030.f+1050.f*s->spacing-910.f*t;
    tune(&s->first,f1,s->damping,!s->initialized);
    tune(&s->second,f2,s->damping,!s->initialized);
    s->initialized=1;
    s->tick=TICK;
}
void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Dafilter *s=state;
    if(!s->initialized || p[LLFX_RESET]) {
        s->first.band=s->first.low=s->second.band=s->second.low=0.f;
        s->knee=0.f;
        s->low=s->peak=s->fast=s->background=s->env=s->opening=0.f;
        s->articulation=1.f;
        s->initialized=s->lockout=s->tick=0;
    }
    configure(s,p);
    unsigned smoothing=s->gain!=s->gain_target || s->mix!=s->mix_target;
    for(unsigned n=0;n<frames;++n,pcm+=2) {
        float left=pcm[0],right=pcm[1];
        float x=left*(1.f/LLFX_FS);
        float pk=__builtin_fabsf(x);
        if(pk>s->peak) s->peak=pk;
        if(!s->tick) control_tick(s);
        --s->tick;
        if(smoothing) {
            s->mix=slew(s->mix,s->mix_target,.015625f);
            s->gain=slew(s->gain,s->gain_target,.015625f);
        }
        // Generate partials on round, clean notes before vocal filtering.
        // The unequal knees also excite even harmonics. Remove low-end
        // dominance before the two parallel, same-polarity bandpasses.
        s->knee+=.015625f*(s->knee_target-s->knee);
        float scale=s->knee;
        float v=x*scale/(.085f*scale+(x>0.f?x:-1.45f*x));
        s->low+=.115f*(v-s->low);
        float src=v-.7f*s->low;
        float a=resonate(&s->first,src,s->damping);
        float b=resonate(&s->second,src,s->damping);
        float wet=(a+1.3f*b)*(1.12f*LLFX_FS)*s->gain;
        if(s->mix>=1.f) pcm[0]=pcm[1]=pcm24(wet);
        else if(s->mix>0.f) {
            pcm[0]=pcm24(left+s->mix*(wet-left));
            pcm[1]=pcm24(right+s->mix*(wet-right));
        }
    }
}
