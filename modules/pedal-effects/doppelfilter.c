// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

// DOPPELFILTER: reduced circuit model of EC-4250 Rev 2 (2002).
// The inverting op-amp networks have R_in=R_f=470k, equal capacitors
// per branch (22n/4.7n) and a variable shunt conductance G:
// H(s)=-(G+2Cs)/(G+2Cs+R_f*C*C*s*s).
// Q=sqrt(R_f*G)/2. The numerator is LP + damping*BP, not a pure BP.
// The DC control network includes the Q1 emitter follower, R27 and both
// loaded trim dividers. Conductance is a piecewise fit to a reduced
// Ebers-Moll 2N5088 model, not measured large-signal hardware behavior.
typedef struct { float i1,i2,g,a,k; } DoppelFilter;
typedef struct {
    DoppelFilter lo,hi;
    float input_lp,det_lp,env,fuzz_lp,out_lp,blend,gain,gain_target,sens,res;
    unsigned key,tick,ready;
    float raw_input_lp,raw_det_lp;
} Doppel;
_Static_assert(sizeof(Doppel)==100,"DOPPELFILTER state");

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
// G/(1/47k), with trim positions 0.589/0.506 and 2 V as a common
// calibration reference. Piecewise interpolation avoids rodata and
// relocations in a synchronous LLFX. Valid for 0..6.88 V.
INLINE void conductance(float e,float *lo,float *hi)
{
    if(e<1.25f) { *lo=1.f; *hi=1.f; return; }
    else if(e<1.5000000f) { float d=e-1.2500000f; *lo=1.0024100f+d*0.6853600f; *hi=1.0012800f+d*0.3025200f; }
    else if(e<1.6250000f) { float d=e-1.5000000f; *lo=1.1737500f+d*6.9587200f; *hi=1.0769100f+d*3.2892800f; }
    else if(e<1.7500000f) { float d=e-1.6250000f; *lo=2.0435900f+d*23.2371200f; *hi=1.4880700f+d*12.9676000f; }
    else if(e<1.8750000f) { float d=e-1.7500000f; *lo=4.9482300f+d*42.7864800f; *hi=3.1090200f+d*30.4256800f; }
    else if(e<2.0000000f) { float d=e-1.8750000f; *lo=10.2965400f+d*54.2595200f; *hi=6.9122300f+d*44.8854400f; }
    else if(e<2.1250000f) { float d=e-2.0000000f; *lo=17.0789800f+d*60.1018400f; *hi=12.5229100f+d*52.8465600f; }
    else if(e<2.2500000f) { float d=e-2.1250000f; *lo=24.5917100f+d*63.4049600f; *hi=19.1287300f+d*57.2106400f; }
    else if(e<2.5000000f) { float d=e-2.2500000f; *lo=32.5173300f+d*66.1956000f; *hi=26.2800600f+d*60.7093200f; }
    else if(e<3.0000000f) { float d=e-2.5000000f; *lo=49.0662300f+d*68.9474400f; *hi=41.4573900f+d*63.9545400f; }
    else if(e<4.0000000f) { float d=e-3.0000000f; *lo=83.5399500f+d*71.1269200f; *hi=73.4346600f+d*66.3638300f; }
    else if(e<5.0000000f) { float d=e-4.0000000f; *lo=154.6668700f+d*72.3082000f; *hi=139.7984900f+d*67.6099100f; }
    else { float d=e-5.0000000f; *lo=226.9750700f+d*73.0136011f; *hi=207.4084000f+d*68.3324202f; }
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
    s->raw_input_lp=s->raw_det_lp=0.f;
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
    const float discharge=p[4] ? .00005276967f : .00001343284f;
    const int32_t *raw=p[5] ? llfx_raw_input(p) : 0;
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
        // RAW is only a sidechain. The fuzz signal remains the local rectifier.
        float env_rect=rect;
        if(raw) {
            int32_t l=llfx_raw_input_sample(raw,n,0),r=llfx_raw_input_sample(raw,n,1);
            float rx=((l+r)>>1)*(1.f/LLFX_FS);
            s->raw_input_lp+=.00201f*(rx-s->raw_input_lp);
            rx-=s->raw_input_lp;
            s->raw_det_lp+=.00939f*(rx-s->raw_det_lp);
            env_rect=bound(-46.80851f*s->sens*(rx-s->raw_det_lp),0.f,7.5f);
        } else {
            // Keep the sidechain state aligned with local input until needed.
            s->raw_input_lp=s->input_lp;
            s->raw_det_lp=s->det_lp;
        }
        float charge=bound(env_rect-.62f,0.f,6.88f);
        // 100 ohm * 4.7uF attack, as before. R17*C7 discharge plus
        // Q1 base current (~0.22 uA/V above 0.43 V from the DC solve).
        // ORIGINAL: 330k (~1.47 s loaded); FUNK: 84k (~0.39 s loaded).
        if(charge>s->env) s->env+=.04335f*(charge-s->env);
        else {
            float base=bound(s->env-.43f,0.f,6.45f);
            s->env-=discharge*s->env+.00000097518f*base;
        }
        float fuzz=.319728f*rect;
        s->fuzz_lp+=.00166f*(fuzz-s->fuzz_lp);
        fuzz-=s->fuzz_lp;
        s->blend+=.015625f*(mode-s->blend);
        s->gain+=.015625f*(s->gain_target-s->gain);
        // Fixed audio-frame cadence, independent of host DMA block size.
        // 47k is the off-state shunt. Each trim has its own nonlinear
        // conductance curve, with the 200/800 Hz peaks at env=2 V.
        if(!s->tick) {
            float low,high;
            conductance(s->env,&low,&high);
            tune(&s->lo,48.674286f,low,s->res);
            tune(&s->hi,227.837085f,high,s->res);
            s->tick=8;
        }
        --s->tick;
        float input=x+s->blend*(fuzz-x);
        float y=.5f*(run_filter(&s->lo,input)+run_filter(&s->hi,input));
        // R13/R14 passive summing and C15 output coupling.
        s->out_lp+=.00043f*(y-s->out_lp);
        // Match fuzz output level without changing its drive or envelope.
        // Follow the existing mode crossfade to avoid switching clicks.
        float comp=1.f-.748811357f*s->blend;
        pcm[0]=pcm[1]=llfx_audio_sample((y-s->out_lp)*s->gain*comp*LLFX_FS);
    }
}
