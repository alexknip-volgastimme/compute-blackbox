// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

enum { TIGHT, DRIFT, WIDTH, MIX };
enum { LOW, MID, HIGH, BANDS };
enum {
    TICK = 32, HISTORY = 1280, MIN_DELAY = 288, MAX_DELAY = 1152,
    TAP_FADE = 192, PAN_FADE = 240, RETRIGGER = 40
};

typedef struct {
    uint32_t phase;
    unsigned hold;
    float rate, target, attack;
} Wander;

typedef struct {
    float i, q;
} Quadrature;

typedef struct {
    Quadrature low, mid, high;
} Rotation;

typedef struct {
    float gain, color, body, bend[BANDS];
} Articulation;

typedef struct {
    Wander band[BANDS];
    Rotation rotation, next, step;
    Articulation pending;
    Quadrature low, upper;
    float allpass_i[3], allpass_q[3];
    float gain[4], gain_target[4], gain_step[4];
    float tight, drift, fast, slow;
    float attack_gain, attack_color, body_gain;
    float attack_env, body_env;
    uint32_t random;
    unsigned peak, ticks_since_attack, hold, wait, tick;
    unsigned write, filled, delay, next_delay, fade;
    unsigned pan_key, pan_fade;
    float graph_peak, graph_reference, history_peaks[HISTORY/TICK];
    float history[HISTORY];
} Doubletrack;

_Static_assert(TAP_FADE + 2*TICK < MIN_DELAY, "Finish the tap splice ahead of the attack");
_Static_assert(MAX_DELAY < HISTORY, "Delay history bounds");
_Static_assert(HISTORY%TICK==0, "Whole peak blocks in the delay ring");
_Static_assert(sizeof(Doubletrack)==5620, "DOUBLETRACK LLFX state");

INLINE float knob(uint8_t value)
{
    return (value < 100 ? value : 100)*.01f;
}

// Sine through one quadrant, with exact zero and unity at the endpoints.
INLINE float quarter_sine(float x)
{
    float z=x*x;
    return x*(1.57079633f+z*(-.64596410f+z*(.07969263f-z*.00452486f)));
}

INLINE float sine(uint32_t phase)
{
    uint32_t fold=phase&0x7fffffffu;
    if (fold>0x40000000u) fold=0x80000000u-fold;
    float y=quarter_sine(fold*(1.f/1073741824.f));
    return (phase>>31) ? -y : y;
}

INLINE float random_unit(Doubletrack *s)
{
    uint32_t x=s->random;
    x^=x<<13;
    x^=x>>17;
    x^=x<<5;
    s->random=x;
    return (x>>8)*(1.f/16777216.f);
}

INLINE float bipolar(Doubletrack *s)
{
    return 2.f*random_unit(s)-1.f;
}

INLINE unsigned nominal_delay(float loose)
{
    return 384+(unsigned)(336.f*loose);
}

static __attribute__((noinline)) void pan(Doubletrack *s, const uint8_t *p)
{
    float width=knob(p[WIDTH]), wet=knob(p[MIX]);
    float near=width==0.f ? .70710678f : quarter_sine(.5f+.5f*width);
    float far=width==0.f ? near : quarter_sine(.5f-.5f*width);
    float dry=1.f-wet;
    s->gain_target[0]=dry*near;
    s->gain_target[1]=dry*far;
    s->gain_target[2]=wet*far;
    s->gain_target[3]=wet*near;
    for (unsigned i=0;i<4;++i) {
        if (!s->pan_key) s->gain[i]=s->gain_target[i];
        s->gain_step[i]=(s->gain_target[i]-s->gain[i])*(1.f/PAN_FADE);
    }
    s->pan_fade=s->pan_key ? PAN_FADE : 0;
    s->pan_key=1u+p[WIDTH]+((unsigned)p[MIX]<<8);
}

INLINE unsigned ring_back(unsigned write, unsigned age)
{
    return write>=age ? write-age : write+HISTORY-age;
}

INLINE int clear_splice(const Doubletrack *s, unsigned candidate)
{
    unsigned older=candidate>s->delay ? candidate : s->delay;
    unsigned newer=candidate<s->delay ? candidate : s->delay;
    newer-=TAP_FADE-1;
    if (newer>s->filled) return 1;
    if (older>s->filled) older=s->filled;
    unsigned first=ring_back(s->write,older)/TICK;
    unsigned last=ring_back(s->write,newer)/TICK;
    // Both taps must cover quiet history throughout the splice, including the
    // samples between them that an onset detector may have missed.
    float floor=.006f*s->graph_reference;
    if (floor<64.f) floor=64.f;
    if (floor>4096.f) floor=4096.f;
    for (unsigned i=first;;) {
        if (s->history_peaks[i]>floor) return 0;
        if (i==last) return 1;
        if (++i==HISTORY/TICK) i=0;
    }
}

static __attribute__((noinline)) void onset(Doubletrack *s)
{
    float loose=1.f-s->tight;
    float pace=s->ticks_since_attack<240 ? s->ticks_since_attack*(1.f/240) : 1.f;
    float spread=(16.f+416.f*loose*loose)*(.28f+.72f*pace);
    int delay=(int)nominal_delay(loose)+(int)(spread*bipolar(s));
    if (delay<MIN_DELAY) delay=MIN_DELAY;
    if (delay>MAX_DELAY) delay=MAX_DELAY;
    if ((unsigned)delay!=s->delay && clear_splice(s,(unsigned)delay)) {
        s->next_delay=(unsigned)delay;
        s->fade=TAP_FADE;
    } else {
        s->next_delay=s->delay;
    }
    s->ticks_since_attack=0;

    // Apply the transient and body variation when this pick reaches the tap.
    s->wait=s->next_delay/TICK;
    s->pending.gain=(.045f+.25f*loose)*bipolar(s);
    s->pending.color=(.075f+.22f*loose)*bipolar(s);
    s->pending.body=(.035f+.095f*loose)*bipolar(s);
    for (unsigned k=0;k<BANDS;++k) s->pending.bend[k]=bipolar(s);
}

INLINE Quadrature phasor(Doubletrack *s, unsigned index, float max_hz,
                         float gain, float depth, float coupling, uint32_t carrier)
{
    Wander *w=&s->band[index];
    if (!w->hold) {
        w->target=bipolar(s);
        float duration=random_unit(s);
        w->hold=index==LOW ? 250+(unsigned)(620.f*duration) :
                index==MID ? 70+(unsigned)(180.f*duration) : 45+(unsigned)(115.f*duration);
    }
    --w->hold;
    w->rate+=(index==LOW ? .009f : .039f)*(w->target-w->rate);
    float relative=(int32_t)w->phase*(1.f/4294967296.f);
    float hz=max_hz*(depth*(w->rate+.65f*w->attack*s->attack_env)-coupling*relative);
    w->phase+=(uint32_t)(int32_t)(hz*(4294967296.f*TICK/48000.f));
    uint32_t phase=carrier+w->phase;
    return (Quadrature){gain*sine(phase+0x40000000u),gain*sine(phase)};
}

INLINE Quadrature difference(Quadrature a, Quadrature b)
{
    return (Quadrature){a.i-b.i,a.q-b.q};
}

INLINE void ramp(Quadrature *current, Quadrature *next, Quadrature *step, Quadrature target)
{
    float i=next->i, q=next->q;
    current->i=i;
    current->q=q;
    step->i=(target.i-i)*(1.f/TICK);
    step->q=(target.q-q)*(1.f/TICK);
    next->i=target.i;
    next->q=target.q;
}

static __attribute__((noinline)) void activity(Doubletrack *s, const uint8_t *p)
{
    s->tight+=.0625f*(knob(p[TIGHT])-s->tight);
    float drift=knob(p[DRIFT]);
    float delta=drift-s->drift;
    s->drift=__builtin_fabsf(delta)<.00001f ? drift : s->drift+.0625f*delta;
    if (s->ticks_since_attack<240) ++s->ticks_since_attack;
    float peak=s->peak*(1.f/8388608.f), prior=s->fast;
    s->peak=0;
    if (peak>=prior) {
        s->fast=peak;
        s->hold=17;
    } else if (s->hold) {
        --s->hold;
    } else {
        s->fast+=.068f*(peak-s->fast);
    }
    // A held fast reference and slower envelope reject crossings on held notes.
    if (s->ticks_since_attack>=RETRIGGER && peak>1.12f*prior+.0014f &&
        peak>1.18f*s->slow+.0018f) onset(s);
    s->slow+=(s->fast-s->slow)*(s->fast>s->slow ? .035f : .012f);
    if (s->wait && !--s->wait) {
        s->attack_env=1.f;
        s->body_env=1.f;
        s->attack_gain=s->pending.gain;
        s->attack_color=s->pending.color;
        s->body_gain=s->pending.body;
        for (unsigned k=0;k<BANDS;++k) s->band[k].attack=s->pending.bend[k];
    }
}

static __attribute__((noinline)) void spectrum(Doubletrack *s)
{
    float d=s->drift, depth=d*(.2f+.8f*d);
    // Bound the adjacent bands' phase difference at natural DRIFT to avoid
    // cancellation in their overlap. At full DRIFT each phase can wrap freely.
    // At zero, freeze all phases once the knob ramp settles.
    float relax=d<.02f ? 50.f*d : 1.f;
    float coupling=6.5f*(1.f-d)*(1.f-d)*relax;
    float anchor=d<.12f ? 5.f*(.12f-d)*relax : 0.f;
    float gain=1.f+s->attack_gain*s->attack_env+s->body_gain*s->body_env;
    float tilt=d*(.28f+s->attack_color*s->attack_env);
    Quadrature low=phasor(s,LOW,2.4f,gain,depth,anchor,0);
    uint32_t carrier=s->band[LOW].phase;
    Quadrature mid=phasor(s,MID,12.f,gain*(1.f-.15f*tilt),depth,coupling,carrier);
    carrier+=s->band[MID].phase;
    Quadrature high=phasor(s,HIGH,27.f,gain*(1.f-tilt),depth,coupling,carrier);
    s->attack_env*=.947f;
    s->body_env*=.993f;

    // Collapse the three complementary bands into base, upper and low terms.
    ramp(&s->rotation.low,&s->next.low,&s->step.low,difference(low,mid));
    ramp(&s->rotation.mid,&s->next.mid,&s->step.mid,difference(mid,high));
    ramp(&s->rotation.high,&s->next.high,&s->step.high,high);
}

INLINE float read_tap(const Doubletrack *s, unsigned delay)
{
    return s->filled<delay ? 0.f : s->history[ring_back(s->write,delay)];
}

INLINE float delay_sample(Doubletrack *s, float x)
{
    float y=read_tap(s,s->delay);
    if (s->fade) {
        float t=1.f-s->fade*(1.f/TAP_FADE);
        y+=t*t*(3.f-2.f*t)*(read_tap(s,s->next_delay)-y);
        if (!--s->fade) s->delay=s->next_delay;
    }
    unsigned write=s->write;
    s->history[write]=x;
    float peak=__builtin_fabsf(x);
    if (peak>s->graph_peak) s->graph_peak=peak;
    if ((write&(TICK-1))==TICK-1) {
        s->history_peaks[write/TICK]=s->graph_peak;
        float falling=.992f*s->graph_reference;
        s->graph_reference=s->graph_peak>falling ? s->graph_peak : falling;
        s->graph_peak=0.f;
    }
    if (++s->write==HISTORY) s->write=0;
    if (s->filled<HISTORY) ++s->filled;
    return y;
}

INLINE float allpass(float x, float *memory, float a)
{
    float y=*memory+a*x;
    *memory=x-a*y;
    return y;
}

INLINE float rotate(Quadrature *current, Quadrature step, float i, float q)
{
    current->i+=step.i;
    current->q+=step.q;
    return current->i*i+current->q*q;
}

INLINE float double_sample(Doubletrack *s,float x)
{
    // Interleaved pole frequencies give ~90 degrees of differential phase.
    // The pair is shared across the full-rate 280 Hz and 1.9 kHz splits.
    float i=allpass(x,&s->allpass_i[0],-.99424351f);
    i=allpass(i,&s->allpass_i[1],-.91979922f);
    i=allpass(i,&s->allpass_i[2],-.40006385f);
    float q=allpass(x,&s->allpass_q[0],-.97448696f);
    q=allpass(q,&s->allpass_q[1],-.76726085f);
    q=allpass(q,&s->allpass_q[2],.32003756f);

    s->low.i+=.035988f*(i-s->low.i);
    s->low.q+=.035988f*(q-s->low.q);
    s->upper.i+=.220197f*(i-s->upper.i);
    s->upper.q+=.220197f*(q-s->upper.q);
    return rotate(&s->rotation.high,s->step.high,i,q)
          +rotate(&s->rotation.mid,s->step.mid,s->upper.i,s->upper.q)
          +rotate(&s->rotation.low,s->step.low,s->low.i,s->low.q);
}

static __attribute__((noinline)) void reset(Doubletrack *s, const uint8_t *p)
{
    // A fill count masks stale taps after reset without clearing 5 KiB in IRQ.
    uint8_t *header=(uint8_t *)s;
    for (unsigned i=0;i<__builtin_offsetof(Doubletrack,history);++i) header[i]=0;
    s->random=0x639f314bu;
    s->tight=knob(p[TIGHT]);
    s->drift=knob(p[DRIFT]);
    s->delay=nominal_delay(1.f-s->tight);
    s->ticks_since_attack=240;
    spectrum(s);
    s->tick=TICK;
}

INLINE unsigned raw_peak(const int32_t *raw, unsigned frames, unsigned peak)
{
    if (!raw) return peak;
    for (unsigned i=0;i<frames;++i) {
        int32_t l=llfx_raw_input_sample(raw,i,0), r=llfx_raw_input_sample(raw,i,1);
        unsigned a=l<0 ? -l : l, b=r<0 ? -r : r;
        unsigned level=a>b ? a : b;
        if (level>peak) peak=level;
    }
    return peak;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Doubletrack *s=state;
    if (p[LLFX_RESET] || !s->random) reset(s,p);
    if (s->pan_key!=1u+p[WIDTH]+((unsigned)p[MIX]<<8)) pan(s,p);
    const int32_t *raw=llfx_raw_input(p);
    while (frames) {
        if (!s->tick) {
            activity(s,p);
            spectrum(s);
            s->tick=TICK;
        }
        unsigned count=frames<s->tick ? frames : s->tick;
        s->peak=raw_peak(raw,count,s->peak);
        if (raw) raw+=2*count;
        s->tick-=count;
        frames-=count;
        for (unsigned i=0;i<count;++i,pcm+=2) {
            float direct=.5f*((float)pcm[0]+(float)pcm[1]);
            float wet=double_sample(s,delay_sample(s,direct));
            if (s->pan_fade) {
                --s->pan_fade;
                for (unsigned k=0;k<4;++k)
                    s->gain[k]=s->pan_fade ? s->gain[k]+s->gain_step[k] : s->gain_target[k];
            }
            pcm[0]=pcm24(s->gain[0]*direct+s->gain[2]*wet);
            pcm[1]=pcm24(s->gain[1]*direct+s->gain[3]*wet);
        }
    }
}
