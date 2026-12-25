// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

// Two free-running carriers, 3 kHz control updates and no delay buffers.
// Carrier modulation is in octaves, SPREAD is the total interval in semitones.
enum { TICK=16 };
typedef struct {
    float phase, inc, delta, width, invwidth;
} Carrier;
typedef struct {
    Carrier c[2];
    float lfo_phase, held, env, peak, rate, base, spread_lo, spread_hi;
    float env_amount, decay, depth, damp, mix, low[2], blend;
    float damp_target, mix_target, blend_target;
    unsigned key[3], rng;
    uint8_t wave, lfo_wave, stereo, tick, initialized;
} RingMod;
_Static_assert(sizeof(RingMod)==140, "manifest state size");

INLINE unsigned bounded(unsigned n,unsigned hi) { return n>hi?hi:n; }
INLINE float magnitude(float x) { return x<0.f?-x:x; }
INLINE float sine(float phase)
{
    float y=lfo_sin(phase);
    return y+.225f*(y*magnitude(y)-y);
}
INLINE float triangle(float phase)
{
    return phase<.5f ? 4.f*phase-1.f : 3.f-4.f*phase;
}
INLINE float slew(float x,float target)
{
    float d=target-x;
    return magnitude(d)<1.e-6f?target:x+.015625f*d;
}

INLINE float blep(float phase,float width,float inv)
{
    if(phase<width) {
        float t=phase*inv;
        return t+t-t*t-1.f;
    }
    if(phase>1.f-width) {
        float t=(phase-1.f)*inv;
        return t*t+t+t+1.f;
    }
    return 0.f;
}
INLINE void set_carrier(Carrier *c,float hz,unsigned wave)
{
    if(hz<.02f) hz=.02f;
    if(hz>12000.f) hz=12000.f;
    float inc=hz*(1.f/48000.f);
    if(!c->inc) c->inc=inc;
    c->delta=(inc-c->inc)*(1.f/TICK);
    c->width=inc;
    if(wave>=2) c->invwidth=1.f/inc;
}
INLINE float oscillator(Carrier *c,unsigned wave)
{
    c->inc+=c->delta;
    float p=c->phase=wrap1(c->phase+c->inc);
    if(wave==0) return sine(p);
    if(wave==1) return triangle(p);
    float edge=blep(p,c->width,c->invwidth);
    if(wave==2) {
        float y=p<.5f?1.f:-1.f;
        return y+edge-blep(wrap1(p+.5f),c->width,c->invwidth);
    }
    float y=2.f*p-1.f-edge;
    return wave==3?y:-y;
}
INLINE void configure(RingMod *s,const uint8_t *p)
{
    unsigned a=llfx_clock_word(p,0),b=llfx_clock_word(p,4),c=llfx_clock_word(p,8);
    if(s->initialized && s->key[0]==a && s->key[1]==b && s->key[2]==c) return;
    unsigned first=!s->initialized;
    s->key[0]=a; s->key[1]=b; s->key[2]=c;
    s->base=.1f*exp2_control(bounded(p[0],240)*.063698802f);
    s->wave=bounded(p[1],4);
    unsigned spread=bounded(p[2],12);
    s->spread_lo=exp2_control(-(float)spread*(1.f/24.f));
    s->spread_hi=exp2_control((float)spread*(1.f/24.f));
    s->rate=.01f*exp2_control(bounded(p[3],100)*.115507468f);
    s->depth=.02f*bounded(p[4],100);
    s->lfo_wave=bounded(p[5],4);
    s->env_amount=.02f*((int)bounded(p[6],200)-100);
    // Approximate 1-exp(-16/(48000*tau)); tau 10..2000 ms.
    float v=(1.f/30.f)*exp2_control(-.076438562f*bounded(p[7],100));
    s->decay=v*(1.f-.5f*v);
    float d=.01f*bounded(p[8],100);
    s->damp_target=1.f-.95f*d*(2.f-d);
    s->mix_target=.01f*bounded(p[9],100);
    s->stereo=p[10]&1u;
    s->blend_target=spread?1.f:0.f;
    if(first) {
        for(unsigned k=0;k<2;++k) {
            s->c[k].phase=0.f; s->c[k].inc=0.f; s->c[k].delta=0.f;
            s->c[k].width=0.f; s->c[k].invwidth=0.f; s->low[k]=0.f;
        }
        s->lfo_phase=s->env=s->peak=0.f;
        s->held=-.23f; s->rng=0x397dce51u;
        s->damp=s->damp_target; s->mix=s->mix_target;
        s->blend=s->blend_target; s->tick=0;
        s->initialized=1;
    } else if(s->blend==0.f && s->blend_target!=0.f) {
        // Start the newly enabled carrier phase-coherent, then fade it in.
        s->c[1].phase=s->c[0].phase;
        s->c[1].inc=s->c[0].inc;
        s->c[1].delta=s->c[0].delta;
        s->c[1].width=s->c[0].width;
        s->c[1].invwidth=s->c[0].invwidth;
        s->tick=0;
    }
    if(!s->env_amount) s->env=s->peak=0.f;
}
INLINE float lfo(RingMod *s,float inc)
{
    float old=s->lfo_phase;
    float p=s->lfo_phase=wrap1(old+inc);
    if(s->lfo_wave==0) return lfo_sin(p);
    if(s->lfo_wave==1) return triangle(p);
    if(s->lfo_wave==2) return 2.f*p-1.f;
    if(s->lfo_wave==3) return 1.f-2.f*p;
    if(p<old) {
        unsigned r=s->rng;
        r^=r<<13; r^=r>>17; r^=r<<5;
        s->rng=r;
        s->held=(float)(r>>8)*(1.f/8388608.f)-1.f;
    }
    return s->held;
}
INLINE void next_tick(RingMod *s,float inc)
{
    float mod=0.f;
    if(s->env_amount!=0.f) {
        // Peak from the preceding control slice, fixed ~3 ms attack.
        float v=s->peak-s->env;
        s->env+=v*(v>0.f?.10516068f:s->decay);
        s->peak=0.f;
        mod=s->env_amount*s->env;
    }
    if(s->depth!=0.f) mod+=s->depth*lfo(s,inc);
    float hz=s->base;
    if(mod!=0.f) hz*=exp2_control(mod);
    set_carrier(&s->c[0],hz*s->spread_lo,s->wave);
    if(s->blend!=0.f || s->blend_target!=0.f)
        set_carrier(&s->c[1],hz*s->spread_hi,s->wave);
    s->tick=TICK;
}
INLINE float damp_sample(float *low,float x,float coeff)
{
    if(coeff>=1.f) *low=x;
    else *low+=coeff*(x-*low);
    return *low;
}
void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    RingMod *s=state;
    if(p[LLFX_RESET]) s->initialized=0;
    configure(s,p);
    float hz=p[11] ? llfx_tempo_hz(llfx_master_bpm(p),llfx_bits(p,96,5)) : s->rate;
    if(hz>60.f) hz=60.f;
    float inc=hz*(TICK/48000.f);
    float mix=s->mix, damp=s->damp, blend=s->blend;
    for(unsigned i=0;i<frames;++i,pcm+=2) {
        if(!s->tick) { s->blend=blend; next_tick(s,inc); }
        --s->tick;
        float left=(float)pcm[0], right=(float)pcm[1];
        if(s->env_amount!=0.f) {
            float a=magnitude(left), b=magnitude(right);
            float peak=(a>b?a:b)*(1.f/LLFX_FS);
            if(peak>1.f) peak=1.f;
            if(peak>s->peak) s->peak=peak;
        }
        if(mix!=s->mix_target) mix=slew(mix,s->mix_target);
        if(damp!=s->damp_target) damp=slew(damp,s->damp_target);
        if(blend!=s->blend_target) blend=slew(blend,s->blend_target);
        float a=oscillator(&s->c[0],s->wave), b=a;
        if(blend!=0.f || s->blend_target!=0.f)
            b=a+blend*(oscillator(&s->c[1],s->wave)-a);
        float wl,wr;
        if(s->stereo) {
            wl=damp_sample(&s->low[0],left*a,damp);
            wr=damp_sample(&s->low[1],right*b,damp);
        } else {
            float wet=(float)llfx_mono(pcm)*(.5f*(a+b));
            wl=wr=damp_sample(&s->low[0],wet,damp);
            s->low[1]=s->low[0];
        }
        // Preserve the dry stereo signal, including bit-exact MIX=0.
        if(mix==1.f) {
            pcm[0]=pcm24(wl); pcm[1]=pcm24(wr);
        } else if(mix!=0.f) {
            pcm[0]=pcm24(left+mix*(wl-left));
            pcm[1]=pcm24(right+mix*(wr-right));
        }
    }
    s->mix=mix; s->damp=damp; s->blend=blend;
}
