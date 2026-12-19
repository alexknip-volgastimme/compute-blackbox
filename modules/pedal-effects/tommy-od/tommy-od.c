// SPDX-License-Identifier: GPL-3.0-only
// Tommy OD v2. Measured modified Timmy, LM833N, session 02-F2.
#include "calibration.h"
#include "tommy_cal.h"
#define REAL float
#define ZERO 0.f
#define SEL(x,n,p) ((x)<0.f?(n):(p))
#define ABS(x) __builtin_fabsf(x)
#define LIMIT(x,l,h) ((x)<(l)?(l):((x)>(h)?(h):(x)))
// Control rate log, normalized to 1..2. The companion conductance is positive.
static inline float LOG_G(float x)
{
    union { float f; unsigned u; } a={x};
    int e=(int)(a.u>>23)-127;
    a.u=(a.u&0x7fffff)|0x3f800000;
    float t=(a.f-1.f)/(a.f+1.f),q=t*t;
    return .69314718056f*e+2.f*t*(1.f+q*(1.f/3.f+q*(.2f+q/7.f)));
}
#include "core.h"

typedef struct {
    Coef c;
    Memory m;
    float in[7], mid_history[7], delay[3];
    int32_t dry[14];
    unsigned key,index;
} Digital;
_Static_assert(sizeof(Digital)==264,"manifest state size");

TINLINE float curve(unsigned v,float lo,float a,float b,float c,float hi)
{
    if(v<25) return lo+v*.04f*(a-lo);
    if(v<50) return a+(v-25)*.04f*(b-a);
    if(v<75) return b+(v-50)*.04f*(c-b);
    if(v>=100) return hi;
    return c+(v-75)*.04f*(hi-c);
}

// 15 tap half-band FIR at 96 kHz. Only the fractional polyphase branch.
TINLINE float halfway(float *h,float x)
{
    float y=.62403951f*(h[2]+h[3])-.16664168f*(h[1]+h[4])
           +.06176405f*(h[0]+h[5])-.01916188f*(x+h[6]);
    h[6]=h[5]; h[5]=h[4]; h[4]=h[3]; h[3]=h[2];
    h[2]=h[1]; h[1]=h[0]; h[0]=x;
    return y;
}

TINLINE void process_block(Digital *s,const uint8_t *p,int32_t *pcm,unsigned frames,int ge)
{
    float dry=.01f*p[4];
    for(unsigned i=0;i<frames;i++,pcm+=2){
        float x=llfx_pcm_to_volts(llfx_mono(pcm));
        float full=s->in[3],mid=halfway(s->in,x);
        float exact=step(&s->m,&s->c,full,ge);
        // PI32 register pressure: let the second half-step reload the state
        // instead of spilling live values across both nonlinear solves.
        __asm__ volatile("" ::: "memory");
        float fractional=step(&s->m,&s->c,mid,ge);
        float y=.5f*(s->delay[2]+halfway(s->mid_history,fractional));
        s->delay[2]=s->delay[1]; s->delay[1]=s->delay[0]; s->delay[0]=exact;
        // Independent, latency-matched digital DI. Keep both input channels.
        unsigned j=s->index;
        int32_t l=s->dry[j],r=s->dry[j+1];
        s->dry[j]=pcm[0]; s->dry[j+1]=pcm[1]; s->index=j==12?0:j+2;
        int32_t wet=llfx_volts_to_pcm(y);
        pcm[0]=llfx_audio_sample(wet+dry*l);
        pcm[1]=llfx_audio_sample(wet+dry*r);
    }
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Digital *s=state;
    unsigned key=1u+p[0]+(p[1]<<7)+(p[2]<<14)+((unsigned)p[3]<<21)
                    +((unsigned)p[5]<<28)+((unsigned)p[6]<<30);
    if(s->key!=key){
        configure(&s->c,curve(p[0],RG0,RG1,RG2,RG3,RG4),curve(p[1],RB0,RB1,RB2,RB3,RB4),
                  curve(p[2],T0,T1,T2,T3,T4),curve(p[3],0.f,V1,V2,V3,1.f),p[5],p[6]);
        if(!p[6]) s->m.fb=0.f;
        s->key=key;
    }
#ifndef TOMMY_V1
    if(p[5]==1) process_block(s,p,pcm,frames,1);
    else
#endif
    process_block(s,p,pcm,frames,0);
}
