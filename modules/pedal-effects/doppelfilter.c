// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

// DOPPELFILTER: reduced circuit model of EC-4250 Rev 2 (2002).
// The inverting op-amp networks have R_in=R_f=470k, equal capacitors
// per branch (22n/4.7n) and a variable shunt conductance G:
// H(s)=-(G+2Cs)/(G+2Cs+R_f*C*C*s*s).
// Q=sqrt(R_f*G)/2. The numerator is LP + damping*BP, not a pure BP.
// BJT/control-voltage mapping and converter volts are estimates; the
// 200/800 Hz trim targets anchor the model at the reference envelope.
typedef struct { float i1,i2,g,a,k; } DoppelFilter;
typedef struct {
    DoppelFilter lo,hi;
    float input_lp,det_lp,env,fuzz_lp,out_lp,blend,gain,gain_target,sens,res;
    unsigned key,tick,ready;
} Doppel;
_Static_assert(sizeof(Doppel)==92,"DOPPELFILTER state");

INLINE float bound(float x,float lo,float hi)
{ return x<lo?lo:x>hi?hi:x; }
INLINE unsigned cap(unsigned x,unsigned hi) { return x>hi?hi:x; }
INLINE float root(float x)
{
    union { float f; unsigned u; } seed={x};
    seed.u=(seed.u>>1)+0x1fc00000u;
    float r=seed.f;
    r=.5f*(r+x/r);
    return .5f*(r+x/r);
}
INLINE void tune(DoppelFilter *f,float rest,float mult,float damping)
{
    float r=root(mult);
    float x=rest*r*(3.14159265358979f/48000.f);
    f->g=x*(1.f+x*x*(.33333333f+.13333333f*x*x));
    f->k=.632455532f*damping/r;
    f->a=1.f/(1.f+f->g*(f->g+f->k));
}
INLINE float run_filter(DoppelFilter *f,float x)
{
    float v1=(f->i1+f->g*(x-f->i2))*f->a;
    float v2=f->i2+f->g*v1;
    f->i1=2.f*v1-f->i1;
    f->i2=2.f*v2-f->i2;
    return bound(-(v2+f->k*v1),-3.2f,3.2f);
}
INLINE void reset(Doppel *s)
{
    s->lo.i1=s->lo.i2=s->hi.i1=s->hi.i2=0.f;
    s->input_lp=s->det_lp=s->env=s->fuzz_lp=s->out_lp=0.f;
    s->key=s->tick=s->ready=0;
}
INLINE void controls(Doppel *s,const uint8_t *p)
{
    unsigned key=(unsigned)p[0]|((unsigned)p[1]<<8)|((unsigned)p[2]<<16)|((unsigned)p[3]<<24);
    if(s->ready && key==s->key) return;
    s->key=key;
    s->sens=.01f*cap(p[0],100);
    // 50 is the original damping, not a normalized bandpass gain.
    s->res=exp2_control((50.f-cap(p[2],100))*.02f);
    s->gain_target=exp2_control(((int)cap(p[3],24)-12)*.166096405f);
    if(!s->ready) {
        s->gain=s->gain_target;
        s->blend=p[1]?1.f:0.f;
        s->ready=1;
    }
}
void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Doppel *s=state;
    if(p[LLFX_RESET]) reset(s);
    controls(s,p);
    float mode=p[1]?1.f:0.f;
    for(unsigned n=0;n<frames;++n,pcm+=2) {
        // Input buffer/coupling: about 15 Hz. The separate detector
        // coupling is C6=0.47u, R15=4.7k, about 72 Hz.
        float x=llfx_mono(pcm)*(1.f/LLFX_FS);
        s->input_lp+=.00201f*(x-s->input_lp);
        x-=s->input_lp;
        s->det_lp+=.00939f*(x-s->det_lp);
        // U1's ground-referenced inverting amplifier and positive rail
        // produce half-wave clipping; the switch selects this same
        // waveform through R19/R6 and AC coupling for the audio path.
        float rect=bound(-46.80851f*s->sens*(x-s->det_lp),0.f,7.5f);
        float charge=bound(rect-.62f,0.f,6.88f);
        // 100 ohm * 4.7uF attack. Effective release includes transistor
        // loading; unloaded 330k * 4.7uF is 1.55 s.
        if(charge>s->env) s->env+=.04335f*(charge-s->env);
        else s->env-=.000028f*s->env;
        float fuzz=.319728f*rect;
        s->fuzz_lp+=.00166f*(fuzz-s->fuzz_lp);
        fuzz-=s->fuzz_lp;
        s->blend+=.015625f*(mode-s->blend);
        s->gain+=.015625f*(s->gain_target-s->gain);
        // Fixed audio-frame cadence, independent of host DMA block size.
        // 47k is the off-state shunt. Independent trim slopes are
        // calibrated to peak at 200/800 Hz at env=3 V, RESONANCE=50.
        if(!s->tick) {
            float e=s->env*(1.f/3.f);
            tune(&s->lo,48.674286f,1.f+16.078883f*e,s->res);
            tune(&s->hi,227.837085f,1.f+11.522949f*e,s->res);
            s->tick=8;
        }
        --s->tick;
        float input=x+s->blend*(fuzz-x);
        float y=.5f*(run_filter(&s->lo,input)+run_filter(&s->hi,input));
        // R13/R14 passive summing and C15 output coupling.
        s->out_lp+=.00043f*(y-s->out_lp);
        pcm[0]=pcm[1]=llfx_audio_sample((y-s->out_lp)*s->gain*LLFX_FS);
    }
}
