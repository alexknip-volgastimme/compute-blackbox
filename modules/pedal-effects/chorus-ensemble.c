// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"
#include "lfo-random.h"

// Shared fractional-delay histories, one master LFO, at most six taps per input.
// No lookahead, no block buffering, no CPU1 dependency. At 48 kHz: 3-39 ms including DECOUPLE.
enum { RING=2048, MASK=2047, VOICES=6, TICK=16 };
typedef struct {
    float ring[RING], low, tone, dc;
} Channel;
typedef struct {
    float delay[2], step[2], weight, wstep, side, sstep, base;
} Voice;
typedef struct {
    Channel ch[2];
    Voice voice[VOICES];
    unsigned key[3], mode, n, write, age, tick, active, last_n;
    float phase, rate, depth, decouple, width;
    float fb, lp, hp, cut, dry, wet;
    float fb_t, lp_t, hp_t, cut_t, dry_t, wet_t;
    float ensemble, ensemble_t;
    unsigned wave;
    uint32_t cycle;
} Chorus;
_Static_assert(sizeof(Chorus)==16748, "manifest state size");

INLINE unsigned bounded(unsigned n,unsigned hi) { return n>hi?hi:n; }
INLINE float clamp(float x,float lo,float hi) { return x<lo?lo:x>hi?hi:x; }
INLINE float slew(float x,float y) {
    float d=y-x;
    return d<1.e-6f && d>-1.e-6f ? y : x+.015625f*d;
}
INLINE float pole(float hz) {
    return 1.f-exp2_control(-.000188846256f*hz);
}
INLINE float target(const Chorus *s,const Voice *v,float phase,float offset) {
    if(s->wave==4)
        return v->base+s->depth*(2.f*lfo_smooth_random(s->cycle,phase+offset)-1.f);
    phase=wrap1(wrap1(phase)+offset);
    float shape;
    switch(s->wave) {
    case 1: shape=1.f-4.f*__builtin_fabsf(phase-.5f); break;
    case 2: shape=2.f*phase-1.f; break;
    case 3: shape=1.f-2.f*phase; break;
    default: shape=lfo_sin(phase); break;
    }
    return v->base+s->depth*shape;
}
INLINE void configure(Chorus *s,const uint8_t *p) {
    unsigned a=llfx_clock_word(p,0),b=llfx_clock_word(p,4),c=llfx_clock_word(p,8);
    unsigned wave=p[13]<=4?p[13]:0;
    if(s->mode && s->key[0]==a && s->key[1]==b && s->key[2]==c && s->wave==wave) return;
    unsigned first=!s->mode, mode=1u+(p[9]&1u);
    unsigned structural=first || s->mode!=mode;
    s->key[0]=a;s->key[1]=b;s->key[2]=c;
    s->mode=mode;
    s->wave=wave;
    s->n=bounded(p[2],VOICES);
    if(!s->n)s->n=1;
    // DECOUPLE jointly controls LFO phase spacing and 0-24 ms base
    // delay spread. Keep v4 delay limits (3-39 ms at maximum DEPTH).
    unsigned decouple=bounded(p[3],100);
    float spread=s->n>1?(float)decouple:0.f;
    float span=11.52f*spread;
    float spacing=s->n>1?span/(float)(s->n-1):0.f;
    for(unsigned i=0;i<s->n;++i)s->voice[i].base=576.f-1.44f*spread+spacing*i;
    // Keep the 1/N feedback sum unchanged; compensate only the wet output
    // by sqrt(N/2) for N>2. Constants avoid sqrt or tables in executable data.
    // Newton approximation to sqrt(n/2), control rate only. Starting at
    // 2.5 gives float accuracy over the supported interval [1.5,3].
    float e=1.f;
    if(s->n>2) {
        float a=.5f*s->n;
        e=2.5f;
        for(unsigned j=0;j<5;++j)e=.5f*(e+a/e);
    }
    // Fixed +6 dB trim on processed voices only; leave loop and clean bass unchanged.
    s->ensemble_t=e*1.995262315f;
    s->rate=.02f*exp2_control(bounded(p[0],100)*.08965784285f);
    s->depth=2.88f*bounded(p[1],100);
    s->decouple=.01f*decouple;
    // Normalized tap average with loop gain strictly below unity.
    s->fb_t=((int)bounded(p[4],200)-100)*.009f;
    unsigned cut=bounded(p[5],77);
    s->hp_t=pole(cut?30.f+10.f*cut:40.f);
    s->cut_t=cut?1.f:0.f;
    unsigned tone=bounded(p[6],100);
    s->lp_t=tone==100?1.f:pole(1500.f*exp2_control(.034150375f*tone));
    float mix=.01f*bounded(p[7],100);
    float gain=exp2_control(((int)bounded(p[8],24)-12)*.166096405f);
    s->dry_t=gain*(1.f-mix);
    s->wet_t=gain*mix;
    s->width=.01f*bounded(p[10],100);
    if(first) {
        s->fb=s->fb_t;s->lp=s->lp_t;s->hp=s->hp_t;s->cut=s->cut_t;
        s->dry=s->dry_t;s->wet=s->wet_t;s->ensemble=s->ensemble_t;
        s->cycle=0x9e3779b9u;
    }
    if(structural) {
        s->write=s->age=s->tick=0;
        s->active=s->last_n=s->n;
        for(unsigned j=0;j<2;++j)s->ch[j].low=s->ch[j].tone=s->ch[j].dc=0.f;
        const float inv=1.f/(float)s->n;
        for(unsigned i=0;i<s->n;++i) {
            Voice *v=&s->voice[i];
            float offset=s->decouple*i*inv;
            v->delay[0]=target(s,v,s->phase+offset,0.f);
            v->delay[1]=target(s,v,s->phase+offset+.5f*inv,0.f);
            v->step[0]=v->step[1]=v->wstep=v->sstep=0.f;
            v->weight=inv;
            v->side=s->n>1 && mode==1 ?
                inv*s->width*(1.f-2.f*i/(float)(s->n-1)):0.f;
        }
    }
}
INLINE void next_tick(Chorus *s,float inc) {
    s->phase+=inc;
    if(s->phase>=1.f) {
        s->phase-=1.f;
        ++s->cycle;
    }
    const float inv=1.f/(float)s->n;
    // Previous removals have completed their 16-frame fade. Only the active
    // taps, plus taps fading out this tick, enter either DSP loop.
    unsigned old=s->last_n;
    s->active=old>s->n?old:s->n;
    s->last_n=s->n;
    for(unsigned i=0;i<s->active;++i) {
        Voice *v=&s->voice[i];
        unsigned on=i<s->n;
        float weight=on?inv:0.f;
        float side=on && s->n>1 && s->mode==1?
            inv*s->width*(1.f-2.f*i/(float)(s->n-1)):0.f;
        float offset=s->decouple*(on?i:0)*inv;
        float ph=s->phase+offset;
        float dl=target(s,v,ph,0.f);
        if(i>=old) {
            // A re-enabled tap starts at its live delay, with zero gain.
            v->weight=v->side=0.f;
            v->delay[0]=dl;
            v->delay[1]=target(s,v,ph,.5f*inv);
        }
        v->wstep=(weight-v->weight)*(1.f/TICK);
        v->sstep=(side-v->side)*(1.f/TICK);
        v->step[0]=clamp((dl-v->delay[0])*(1.f/TICK),-2.f,2.f);
        if(s->mode==2)
            v->step[1]=clamp((target(s,v,ph,.5f*inv)-v->delay[1])*(1.f/TICK),-2.f,2.f);
    }
    s->tick=TICK;
}
INLINE float tap(const Channel *c,unsigned write,unsigned age,float d) {
    unsigned n=(unsigned)d;
    float f=d-(float)n;
    unsigned a=(write-n)&MASK;
    float x=age>=n?c->ring[a]:0.f;
    float y=age>n?c->ring[(a-1u)&MASK]:0.f;
    return x+f*(y-x);
}
INLINE float clean_low(Channel *c,float x,float hp,float cut) {
    c->low+=hp*(x-c->low);
    return cut*c->low;
}
INLINE float color(Channel *c,float x,float lp) {
    c->tone+=lp*(x-c->tone);
    return c->tone;
}
INLINE float loop(Channel *c,float y,float fb) {
    // DC protection and bounded headroom, including maximum feedback.
    c->dc+=.002f*(y-c->dc);
    return fb*(y-c->dc);
}
void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames) {
    Chorus *s=state;
    if(p[LLFX_RESET]) {s->mode=0;s->phase=0.f;}
    configure(s,p);
    float hz=p[11] ? llfx_tempo_hz(llfx_master_bpm(p),llfx_bits(p,112,5)) : s->rate;
    if(hz>60.f)hz=60.f;
    float inc=hz*(TICK/48000.f);
    unsigned stereo=s->mode==2,write=s->write,age=s->age;
    Channel *l=&s->ch[0],*r=&s->ch[1];
    float fb=s->fb,lp=s->lp,hp=s->hp,cut=s->cut,dry=s->dry,wet=s->wet,ensemble=s->ensemble;
    for(unsigned i=0;i<frames;++i,pcm+=2) {
        if(!s->tick)next_tick(s,inc);
        --s->tick;
        if(fb!=s->fb_t)fb=slew(fb,s->fb_t);
        if(lp!=s->lp_t)lp=slew(lp,s->lp_t);
        if(hp!=s->hp_t)hp=slew(hp,s->hp_t);
        if(cut!=s->cut_t)cut=slew(cut,s->cut_t);
        if(dry!=s->dry_t)dry=slew(dry,s->dry_t);
        if(wet!=s->wet_t)wet=slew(wet,s->wet_t);
        if(ensemble!=s->ensemble_t)ensemble=slew(ensemble,s->ensemble_t);
        float x=(float)pcm[0],y=(float)pcm[1];
        float low_l=clean_low(l,x,hp,cut),low_r=clean_low(r,y,hp,cut);
        float a=0.f,b=0.f;
        for(unsigned j=0;j<s->active;++j) {
            Voice *v=&s->voice[j];
            v->weight+=v->wstep;v->side+=v->sstep;
            v->delay[0]+=v->step[0];
            float t=tap(l,write,age,v->delay[0]);
            a+=t*v->weight;
            if(stereo) {
                v->delay[1]+=v->step[1];
                b+=tap(r,write,age,v->delay[1])*v->weight;
            } else b+=t*v->side;
        }
        float left=color(l,stereo?a:a+b,lp),right=color(r,stereo?b:a-b,lp);
        if(stereo) {
            l->ring[write]=clamp(x-low_l+loop(l,left,fb),-LLFX_BUS_FS,LLFX_BUS_FS);
            r->ring[write]=clamp(y-low_r+loop(r,right,fb),-LLFX_BUS_FS,LLFX_BUS_FS);
        } else {
            l->ring[write]=clamp(.5f*(x+y-low_l-low_r)+loop(l,.5f*(left+right),fb),
                                 -LLFX_BUS_FS,LLFX_BUS_FS);
        }
        // Preserve the original low band even at MIX 100%.
        if(dry!=1.f || wet!=0.f) {
            pcm[0]=pcm24(dry*x+wet*(ensemble*left+low_l));
            pcm[1]=pcm24(dry*y+wet*(ensemble*right+low_r));
        }
        write=(write+1)&MASK;
        if(age<RING)++age;
    }
    s->write=write;s->age=age;s->fb=fb;s->lp=lp;s->hp=hp;s->cut=cut;s->dry=dry;s->wet=wet;s->ensemble=ensemble;
}
