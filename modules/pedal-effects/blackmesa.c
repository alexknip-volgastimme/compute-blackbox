// SPDX-License-Identifier: GPL-3.0-only
// RECTO AMP. Original Thick (tepp, TONE3000 741882), measured offline.
// Calibration from drive-profiler/blackmesa. No runtime model files.
#include "amp-volume.h"
#include "blackmesa-core.h"
#define OUTPUT_LEVEL 0.51999600f
_Static_assert(sizeof(Amp)==312,"manifest");

// Red network RP-1F, unloaded wiper. b,m in megohms. C4 680p,
// C23/C24 20n, slope 47k, treble 250k, bass 1M, middle 25k.
// Factor out the common zero at DC before inverting the reference.
INLINE void stack(Amp *s,float b,float m,float t) {
    float p=b+.025f-m;
    float a=413.6f*m*p;
    float c=80.784f*m*p;
    s->target_n[0]=20.68f*b+20.f*m+.17f*t+.517f-4.1778f;
    s->target_n[1]=4.6784f*b+a+3.4f*m+.3196f*t+.11696f-1.991589f;
    s->target_n[2]=c+3.196f*t*p-.5049765f;
    s->target_d[0]=20.68f*b+20.f*m+2.567f;
    s->target_d[1]=23.4784f*b+a-15.4f*m+.90656f;
    s->target_d[2]=c+3.196f*p;
}

// Keep the small third time constant continuous at low Bass and high
// Middle. Finish at the exact reference to avoid a residual shelf.
INLINE void glide(Amp *s) {
    float k=--s->glide ? .08f : 1.f;
    for(unsigned i=0;i<3;i++) {
        s->num[i]+=k*(s->target_n[i]-s->num[i]);
        s->den[i]+=k*(s->target_d[i]-s->den[i]);
    }
    pot_step(s,k);
    const float h=1.f/96.f;
    s->inv=1.f/(s->den[2]+h*(s->den[1]+h*(s->den[0]+h)));
}

// N/N0 then D0/D. Trapezoidal integrators avoid subtracting close
// low-frequency poles in float. Evaluate both sections as unity + delta.
INLINE float tone(Amp *s,float x) {
    float *z=s->z;
    const float h=1.f/96.f;
    float u=(x-4.1778f*z[0]-(1.991589f+h*4.1778f)*z[1])/
            (.5049765f+h*(1.991589f+h*4.1778f));
    float v=z[1]+h*u, w=z[0]+h*v;
    z[1]+=2*h*u; z[0]+=2*h*v;
    x+=s->num[0]*w+s->num[1]*v+s->num[2]*u;
    const float *d=s->den;
    float a=(x-z[2]-(d[0]+h)*z[3]-(d[1]+h*(d[0]+h))*z[4])*s->inv;
    float b=z[4]+h*a, c=z[3]+h*b;
    z[4]+=2*h*a; z[3]+=2*h*b; z[2]+=2*h*c;
    x+=(6.1258f-d[0])*c+(5.362429f-d[1])*b+(.7255005f-d[2])*a;
    x=apply(&s->presence[0],x,1.f);
    x=apply(&s->presence[1],x,1.f);
    float low;
    return x+s->resonance*eq_integrate(&s->depth,x,.007527f,.99247f,.007470f,&low);
}

static __attribute__((noinline)) void controls(Amp *s,const uint8_t *p) {
    unsigned cold=!s->volume.phase,dirty=cold ? 127 : 0;
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
    for(unsigned i=0;i<KNOBS;i++) {
        int target=p[i]>100 ? 100 : p[i],delta=target-s->knob[i];
        if(!delta) continue;
        if(!cold && i!=VOLUME) delta=delta>1 ? 1 : delta< -1 ? -1 : delta;
        s->knob[i]+=delta;dirty|=1u<<i;
    }
    const uint8_t *k=s->knob;
    if(dirty&1) {
        recto_gain(s,k[GAIN]);
    }
    if(dirty&2) amp_volume_set(&s->volume,k[VOLUME],OUTPUT_LEVEL);
    if(dirty&28) {
        float b=.01f*k[BASS];
        stack(s,b*b+.001f*(1.f-2.5f*b)*(1.f-b),.00025f*k[MIDDLE],.01f*k[TREBLE]);
        if(k[BASS]==40 && k[MIDDLE]==50 && k[TREBLE]==60) {
            for(unsigned j=0;j<3;j++) s->target_n[j]=0;
            s->target_d[0]=6.1258f;s->target_d[1]=5.362429f;s->target_d[2]=.7255005f;
        }
    }
    if(dirty&32) {
        // Red presence shunt, C8 3 nF, 22k + 25k, estimated 60k source.
        float tau=.066f+.00075f*k[PRESENCE];
        ratio(&s->presence[0],tau,.096f,1.f);
        ratio(&s->presence[1],.276f,tau+.18f,1.f);
    }
    if(dirty&64) s->resonance=eq_exp2((k[RESONANCE]-50)*.02f)-1.f;
    if(dirty&29) s->glide=cold ? 1 : 160;
    if(cold) initial(&s->history);
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames) {
    Amp *s=state;
    while(frames) {
        if(!s->left) {
            if(!s->volume.phase || !unchanged(s->knob,p,KNOBS)) controls(s,p);
            s->left=8;
        }
        unsigned n=frames>s->left ? s->left : frames;
        s->left-=n; frames-=n;
        for(;n;n--,pcm+=2) {
            __asm__ volatile("" ::: "memory");
            if(s->glide) glide(s);
            float y=thick(s,llfx_pcm_to_volts(llfx_mono(pcm)));
            y=tone(s,y);
            pcm[0]=pcm[1]=llfx_audio_sample(y*llfx_volume_tick(&s->volume)*LLFX_FS);
        }
    }
}
