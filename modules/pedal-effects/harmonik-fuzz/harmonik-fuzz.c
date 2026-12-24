// SPDX-License-Identifier: GPL-3.0-only
// HARMONIK FUZZ. Alex Knip's four-control pedal, UCX session 01.
#include "calibration.h"
#include "../dsp.h"
#include "fit.h"

typedef struct {
    float bass, fat_k, edge, lead_k, drive;
    float high_k, tone, tone_k, level, dry;
    float bias, bulk_k, rect, feed;
} Control;
typedef struct {
    Control current, target;
    float input, coupling, fat, lead, base, bulk, charge, body, feedback, inter, junction, load, dc, high, tone;
    float in[7], mid[7], delay[3];
    int32_t dry[14];
    unsigned index, key, mix_key, remaining;
} Fuzz;
_Static_assert(sizeof(Fuzz)==312,"manifest state size");

INLINE float low(float x,float *s,float k)
{
    float d=k*(x-*s), y=*s+d;
    *s=y+d;
    return y;
}

INLINE float curve(float x)
{
    float q=x*x;
    return x*(27.f+q)/(27.f+9.f*q);
}

INLINE float knee(float x)
{
    return curve(x>3.f ? 3.f : (x< -3.f ? -3.f : x));
}

// Both controls affect the drive and spectral balance before saturation.
INLINE float front(Fuzz *s,float x)
{
    Control *c=&s->current;
    x-=low(x,&s->input,C0);
    x-=low(x,&s->coupling,C1);
    x+=c->bass*low(x,&s->fat,c->fat_k);
    x+=c->edge*(x-low(x,&s->lead,c->lead_k));
    return c->drive*low(x,&s->base,C7);
}

// Normalized transconductance proxies for Q1 and Q2. Both currents are
// deviations from their quiescent values. Compute the instantaneous return
// at fixed capacitor states, then advance the three charge states once.
INLINE float pair(Fuzz *s,float x)
{
    const Control *c=&s->current;
    float shift=c->bias*low(__builtin_fabsf(x),&s->bulk,c->bulk_k);
    float drive=C9*(x+shift-C8*s->charge)-C30*s->feedback;
    float offset=C14+C15*C12*s->body;
    // Predict Q2 from the open-loop current and the stored body charge.
    // The quadratic accounts for the two slopes around the bias point.
    float first=drive/(1.f+__builtin_fabsf(drive));
    float y=first+C12*s->body;
    float v=drive-(C29*C15)*(C59+C60*y)*y;
    float b=v/(1.f+__builtin_fabsf(v));
    // With these coefficients |body| < 1.77 and the argument stays
    // inside +/-1.72. Only the diode stage needs the clamp.
    float t=curve(C15*b+offset)-curve(C14);
    low(b+c->rect*__builtin_fabsf(b)+C31*t,&s->charge,C11);
    low(b-C32*t,&s->body,C13);
    low(t+C33*__builtin_fabsf(t),&s->feedback,C34);
    float u=t-C16*low(t,&s->inter,C17);
    // The asymmetric clipper retains charge between the two edges.
    // Keep the operating point silent even with float rounding.
    float memory=s->junction;
    float h=C18*u+c->feed*b-C37*memory;
    float q=knee(h+C19*__builtin_fabsf(h)+C36)-knee(C36);
    low(q+C38*__builtin_fabsf(q),&s->junction,C39);
    return q+C20*u+C28*b+C40*__builtin_fabsf(b)
            +C41*__builtin_fabsf(u)+C42*memory;
}

INLINE float output_stage(Fuzz *s,float u)
{
    // Slow loading changes the relative gains on the two half-cycles.
    float l=low(u,&s->load,C43);
    // Q1 and Q2 charge shift the loading curve as the attack subsides.
    float q=s->charge, b=s->body, a=__builtin_fabsf(u);
    u=u*(C44+u*(C46+C57*u)+C47*l+C52*q+C55*b+C58*a)
        +l*(C45+C48*l)+a*(C49+C53*q+C56*b)
        +C50*__builtin_fabsf(l)+C51*q+C54*b;
    u-=low(u,&s->dc,C21);
    u=low(u,&s->high,s->current.high_k);
    return s->current.level*u+s->current.tone*low(u,&s->tone,s->current.tone_k);
}

INLINE void configure(Fuzz *s,const uint8_t *p)
{
    unsigned key=1u+p[0]+(p[1]<<7)+(p[2]<<14)+(p[3]<<21);
    unsigned mix_key=p[4]+(p[5]<<8);
    if (s->key==key && s->mix_key==mix_key) return;
    float h=p[0], f=p[1], t=p[2], v=p[3]*.01f;
    // Ease into the steep treble boost while preserving measured knots.
    if(h>90.f) {
        float u=h-90.f;
        h=90.f+u*(.38f+.062f*u);
    } else if(h>79.f) {
        float u=h-79.f;
        h=79.f+u*(.62f+(.38f/11.f)*u);
    }
    Control *c=&s->target;
    c->bass=C2(f); c->fat_k=C3(f);
    c->edge=C4(h); c->lead_k=C5(h);
    c->drive=exp2_control(C6(h))*FAT_SCALE(f);
    c->high_k=C22(t); c->tone_k=C25(t);
    // Centre is the measured v4 circuit. Widen by relaxing both
    // rectifiers and feeding more Q1 current to the diode network.
    // Narrow by charging the input bias faster and driving Q1 harder.
    float left=p[5]<50 ? (50-p[5])*.02f : 0.f;
    float right=p[5]>50 ? (p[5]-50)*.02f : 0.f;
    c->bias=C26*(1.f-left)+.87f*right*(1.45f-.45f*right);
    c->bulk_k=C27+.018f*right*(2.f-right);
    c->rect=C10+.94f*left;
    c->feed=C35+1.50f*left+.45f*right;
    c->drive*=1.f+2.55f*right*right;
    // Keep the original trim at centre. Only the wet gain follows PULSE.
    float volume=LEVEL_TRIM*v*(.83f+.17f*v);
    volume*=1.f-.13f*left+.22f*right*right*right;
    // Ramp both output gains directly so a tone sweep cannot boost the lows.
    c->level=C23(t)*volume;
    c->tone=C24(t)*volume;
    c->dry=.01f*p[4];
    s->remaining=s->key?256:1;
    s->key=key;
    s->mix_key=mix_key;
}

INLINE void advance(Fuzz *s)
{
    float f=1.f/s->remaining;
#define MOVE(field) s->current.field+=f*(s->target.field-s->current.field)
    MOVE(bass); MOVE(fat_k); MOVE(edge); MOVE(lead_k); MOVE(drive);
    MOVE(bias); MOVE(bulk_k); MOVE(rect); MOVE(feed);
    MOVE(high_k); MOVE(tone); MOVE(tone_k); MOVE(level); MOVE(dry);
#undef MOVE
    --s->remaining;
}

// Tommy OD's 15-tap half-band pair. The integer branch meets the
// interpolated branch seven input frames later, including decimation.
INLINE float halfway(float *h, float x)
{
    float y=.62403951f*(h[2]+h[3])-.16664168f*(h[1]+h[4])
           +.06176405f*(h[0]+h[5])-.01916188f*(x+h[6]);
    h[6]=h[5]; h[5]=h[4]; h[4]=h[3]; h[3]=h[2];
    h[2]=h[1]; h[1]=h[0]; h[0]=x;
    return y;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Fuzz *s=state;
    configure(s,p);
    for(unsigned i=0;i<frames;i++,pcm+=2){
        if(s->remaining) advance(s);
        float x=llfx_pcm_to_volts(llfx_mono(pcm));
        float a=s->in[3], b=halfway(s->in,x);
        __asm__ volatile("" : "+r"(a), "+r"(b));
        a=front(s,a);
        b=front(s,b);
        // Each phase needs the charge values from its own pair update.
        a=output_stage(s,pair(s,a));
        b=output_stage(s,pair(s,b));
        float y=.5f*(s->delay[2]+halfway(s->mid,b));
        s->delay[2]=s->delay[1]; s->delay[1]=s->delay[0]; s->delay[0]=a;
        int32_t wet=llfx_volts_to_pcm(y);
        unsigned j=s->index;
        float dry=s->current.dry;
        int32_t l=wet,r=wet;
        if(dry!=0.f){
            l=llfx_audio_sample(wet+dry*s->dry[j]);
            r=llfx_audio_sample(wet+dry*s->dry[j+1]);
        }
        s->dry[j]=pcm[0]; s->dry[j+1]=pcm[1];
        s->index=j==12?0:j+2;
        pcm[0]=l; pcm[1]=r;
    }
}
