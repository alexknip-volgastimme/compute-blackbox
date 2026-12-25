// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "drive-common.h"
// Original Thick. Four ADAA intervals and one FIR frame in both builds.
#define INLINE static inline __attribute__((always_inline))
#define REAL float
typedef struct { float k, mix, z; } Ratio;

// Bilinear (1+s*n)/(1+s*d), times gain, in milliseconds.
// The integrator runs even at unity so automation starts with live state.
INLINE void ratio(Ratio *r,float n,float d,float gain) {
    r->k=1.f/(1.f+96.f*d);
    r->mix=96.f*(n-d)*gain;
}
INLINE float apply(Ratio *r,float x,float gain) {
    float v=(x-r->z)*r->k;
    r->z+=2.f*v;
    return gain*x+r->mix*v;
}
typedef struct { Ratio zero,pole; float gain; } Drive;
INLINE float red_gain(Drive *g,float x) {
    return apply(&g->pole,apply(&g->zero,x,1.f),g->gain);
}

static inline __attribute__((always_inline)) float mesa_root(float x) {
    // Positive normal x>=1. Three reciprocal-root Newton steps reach float
    // precision without a libc import on PI32. No audio lookup table.
    union { float f; uint32_t i; } u={x};
    u.i=0x5f375a86u-(u.i>>1);
    float r=u.f,h=.5f*x;
    r*=1.5f-h*r*r;r*=1.5f-h*r*r;r*=1.5f-h*r*r;
    return x*r;
}
#define MC_SQRT mesa_root
// Compact empirical cascade. All coefficients are dimensionless NAM-FS values.

#define MC_OS 1
#define MC_STAGES 4
typedef struct {
    REAL hp[MC_STAGES],lp[MC_STAGES],drive[MC_STAGES],bias[MC_STAGES],offset[MC_STAGES];
    REAL slope,tilt,tilt_rate,charge_rate,charge_mix,dynamic[4],post[4],phase[3];
    REAL eq[4][6],level;
} MCSetting;
typedef struct {
    REAL hp[MC_STAGES],lp[MC_STAGES],prev[MC_STAGES],root[MC_STAGES];
    REAL linear,tilt,charge,power,bright,post[3],fir[2*MC_OS],phase;
#ifndef DISTORTION
    REAL eq[4][2];
#endif
} MCHistory;

// Primitive of the infinitely smooth x/sqrt(1+x*x) saturator.
INLINE REAL mc_area(REAL x) {
    return MC_SQRT(1+x*x);
}
INLINE REAL mc_average(REAL x,REAL *s,REAL *r) {
    // Rationalize the difference of primitives. Exact ADAA, including d=0;
    // no short-interval switch and no subtraction of nearly equal roots.
    REAL root=mc_area(x),y=(x+*s)/(root+*r);
    *s=x;*r=root;return y;
}
INLINE REAL mc_tick(MCHistory *s,const MCSetting *p,REAL x,Drive *drive) {
#ifdef __clang__
#pragma unroll
#endif
    for(unsigned i=0;i<MC_STAGES;i++) {
        if(i==1) x=red_gain(drive,x);
        x-=low(x,&s->hp[i],p->hp[i]);
        x=low(x,&s->lp[i],p->lp[i]);
        if(i==1) x+=p->tilt*(x-low(x,&s->tilt,p->tilt_rate));
        if(i==2) {
            s->power+=p->dynamic[2]*(x*x-s->power);
            REAL mix=p->dynamic[0]*s->power/(s->power+p->dynamic[1]);
            x+=mix*(x-low(x,&s->bright,p->dynamic[3]));
        }
        REAL input=x;
        x*=p->drive[i];
        if(i==2) {
            // Equivalent bias shift on negative peaks. Only this stage
            // retained a useful memory term in the four-stage fit.
            REAL excess=x<(REAL)-.5 ? -x-(REAL).5 : 0;
            s->charge+=p->charge_rate*(excess-s->charge);
            x+=p->charge_mix*s->charge;
        }
        x=mc_average(x+p->bias[i],&s->prev[i],&s->root[i])-p->offset[i];
        if(i==1) {
            // A residual finite-conductance slope retains detail in
            // overload. Average it over the same interval as the ADAA curve.
            x+=(REAL).5*p->slope*(input+s->linear);
            s->linear=input;
        }
    }
    // Linear output coupling and symmetric three-tap response. This
    // preserves one frame of delay in addition to the four ADAA intervals.
    x-=low(x,&s->post[0],p->post[0]);
    x=low(x,&s->post[1],p->post[1]);
    x=low(x,&s->post[2],p->post[2]);
    // MC_OS > 1 is the offline diagnostic only. Keep the physical tap spacing.
    REAL center=s->fir[MC_OS-1];
    REAL y=center+p->post[3]*(x+s->fir[2*MC_OS-1]-2*center);
    for(unsigned j=2*MC_OS-1;j>0;j--) s->fir[j]=s->fir[j-1];
    s->fir[0]=x;
    x=y;
#ifndef DISTORTION
#ifdef __clang__
#pragma unroll
#endif
    for(unsigned i=0;i<4;i++) {
        const REAL *c=p->eq[i];REAL *z=s->eq[i];
        REAL b=c[1]*z[0]+c[2]*(x-z[1]),l=z[1]+c[0]*b;
        z[0]=2*b-z[0];z[1]=2*l-z[1];
        // Sections 1 and 2 have unit dry gain and no low output (checked on import).
        if (i==1 || i==2) x+=c[4]*b;
        else x=c[3]*x+c[4]*b+c[5]*l;
    }
#endif
    // Bounded first-order phase correction follows interstage power.
    REAL k=p->phase[0]+(p->phase[1]-p->phase[0])*s->power/(p->phase[2]+s->power);
    y=k*x+s->phase;
    s->phase=x-k*y;
#ifdef DISTORTION
    return y;
#else
    return p->level*y;
#endif
}
INLINE void fixed(MCSetting *s) {
    s->hp[0]=3.2714218940e-04f;
    s->hp[1]=1.2191793280e-02f;
    s->hp[2]=1.0656923946e-03f;
    s->hp[3]=4.7059439746e-03f;
    s->lp[0]=8.3408931896e-01f;
    s->lp[1]=4.8857948242e-01f;
    s->lp[2]=1.0081997211e-01f;
    s->lp[3]=8.3408931896e-01f;
    s->drive[0]=6.0121867328e+00f;
    s->drive[1]=8.7937647052e+00f;
    s->drive[2]=5.1723392692e+01f;
    s->drive[3]=1.7307636618e+00f;
    s->bias[0]=-1.0560991546e-02f;
    s->bias[1]=-7.5095050261e-01f;
    s->bias[2]=-6.9550286066e-02f;
    s->bias[3]=3.0128099721e-03f;
    s->offset[0]=-1.0560401715e-02f;
    s->offset[1]=-6.0048627853e-01f;
    s->offset[2]=-6.9382667542e-02f;
    s->offset[3]=3.0127961654e-03f;
    s->slope=6.1556918210e-18f;
    s->tilt=1.6199692288e+00f;
    s->tilt_rate=7.1418337738e-02f;
    s->charge_rate=2.9217652631e-03f;
    s->charge_mix=3.9301741085e-01f;
    s->dynamic[0]=4.3607149754e+00f;
    s->dynamic[1]=8.2681776323e-02f;
    s->dynamic[2]=1.2556236643e-03f;
    s->dynamic[3]=6.6972712943e-01f;
    s->post[0]=9.1251931228e-03f;
    s->post[1]=6.5444143855e-01f;
    s->post[2]=6.5445281706e-01f;
    s->post[3]=-5.7344212164e-02f;
    s->phase[0]=7.2604018670e-01f;
    s->phase[1]=9.5000000000e-01f;
    s->phase[2]=3.9245644094e-04f;
    s->eq[0][0]=5.7096135346e-03f;
    s->eq[0][1]=9.9195798574e-01f;
    s->eq[0][2]=5.6636967411e-03f;
    s->eq[0][3]=1.0000000000e+00f;
    s->eq[0][4]=2.2717843051e+00f;
    s->eq[0][5]=5.7932901396e+00f;
    s->eq[1][0]=3.3213452035e-02f;
    s->eq[1][1]=8.7706976914e-01f;
    s->eq[1][2]=2.9130514708e-02f;
    s->eq[1][3]=1.0000000000e+00f;
    s->eq[1][4]=-2.5999810622e+00f;
    s->eq[1][5]=0.0000000000e+00f;
    s->eq[2][0]=2.5288038583e-01f;
    s->eq[2][1]=5.5107909421e-01f;
    s->eq[2][2]=1.3935709397e-01f;
    s->eq[2][3]=1.0000000000e+00f;
    s->eq[2][4]=-7.3676195519e-01f;
    s->eq[2][5]=0.0000000000e+00f;
    s->eq[3][0]=1.5429201756e-01f;
    s->eq[3][1]=8.0514786393e-01f;
    s->eq[3][2]=1.2422788836e-01f;
    s->eq[3][3]=1.7802114240e+00f;
    s->eq[3][4]=-6.3069086214e-01f;
    s->eq[3][5]=-7.8021142401e-01f;
    s->level=3.4361874186e-01f;
}
INLINE void initial(MCHistory *s) {
    s->prev[0]=-1.0560991546e-02f;s->root[0]=1.0000557899e+00f;
    s->prev[1]=-7.5095050261e-01f;s->root[1]=1.2505706549e+00f;
    s->prev[2]=-6.9550286066e-02f;s->root[2]=1.0024157763e+00f;
    s->prev[3]=3.0128099721e-03f;s->root[3]=1.0000045300e+00f;
}

#ifndef DISTORTION
enum { GAIN,VOLUME,BASS,MIDDLE,TREBLE,PRESENCE,RESONANCE,KNOBS };
#endif
typedef struct {
    MCHistory history;
    Drive drive;
#ifndef DISTORTION
    Ratio presence[2];
    EqHistory depth;
    float resonance;
    float num[3],den[3],inv,z[5];
    float target_n[3],target_d[3];
    LlfxVolume volume;
    uint8_t knob[KNOBS],left,glide;
#else
    uint8_t knob[KNOBS],ready,glide;
#endif
    float pot,target_pot;
} Amp;

INL void recto_gain(Amp *s,unsigned pos)
{
    // V1A -> 1M audio pot with 1 nF bright cap -> V2A.
    // Relative to 75. Small end resistances keep both poles damped.
    float pot=(eq_exp2(.0633985f*pos)-1.f)/80.f;
    s->target_pot=pos==75 ? .325f : pot<.325f ?
        .002f+(.323f/.325f)*pot : .325f+(.673f/.675f)*(pot-.325f);
}

INL void pot_step(Amp *s,float k)
{
    s->pot+=k*(s->target_pot-s->pot);
    float q=1.f-s->pot;
    s->drive.gain=s->pot/.325f;
    ratio(&s->drive.zero,q,.675f,1.f);
    ratio(&s->drive.pole,.325f*.675f,s->pot*q,s->drive.gain);
}

INL float thick(Amp *s,float volts)
{
    // +14.24 dBu for full scale sine in the capture.
    MCSetting c;
    fixed(&c);
    return mc_tick(&s->history,&c,volts*.17708562136f,&s->drive);
}
