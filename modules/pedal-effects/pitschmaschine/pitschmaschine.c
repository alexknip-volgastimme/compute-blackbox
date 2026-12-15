// SPDX-License-Identifier: GPL-3.0-or-later
#include "../pitch-grains.h"
#include "attack.h"

enum { STATIC, ALTERNATE, SEQUENCE, RANDOM };
enum { FORWARD, REVERSE, PENDULUM, SHUFFLE };

typedef struct {
    float value, target, step;
    unsigned left;
} Ramp;

// A momentary release invalidates the feedback history in constant time.
// During refill, an interpolated head can straddle the last valid sample.
INLINE float refilling_read(const History *h,unsigned w,float delay,unsigned valid)
{
    unsigned n=(unsigned)delay;
    if (n>=valid) return 0.f;
    if (n+1==valid) return h->ring[(w-n)&MASK]*(1.f-(delay-n));
    return pitch_read(h,w,delay);
}

#include "classic.h"

typedef struct {
    uint8_t playhead;
    History history;
    Classic classic;
    unsigned algorithm;
    Grain grain;
    float feedback, last_wet[2], remaining, period;
    unsigned stale;
    unsigned write, valid, position, descending, mode, started;
    uint32_t rng;
    unsigned speed_key;
    float free_period, ratio, pitch;
    Ramp interval, gliss, gate, shifted;
    uint8_t presses, retrig, cancel;
} Machine;
_Static_assert(sizeof(Machine)<=18568, "state budget");

INLINE void ramp_to(Ramp *r,float target,unsigned samples)
{
    if (r->target==target && (samples || !r->left)) return;
    r->target=target;
    r->left=samples;
    if (samples) r->step=(target-r->value)/samples;
    else r->value=target;
}

INLINE float tick(Ramp *r)
{
    if (r->left) {
        if (--r->left) r->value+=r->step;
        else r->value=r->target;
    }
    return r->value;
}

INLINE unsigned draw(Machine *s,unsigned count)
{
    s->rng=1664525u*s->rng+1013904223u;
    return ((s->rng>>16)*count)>>16;
}

INLINE void advance(Machine *s,unsigned mode,unsigned dir,unsigned steps,int restart)
{
    if (restart) {
        s->position=mode==SEQUENCE && dir==REVERSE ? steps-1 : 0;
        s->descending=0;
        s->remaining=s->period;
    } else if (mode==ALTERNATE) s->position^=1;
    else if (mode==SEQUENCE) {
        if (dir==SHUFFLE) s->position=draw(s,steps);
        else if (dir==REVERSE) s->position=s->position ? s->position-1 : steps-1;
        else if (dir==PENDULUM) {
            if (s->position+1>=steps) s->descending=1;
            if (!s->position) s->descending=0;
            s->position+=s->descending ? -1 : 1;
        } else if (++s->position>=steps) s->position=0;
    }
    if (mode==RANDOM) s->position=draw(s,65536);
}

void llfx_process(void *state,const uint8_t *p,int32_t *audio,unsigned frames)
{
    Machine *s=state;
    const uint8_t *v=p+LLFX_SEQUENCE_VALUES;
    const int8_t (*patterns)[16];
    __builtin_memcpy(&patterns,p+LLFX_SEQUENCE_PATTERNS,sizeof patterns);
    unsigned mode=llfx_bits(v,0,2), rate=llfx_bits(v,14,8);
    int a=(int)llfx_bits(v,2,6)-24, b=(int)llfx_bits(v,8,6)-24;
    unsigned momentary=llfx_bits(v,29,2), glide=48*llfx_bits(v,32,9);
    float feedback=.0095f*llfx_bits(v,41,7);
    float dry=.01f*llfx_bits(v,48,7), wet=.01f*llfx_bits(v,55,7);
    unsigned pattern=llfx_bits(v,62,3), dir=llfx_bits(v,65,2), steps=llfx_bits(v,67,5);
    unsigned presses=llfx_foot_presses(p,LLFX_FOOT_UP), held=llfx_foot_held(p,LLFX_FOOT_UP);
    unsigned cancel=p[LLFX_HOLD_CANCEL], retrig=p[LLFX_RETRIG_SEQ];
    unsigned retrig_mode=llfx_bits(v,27,2);
    int attack_on=mode!=STATIC && retrig_mode==1;
    int first=!s->started;
    // The host may deliver a press between admission and the first audio block.
    int pressed=presses!=s->presses && cancel==s->cancel && (uint8_t)(presses-s->presses)<128;
    int restart=first || s->mode!=mode || (pressed && llfx_bits(v,31,1));
    unsigned event=retrig_mode && retrig!=s->retrig ? llfx_retrig_offset(p,frames) : frames;
    s->started=1; s->mode=mode; s->presses=presses; s->cancel=cancel; s->retrig=retrig;
    if (s->speed_key!=rate+1) {
        // Preserve the timing of all v1 preset values (0..100).
        s->free_period=rate>100 ? 3000.f*exp2_control((rate-100)*(-3.f/27.f)) :
                                  192000.f*exp2_control((rate ? rate-1 : 0)*(-6.f/99.f));
        s->speed_key=rate+1;
    }
    float period=rate ? s->free_period : llfx_sync_frames(p,s->free_period);
    if (period!=s->period) {
        if (s->period) s->remaining*=period/s->period;
        s->period=period;
    }
    if (s->position>=steps && mode==SEQUENCE) s->position=steps-1;
    unsigned algorithm=llfx_bits(v,187,1);
    int switched=s->algorithm!=algorithm;
    unsigned gliss_time=llfx_bits(v,78,13);
    unsigned fall=llfx_bits(v,188,4);
    if (!held && fall) {
        if (fall<=6) gliss_time=fall==1 ? 0 : 10u<<(fall-2);
        else if (fall<=8) gliss_time=250+100*(fall-7);
        else if (fall<15) gliss_time=((fall&1) ? 500u : 750u)<<((fall-9)/2);
        else gliss_time=5000;
    }
    if (mode!=STATIC || momentary!=2) gliss_time=0;
    int gliss_pitch=(int)llfx_bits(v,72,6)-24;
    ramp_to(&s->gliss,mode==STATIC && momentary==2 && held ? gliss_pitch : 0,48*gliss_time);
    int enabled=momentary!=1 || held;
    if (switched || (!enabled && s->gate.target)) {
        s->algorithm=algorithm;
        if (algorithm) {
            Classic *c=&s->classic;
            yin_reset(&c->tracker);
            c->phase=c->period=c->offset[0]=c->offset[1]=0.f;
        }
        s->valid=0;
        s->stale=1;
        s->grain.step=s->grain.pending=0;
        s->grain.phase=s->grain.offset[0]=s->grain.offset[1]=0.f;
        s->shifted=(Ramp){0};
        s->feedback=0;
    }
    ramp_to(&s->gate,enabled,first ? 0 : 64);
    for (unsigned i=0;i<frames;++i) {
        int attack=attack_on && llfx_input_attack(p,i);
        if ((i==0 && restart) || i==event || attack) advance(s,mode,dir,steps,1);
        else if (mode!=STATIC && s->remaining<=0.f) {
            s->remaining+=period;
            advance(s,mode,dir,steps,0);
        }
        if (mode!=STATIC) s->remaining-=1.f;
        int target=a;
        if (mode==ALTERNATE && s->position) target=b;
        else if (mode==SEQUENCE) target=pattern<4 ? patterns[pattern][s->position] :
            (int)llfx_bits(v,91+6*s->position,6)-24;
        else if (mode==RANDOM) {
            int lo=a<b ? a : b, hi=a<b ? b : a;
            target=lo+(int)((s->position*(unsigned)(hi-lo+1))>>16);
        }
        ramp_to(&s->interval,target,first && !i ? 0 : glide);
        float pitch=tick(&s->interval)+tick(&s->gliss);
        if (algorithm) pitch=pitch>24.f ? 24.f : pitch< -24.f ? -24.f : pitch;
        float gate=tick(&s->gate);
        if (!enabled) {
            // Fade from the last wet sample. The history is already invalid,
            // even if another press arrives before the 64-frame fade finishes.
            if (gate) for (unsigned ch=0;ch<2;++ch) {
                int32_t *out=audio+2*i+ch;
                *out=pcm24(*out+gate*(s->last_wet[ch]-*out));
            }
            continue;
        }
        if (s->pitch!=pitch || !s->ratio) {
            s->ratio=exp2_control(pitch*(1.f/12.f));
            s->pitch=pitch;
        }
        unsigned w=s->write;
        // The shifted voice and its feedback share a single mono history.
        // Keep clipping per input channel before summing, as in CLASSIC.
        float fb=feedback*s->feedback;
        float unison=.5f*(pcm24(audio[2*i]+fb)+pcm24(audio[2*i+1]+fb));
        if (s->valid<RING && ++s->valid==RING) s->stale=0;
        ramp_to(&s->shifted,pitch!=0.f,first && !i ? 0 : 64);
        float blend=tick(&s->shifted);
        float input=unison*(1.f/8388608.f);
        History *h=&s->history;
        h->ring[w]=input;
        if (w<WINDOW) h->ring[RING+w]=input;
        float y=unison;
        if (algorithm) {
            float mono=classic_voice(&s->classic,h,w,input,s->ratio,
                                     blend,s->valid,s->stale)*8388608.f;
            y=unison+blend*(mono-unison);
            s->grain.step=s->grain.pending=0;
        } else if (blend) {
            PitchHeads heads=pitch_heads(&s->grain,s->stale ? 0 : h,w,POLY_PITCH_WIDTH,
                                        (1.f-s->ratio)*POLY_PITCH_INV_WIDTH);
            float a,b;
            if (s->stale) {
                a=refilling_read(h,w,heads.first,s->valid);
                b=refilling_read(h,w,heads.second,s->valid);
            } else {
                a=pitch_read(h,w,heads.first);
                b=pitch_read(h,w,heads.second);
            }
            float grain=(a*heads.gain+b*(1.f-heads.gain))*8388608.f;
            y=blend==1.f ? grain : y+blend*(grain-y);
        } else {
            s->grain.step=s->grain.pending=0;
        }
        s->feedback=y;
        float processed=wet*y;
        for (unsigned ch=0;ch<2;++ch) {
            int32_t *out=audio+2*i+ch;
            float input=*out;
            s->last_wet[ch]=dry*input+processed;
            // Once engaged, avoid subtracting the original dry sample from
            // the mixed result: stereo cancellation rounding must not leak
            // different L/R values into the centered wet-only voice.
            *out=pcm24(gate==1.f ? s->last_wet[ch] : input+gate*(s->last_wet[ch]-input));
        }
        s->write=(s->write+1)&MASK;
    }
    llfx_sequence_playhead(s, mode==SEQUENCE ? s->position+1 : 0);
}
