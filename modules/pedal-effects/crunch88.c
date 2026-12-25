// SPDX-License-Identifier: GPL-3.0-only
// CRUNCH 88 AMP. Calibration from drive-profiler/crunch88.
// Complete capture in converter FS. No cabinet or separate PA model.
#include "amp-volume.h"
#include "crunch88-core.h"
#define OUTPUT_LEVEL 3.2550028000e+00f
_Static_assert(sizeof(Amp)==268, "manifest state");

// Only the three fixed sections above 500 Hz use direct form II.
// The bass sections retain the low-frequency precision of the SVF.
INL float peak(EqHistory *z,float x,float a,float b,float gain)
{
    float w=x+a*z->z1+b*z->z2;
    float y=x+gain*(w-z->z2);
    z->z2=z->z1; z->z1=w;
    return y;
}

INL float voicing(Amp *s,float v)
{
    float y=s->delay[3];
    s->delay[3]=s->delay[2]; s->delay[2]=s->delay[1];
    s->delay[1]=s->delay[0]; s->delay[0]=v;
    y=eq_section_tick(&(EqSection){3.8031354719e-03f,9.9605378798e-01f,3.7881274929e-03f,1.0000000000e+00f,-1.0379284399e+00f,-1.0000000000e+00f},s->fixed+0,y);
    y=drive_bell(s->fixed+1,y,7.2544121864e-03f,9.9603148160e-01f,7.2256229182e-03f,1.6568711303e-01f);
    y=peak(s->fixed+2,y,1.6050360475e+00f,-6.0976461127e-01f,-1.4200770737e-01f);
    y=peak(s->fixed+3,y,1.2968707049e+00f,-4.6500847539e-01f,-5.7080662945e-02f);
    y=peak(s->fixed+4,y,-6.2617347939e-01f,-6.2795228747e-02f,-4.2174214706e-01f);
    return y*3.7327619921e-01f;
}

// X88R Crunch C16-18, R30, VR7-9 with unloaded treble wiper.
// Resistance in Mohm, time in ms. Factor the common DC zero out.
INL void stack_setup(Amp *s,float b,float m,float t)
{
    float p=.003f+.997f*b*b*b+.025f-m;
    float a=494.34f*m*p+6.14196f*m, c=67.56156f*m*p;
    float u=44.47f*m+22.47f*p;
    s->num[0]=u+.1175f*t-3.76323375f;
    s->num[1]=a+3.55696f*p+.24299f*t-1.56255592625f;
    s->num[2]=c+2.67289f*p*t-.30560765056f;
    s->den[0]=u+2.1855f;
    s->den[1]=a+26.30496f*p+.24299f;
    s->den[2]=c+2.67289f*p;
    if(s->knob[BASS]==50 && s->knob[MIDDLE]==50 && s->knob[TREBLE]==50) {
        s->num[0]=s->num[1]=s->num[2]=0.f;
        s->den[0]=5.88998375f; s->den[1]=4.87161442625f; s->den[2]=.49287700619f;
    }
    const float h=1.f/96.f;
    const float *d=s->den;
    s->inv=1.f/(d[2]+h*(d[1]+h*(d[0]+h)));
}

// Trapezoidal N/N50 and D50/D as in the RECTO implementation.
// Keep histories running at noon so that edits have no cold filters.
INL float tone(Amp *s,float x)
{
    float *z=s->stack;
    const float h=1.f/96.f;
    float u=(x-3.76323375f*z[0]-(1.56255592625f+h*3.76323375f)*z[1])/
            (.30560765056f+h*(1.56255592625f+h*3.76323375f));
    float v=z[1]+h*u, w=z[0]+h*v;
    z[1]+=2*h*u; z[0]+=2*h*v;
    x+=s->num[0]*w+s->num[1]*v+s->num[2]*u;
    const float *d=s->den;
    float a=(x-z[2]-(d[0]+h)*z[3]-(d[1]+h*(d[0]+h))*z[4])*s->inv;
    float b=z[4]+h*a, c=z[3]+h*b;
    z[4]+=2*h*a; z[3]+=2*h*b; z[2]+=2*h*c;
    x+=(5.88998375f-d[0])*c+(4.87161442625f-d[1])*b+(.49287700619f-d[2])*a;

    // Relative high-frequency feedback shelf and low resonance.
    x+=s->feedback*(x-low(x,&s->presence,.2007f));
    float unused;
    return x+s->depth*eq_integrate(&s->resonance,x,.00654508f,.994749f,.0065107f,&unused);
}

INL void controls(Amp *s,const uint8_t *p)
{
    unsigned cold=!s->volume.phase, dirty=cold ? 127u : 0u;
    const uint8_t *k=s->knob;
    if(!cold && unchanged(k,p,KNOBS)) return;
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
    for(unsigned i=0;i<KNOBS;i++) {
        int d=(p[i]>100 ? 100 : p[i])-s->knob[i];
        if(!d) continue;
        if(!cold && i!=VOLUME) d=d>1 ? 1 : d< -1 ? -1 : d;
        s->knob[i]+=d;
        dirty|=1u<<i;
    }
    if(dirty&1) {
        crunch_gain(s,k[GAIN],cold);
    }
    if(dirty&2) amp_volume_set(&s->volume,k[VOLUME],OUTPUT_LEVEL);
    if(dirty&28) stack_setup(s,.01f*k[BASS],.00025f*k[MIDDLE],.01f*k[TREBLE]);
    if(dirty&32) s->feedback=eq_exp2((k[PRESENCE]-50)*.02f)-1.f;
    if(dirty&64) s->depth=.8f*(eq_exp2((k[DEPTH]-50)*.02f)-1.f);
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Amp *s=state;
    while(frames) {
        controls(s,p);
        unsigned n=frames>8 ? 8 : frames;
        frames-=n;
        for(;n;n--,pcm+=2) {
            __asm__ volatile("" ::: "memory");
            float x=llfx_mono(pcm)*(1.f/LLFX_FS);
            float y=tone(s,voicing(s,crunch(s,x)));
            pcm[0]=pcm[1]=llfx_audio_sample(y*llfx_volume_tick(&s->volume)*LLFX_FS);
        }
    }
}
