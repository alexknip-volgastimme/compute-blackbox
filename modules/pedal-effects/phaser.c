// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

// 48 kHz, one-multiply first-order all-pass lattice. Coefficients are
// interpolated between 3 kHz control ticks, independent of DMA slice size.
enum { STAGES_MAX=24, TICK=16 };
typedef struct {
    float z[STAGES_MAX], feedback, dc, low, a, delta;
} PhaserChannel;
typedef struct {
    PhaserChannel ch[2];
    float phase, drift_phase, rate_hz, center, depth, feedback;
    float dry, wet, offset, drift;
    uint32_t key[3];
    unsigned stages, channels, wave, tick;
} Phaser;
_Static_assert(sizeof(Phaser)==300, "manifest state size");

// All phase increments and stereo offsets are non-negative.
INLINE float cycle(float p) { return p>=1.f ? p-1.f : p; }

INLINE float ap(float *z,float x,float a)
{
    float old=*z, t=a*(old-x);
    *z=x+t;
    return old+t;
}

// Approximation of tan(pi/4 - pi*hz/48000) over 0..11000 Hz.
// Max absolute error < .00031; exact DC intercept. No libm or divide.
INLINE float coefficient(float hz)
{
    float x=hz*(1.f/11000.f);
    return 1.f+x*(-1.43945330f+x*(1.02218218f+x*(-.87950116f+
               x*(.50848744f-x*.14647968f))));
}

INLINE float target(const Phaser *s,float phase)
{
    float u;
    if(s->wave==0) u=phase<.5f ? 2.f*phase : 2.f-2.f*phase;
    else if(s->wave==1) u=.5f+.5f*lfo_sin(phase);
    else if(s->wave==2) u=phase; // rising saw
    else u=1.f-phase; // falling saw
    // Saw resets use the same 16-sample coefficient ramp as the other waves.
    // Quadratic JFET-inspired sweep. CENTER is the frequency at u=.5.
    return coefficient(s->center*(1.f+s->depth*(3.52f*u*u-.88f)));
}

INLINE void reset_channel(PhaserChannel *c)
{
    for(unsigned k=0;k<STAGES_MAX;++k) c->z[k]=0.f;
    c->feedback=c->dc=c->low=0.f;
}

INLINE unsigned bounded(unsigned x,unsigned hi) { return x>hi ? hi : x; }

INLINE void configure(Phaser *s,const uint8_t *p)
{
    uint32_t a=llfx_clock_word(p,0),b=llfx_clock_word(p,4),c=llfx_clock_word(p,8);
    if(s->stages && s->key[0]==a && s->key[1]==b && s->key[2]==c) return;
    unsigned first=!s->stages, stages=bounded(p[2],24)&~1u;
    if(stages<4) stages=4;
    unsigned channels=1u+(p[8]&1u);
    unsigned structural=first || stages!=s->stages || channels!=s->channels;
    int amount=(int)p[3]-100;
    if(amount<-86) amount=-86;
    if(amount>86) amount=86;
    float feedback=amount*.0112f;
    if(structural) {
        reset_channel(&s->ch[0]);
        reset_channel(&s->ch[1]);
    } else if(!feedback || !s->feedback) {
        s->ch[0].feedback=s->ch[0].dc=s->ch[0].low=0.f;
        s->ch[1].feedback=s->ch[1].dc=s->ch[1].low=0.f;
    }
    s->key[0]=a; s->key[1]=b; s->key[2]=c;
    s->stages=stages; s->channels=channels;
    s->rate_hz=.02f*exp2_control(bounded(p[0],100)*.105507468f);
    s->depth=bounded(p[1],100)*.01f;
    unsigned center=p[4]|((unsigned)p[5]<<8);
    s->center=(float)(center<60 ? 60 : bounded(center,3000));
    s->feedback=feedback;
    float gain=exp2_control(((int)bounded(p[11],24)-12)*.166096405f);
    float mix=bounded(p[6],100)*.01f;
    s->dry=gain*(1.f-mix); s->wet=gain*mix;
    s->wave=p[7]&3u;
    s->offset=bounded(p[9],180)*(1.f/360.f);
    s->drift=bounded(p[10],10)*.01f;
    if(!s->drift) s->drift_phase=0.f;
    if(structural) {
        s->tick=0;
        s->ch[0].a=target(s,s->phase);
        if(channels==2)
            s->ch[1].a=target(s,cycle(cycle(s->phase+s->offset)+s->drift_phase));
    }
}

// Band-limit the feedback to prevent runaway DC/Nyquist modes. A cheap
// piecewise soft knee only engages at large levels; the final bound is
// independent of stage count, feedback polarity and graph headroom.
INLINE float feedback_sample(float x,float *dc,float *low,float gain)
{
    *dc+=.003f*(x-*dc);
    *low+=.65f*((x-*dc)-*low);
    float y=*low;
    const float knee=.5f*LLFX_FS, bound=.75f*LLFX_FS;
    if(y>knee) {
        y=knee+.125f*(y-knee);
        if(y>bound) y=bound;
    } else if(y<-knee) {
        y=-knee+.125f*(y+knee);
        if(y<-bound) y=-bound;
    }
    return gain*y;
}

INLINE void next_tick(Phaser *s,float inc)
{
    s->phase=cycle(s->phase+inc);
    s->ch[0].delta=(target(s,s->phase)-s->ch[0].a)*(1.f/TICK);
    if(s->channels==2) {
        s->drift_phase=cycle(s->drift_phase+inc*s->drift);
        float right=cycle(s->phase+s->offset);
        right=cycle(right+s->drift_phase);
        s->ch[1].delta=(target(s,right)-s->ch[1].a)*(1.f/TICK);
    }
    s->tick=TICK;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Phaser *s=state;
    if(p[LLFX_RESET]) {
        s->stages=0; s->phase=s->drift_phase=0.f;
    }
    configure(s,p);
    float hz=p[12] ? llfx_tempo_hz(llfx_master_bpm(p),llfx_bits(p,104,5)) : s->rate_hz;
    if(hz>60.f) hz=60.f;
    float inc=hz*(TICK/48000.f);
    unsigned channels=s->channels, stages=s->stages;
    float dry=s->dry, wet=s->wet, gain=s->feedback;
    while(frames) {
        if(!s->tick) next_tick(s,inc);
        unsigned count=frames<s->tick ? frames : s->tick;
        for(unsigned ch=0;ch<channels;++ch) {
            PhaserChannel *c=&s->ch[ch];
            float a=c->a,delta=c->delta,fb=c->feedback,dc=c->dc,low=c->low;
            float *z=c->z;
            int32_t *io=pcm+ch;
            for(unsigned i=0;i<count;++i,io+=2) {
                a+=delta;
                float x=channels==1 ? (float)llfx_mono(io) : (float)*io;
                x=ap(z,x,a);
                x=ap(z+1,x+fb,a);
                x=ap(z+2,x,a);
                x=ap(z+3,x,a);
                for(unsigned k=4;k<stages;k+=2) {
                    x=ap(z+k,x,a);
                    x=ap(z+k+1,x,a);
                }
                if(gain!=0.f) fb=feedback_sample(x,&dc,&low,gain);
                // Mono shares wet, never collapses the dry stereo signal.
                if(dry!=1.f || wet!=0.f) {
                    float w=wet*x;
                    *io=pcm24(dry*(float)*io+w);
                    if(channels==1) io[1]=pcm24(dry*(float)io[1]+w);
                }
            }
            c->a=a; c->feedback=fb; c->dc=dc; c->low=low;
        }
        pcm+=2*count; frames-=count; s->tick-=count;
    }
}
