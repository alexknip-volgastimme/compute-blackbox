// SPDX-License-Identifier: GPL-3.0-only
// Ampere Distortion v1. Mono pedal. Input and output keep the physical polarity.
#include "calibration.h"
#include "calibrated.h"
#define REAL float
#define CLAMP(x) ((x)<-1.95f ? -1.95f : ((x)>1.95f ? 1.95f : (x)))
#define ABS(x) __builtin_fabsf(x)
#include "core.h"

typedef struct {
    Coef c;
    Memory m;
    float in[7], mid_history[7], delay[3];
    unsigned key;
} Digital;
_Static_assert(sizeof(Digital)==284,"state size");

INLINE float curve(unsigned v,float lo,float a,float b,float c,float hi)
{
    if(v<25) return lo+v*.04f*(a-lo);
    if(v<50) return a+(v-25)*.04f*(b-a);
    if(v<75) return b+(v-50)*.04f*(c-b);
    if(v>=100) return hi;
    return c+(v-75)*.04f*(hi-c);
}

// 15 tap half-band FIR at 96 kHz. Only the fractional polyphase branch.
INLINE float halfway(float *h,float x)
{
    float y=.62403951f*(h[2]+h[3])-.16664168f*(h[1]+h[4])
           +.06176405f*(h[0]+h[5])-.01916188f*(x+h[6]);
    h[6]=h[5]; h[5]=h[4]; h[4]=h[3]; h[3]=h[2];
    h[2]=h[1]; h[1]=h[0]; h[0]=x;
    return y;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Digital *s=state;
    unsigned key=1u+p[0]+(p[1]<<8)+(p[2]<<16)+((unsigned)p[3]<<24);
    if(s->key!=key){
        configure(&s->c,curve(p[0],0.f,G1,G2,G3,1.f),curve(p[1],0.f,B1,B2,B3,1.f),
                  curve(p[2],0.f,T1,T2,T3,1.f),curve(p[3],0.f,V1,V2,V3,1.f));
        // Shorted capacitors must not hold trapezoidal Nyquist states.
        if(p[1]>=100) s->m.c13=0.f;
        if(!p[3]) s->m.post=0.f;
        s->key=key;
    }
    for(unsigned i=0;i<frames;i++,pcm+=2){
        float x=llfx_pcm_to_volts(llfx_mono(pcm));
        float full=s->in[2];
        float mid=halfway(s->in,x);
        float exact=step(&s->m,&s->c,mid);
        float fractional=step(&s->m,&s->c,full);
#ifdef AMPERE_TEST_NO_FIR
        float y=s->delay[2];
        (void)fractional;
#else
        float y=.5f*(s->delay[2]+halfway(s->mid_history,fractional));
#endif
        s->delay[2]=s->delay[1]; s->delay[1]=s->delay[0]; s->delay[0]=exact;
        pcm[0]=pcm[1]=llfx_volts_to_pcm(y);
    }
}
