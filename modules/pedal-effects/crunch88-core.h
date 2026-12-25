// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "drive-common.h"
// X88R Crunch. The fitted delay and head response belong to AMP only.
#ifndef DISTORTION
enum { GAIN, VOLUME, BASS, MIDDLE, TREBLE, PRESENCE, DEPTH, KNOBS };
#endif
typedef struct {
    float z[8], charge[2], prev, fir[5];
#ifndef DISTORTION
    float delay[4];
    EqHistory fixed[5], resonance;
    float num[3], den[3], inv, stack[5], presence, feedback, depth;
#endif
    float gain[7], target[7];
#ifdef DISTORTION
    uint8_t knob[KNOBS], ramp, ready;
#else
    LlfxVolume volume;
    uint8_t knob[KNOBS], ramp;
#endif
} Amp;

// Biased soft limit. The reciprocal root argument is always >= 1.
// Two Newton iterations. Apply the same approximation to the bias at rest.
INL float bend(float x)
{
    float q=1.f+x*x;
    union {float f; uint32_t i;} u={q};
    u.i=0x5f375a86u-(u.i>>1);
    float r=u.f,h=q*.5f;
    r*=1.5f-h*r*r;
    r*=1.5f-h*r*r;
    return x*r;
}

INL float stages(Amp *s,float x)
{
    const float *g=s->gain;
    x=bend(x*g[0]+(-9.3273494713e-01f))-bend(-9.3273494713e-01f);
    float a=x>0.f ? x : 0.f;
    float detected=a<4.7815824841e-01f ? a*a*1.0456789184e+00f : a-2.3907912420e-01f;
    s->charge[0]+=2.9390621483e-01f*(detected-s->charge[0]);
    x+=(-8.9874752567e-01f)*s->charge[0];
    x-=low(x,s->z+4,g[5]);
    x=low(x,s->z+5,g[6]);
    x=bend(x*g[3]+(6.0177086198e-02f))-bend(6.0177086198e-02f);
    return x;
}

INL float circuit(Amp *s,float x)
{
    x+=s->gain[4]*low(x,s->z,3.1778770531e-02f);
    x-=low(x,s->z+1,7.8245758227e-04f);
    float u=x< -1.f ? -1.f : x>1.f ? 1.f : x;
    x*=(3.2000000000e-01f+u*(1.4000000000e-01f));
    x-=low(x,s->z+2,s->gain[1]);
    x=low(x,s->z+3,s->gain[2]);
    float half=stages(s,(s->prev+x)*.5f);
    s->prev=x;
    float full=stages(s,x);
    // Transposed half-band decimator, one output per input pair.
    float *a=s->fir;
    float outer=.005f*half, mid=-.05f*half, inner=.295f*half;
    float v=a[0]+outer;
    a[0]=a[1]+mid; a[1]=a[2]+inner; a[2]=a[3]+inner+.5f*full;
    a[3]=a[4]+mid; a[4]=outer;
    s->charge[1]+=2.3030476726e-03f*((v>0.f ? v : 0.f)-s->charge[1]);
    v+=(-1.7000000000e+00f)*s->charge[1];
    v-=low(v,s->z+6,8.3804896646e-03f);
    v=low(v,s->z+7,1.8556596662e-01f);
    v*=(3.5000000000e-01f+v*(6.5438142170e-02f+v*(-5.2000000000e-02f)));
    return v;
}

static __attribute__((noinline)) void anchor(int index,float *v)
{
    if(index<=0) {
        v[0]=6.1966815066e+00f;
        v[1]=1.1720946295e-02f;
        v[2]=1.1091131218e-01f;
        v[3]=3.8629294486e+00f;
        v[4]=-8.5973143733e-01f;
        v[5]=6.5640799560e-04f;
        v[6]=5.4236170186e-02f;
    }
    else if(index<=1) {
        v[0]=7.0555755269e+00f;
        v[1]=1.2943190777e-02f;
        v[2]=1.1457385796e-01f;
        v[3]=3.9895978687e+00f;
        v[4]=-8.2125372773e-01f;
        v[5]=8.3695605711e-04f;
        v[6]=5.0559473367e-02f;
    }
    else if(index<=2) {
        v[0]=7.5473831942e+00f;
        v[1]=1.3182097196e-02f;
        v[2]=1.1490038525e-01f;
        v[3]=4.0131200458e+00f;
        v[4]=-8.0340948560e-01f;
        v[5]=9.9025751047e-04f;
        v[6]=4.9584043537e-02f;
    }
    else if(index<=3) {
        v[0]=7.9143364233e+00f;
        v[1]=1.3171734728e-02f;
        v[2]=1.1702349033e-01f;
        v[3]=4.0877501934e+00f;
        v[4]=-7.9351688450e-01f;
        v[5]=1.0801481128e-03f;
        v[6]=4.8055614992e-02f;
    }
    else if(index<=4) {
        v[0]=8.1661273912e+00f;
        v[1]=1.3153316406e-02f;
        v[2]=1.1991501311e-01f;
        v[3]=4.1907360363e+00f;
        v[4]=-7.8474400553e-01f;
        v[5]=1.1582777749e-03f;
        v[6]=4.6993391825e-02f;
    }
    else if(index<=5) {
        v[0]=8.7067395411e+00f;
        v[1]=1.3301063563e-02f;
        v[2]=1.3521411453e-01f;
        v[3]=4.8032950912e+00f;
        v[4]=-7.3365303899e-01f;
        v[5]=1.5385796437e-03f;
        v[6]=4.2718705517e-02f;
    }
    else if(index<=6) {
        v[0]=9.0669650696e+00f;
        v[1]=9.6149757312e-03f;
        v[2]=2.5283541154e-01f;
        v[3]=5.0622052955e+00f;
        v[4]=-7.6754471072e-01f;
        v[5]=2.0483597058e-03f;
        v[6]=4.0272556196e-02f;
    }
    else if(index<=7) {
        v[0]=9.4709635094e+00f;
        v[1]=1.4190391328e-02f;
        v[2]=1.9097086292e-01f;
        v[3]=5.0622052955e+00f;
        v[4]=-6.6541922910e-01f;
        v[5]=1.5881946607e-03f;
        v[6]=4.1139573645e-02f;
    }
    else {
        v[0]=9.3229815782e+00f;
        v[1]=1.0924251880e-02f;
        v[2]=3.9782269314e-01f;
        v[3]=5.0622052955e+00f;
        v[4]=-7.2584630719e-01f;
        v[5]=1.8726447889e-03f;
        v[6]=3.8954027666e-02f;
    }
}

static __attribute__((noinline)) void gain_setup(Amp *s,int value)
{
    float *v=s->target;
    int n=value<20 ? 0 : value-20;
    int i=n==80 ? 7 : n/10;
    float t=(n-i*10)*.1f, end[7];
    anchor(i,v); anchor(i+1,end);
    for(unsigned j=0;j<7;j++) v[j]+=t*(end[j]-v[j]);
    if(value<20) v[0]+=(value-20)*.20f;
    v[0]=eq_exp2(v[0]);
    v[3]=eq_exp2(v[3]);
}

INL void crunch_gain(Amp *s,int value,int cold)
{
    gain_setup(s,value);
    if(cold) for(unsigned i=0;i<7;i++) s->gain[i]=s->target[i];
    else s->ramp=64;
}

INL float crunch(Amp *s,float x)
{
    if(s->ramp) {
        float a=--s->ramp ? .125f : 1.f;
        for(unsigned j=0;j<7;j++) s->gain[j]+=a*(s->target[j]-s->gain[j]);
    }
    return circuit(s,x);
}
