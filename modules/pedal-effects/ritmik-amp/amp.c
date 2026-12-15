// SPDX-License-Identifier: GPL-3.0-only
// One mono instance on the synchronous LLFX entry at native 48 kHz.
#include "llfx.h"
#define INLINE static inline __attribute__((always_inline))

_Static_assert(LLFX_SAMPLE_RATE == 48000, "filter tuning requires 48 kHz");
enum { CHANNEL, GAIN, BASS, MID, TREBLE, PRESENCE, VOLUME, LOW_CUT, MODE,
       BOOST, MASTER, RESONANCE, CONTROLS };
enum { CLEAN, BREAKUP, CRUNCH, LEAD, ULTRA };
enum { AMP, PREAMP, STOMP };

// The optional host reference integrates the same circuit at a higher rate.
// This code is omitted from the native LLFX image.
#ifndef RITMIK_RATE_FACTOR
#define RITMIK_RATE_FACTOR 1
#endif
#if RITMIK_RATE_FACTOR != 1
#include <math.h>
#endif
INLINE float sample_pole(float pole)
{
#if RITMIK_RATE_FACTOR != 1
    return 1.f-powf(1.f-pole,1.f/RITMIK_RATE_FACTOR);
#else
    return pole;
#endif
}

INLINE float lp(float x, float coeff, float *z)
{
    *z += coeff*(x-*z);
    return *z;
}

#include "curve.h"
#include "tone.h"
#include "preamp.h"
#include "power.h"

// Two polyphase IIR arms from the existing COMPUTE halfband design.
// Direct terms in each arm keep the first frame causal with no queued sample.
typedef struct { float z[6]; } Halfband;
INLINE float allpass(float x, float k, float *z)
{
    float y=k*x+*z;
    *z=x-k*y;
    return y;
}

INLINE float even(Halfband *s, float x)
{
    x=allpass(x,.062889286f,&s->z[0]);
    x=allpass(x,.424695820f,&s->z[1]);
    return allpass(x,.782113520f,&s->z[2]);
}

INLINE float odd(Halfband *s, float x)
{
    x=allpass(x,.224015205f,&s->z[3]);
    x=allpass(x,.616864442f,&s->z[4]);
    return allpass(x,.927573355f,&s->z[5]);
}

typedef struct {
    ToneMemory tone;
    BellMemory boost;
    PreampMemory preamp;
    PowerMemory power;
    Halfband up, down;
    float input_lp, presence_lp, output_dc;
} Lane;

typedef struct {
    Lane lane;
    Preamp preamp;
    Power power;
    Stack stack;
    float mid, cut, presence, level, fade, boost_level, boost_target;
    uint8_t knob[CONTROLS];
    unsigned ready, tick;
} Amp;
_Static_assert(sizeof(Amp)==648, "match module.json state_bytes");

static __attribute__((noinline)) void configure_tone(Amp *s)
{
    const uint8_t *p=s->knob;
    float bass=p[BASS]*.01f, mid=p[MID]*.01f, treble=p[TREBLE]*.01f;
    if (p[MODE] == STOMP) {
        configure_bax(&s->stack.bax,bass,treble);
        s->mid=1.25f*((.5f+1.5f*mid)/(2.f-1.5f*mid)-1.f);
    } else configure_passive(&s->stack.passive,p[CHANNEL],bass,mid,treble);
}

INLINE float tone(const Amp *s, ToneMemory *memory, float x)
{
    if (s->knob[MODE] == STOMP) return stomp_sample(&s->stack.bax,memory,x,s->mid);
    return s->preamp.makeup*passive_sample(&s->stack.passive,memory,x);
}

INLINE float boost_sample(BellMemory *s, float x, float amount)
{
    const float g=BOOST_G, damping=1.25f, h=1.f/(1.f+g*(g+damping));
    if (amount == 0.f) return x;
    float band=bell_band(s,x,g,h);
    // +3 dB broadband and +6 dB above that at the bell center.
    return (x+1.244078f*amount*band)*(1.f+.412538f*amount);
}

INLINE float sample(Amp *s, float x)
{
    Lane *ch=&s->lane;
    const Preamp *k=&s->preamp;
    unsigned mode=s->knob[MODE];
    x -= lp(x,s->cut,&ch->input_lp);
    if (s->boost_level != s->boost_target) {
        float diff=s->boost_target-s->boost_level;
        const float step=.0025f/RITMIK_RATE_FACTOR;
        if (diff > step) s->boost_level+=step;
        else if (diff < -step) s->boost_level-=step;
        else {
            s->boost_level=s->boost_target;
            if (s->boost_level == 0.f) ch->boost.z1=ch->boost.z2=0.f;
        }
    }
    x=boost_sample(&ch->boost,x,s->boost_level);

    float supply=1.f-k->sag_depth*ch->preamp.supply;
    unsigned last=k->stages-1, i=0;
#ifndef RITMIK_REFERENCE
    if (k->double_rate) {
        float a=even(&ch->up,x), b=odd(&ch->up,x);
        for (; i<k->double_rate; ++i) {
            a=triode_sample(&k->stage[i],&ch->preamp.stage[i],a,supply);
            b=triode_sample(&k->stage[i],&ch->preamp.stage[i],b,supply);
        }
        x=.5f*(even(&ch->down,b)+odd(&ch->down,a));
    }
#endif
    for (; i<last; ++i) {
        x=triode_sample(&k->stage[i],&ch->preamp.stage[i],x,supply);
        if (i+1 == k->stack_after) x=tone(s,&ch->tone,x);
    }
    // The 5150 V5A driver returns AC from its plate to the grid network.
    if (k->local_feedback != 0.f) {
        x=triode_sample(&k->stage[last],&ch->preamp.stage[last],x+k->local_feedback*ch->preamp.stack_driver,supply);
        ch->preamp.stack_driver=x;
    } else x=triode_sample(&k->stage[last],&ch->preamp.stage[last],x,supply);
    // Keep the module's output polarity independent of the plate count.
    if (k->stages & 1u) x=-x;
    float load=2.f*__builtin_fabsf(x);
    lp(load,load > ch->preamp.supply ? sample_pole(.0035f) : sample_pole(.00055f),&ch->preamp.supply);
    if (k->stack_after == k->stages) x=tone(s,&ch->tone,x);

    if (mode == AMP) x=power_sample(&s->power,&ch->power,x);
    else {
        x += s->presence*(x-lp(x,sample_pole(.43f),&ch->presence_lp));
        x *= mode == PREAMP ? k->line_level : k->stomp_level;
    }
    return x-lp(x,sample_pole(.00132f),&ch->output_dc);
}

INLINE void clear_lane(Amp *s)
{
    // Histories are separate from parameters. Clear on the muted sample.
    volatile unsigned char *bytes=(volatile unsigned char *)&s->lane;
    for (unsigned i=0; i<sizeof s->lane; ++i) bytes[i]=0;
    for (unsigned i=0; i<s->preamp.stages; ++i)
        s->lane.preamp.stage[i].previous=s->preamp.stage[i].bias;
    if (s->knob[MODE] == AMP) s->lane.power.push=s->lane.power.pull=s->power.bias;
}

static __attribute__((noinline)) void control_tick(Amp *s, const uint8_t *p)
{
    unsigned fresh=!s->ready;
    unsigned changed=0;
    unsigned switched=!fresh && s->fade == 0.f && (s->knob[CHANNEL]!=p[CHANNEL] || s->knob[MODE]!=p[MODE]);
    if (fresh || switched) {
        s->knob[CHANNEL]=p[CHANNEL];
        s->knob[MODE]=p[MODE];
    }
    for (unsigned i=GAIN; i<CONTROLS; ++i) {
        if (i == MODE) continue;
        int diff=(int)p[i]-s->knob[i];
        if (diff) {
            int step=i == LOW_CUT ? 6 : 2;
            if (!fresh && i != BOOST) {
                if (diff > step) diff=step;
                if (diff < -step) diff= -step;
            }
            s->knob[i]+=diff;
            changed |= 1u<<i;
        }
    }
    if (fresh || switched) configure_preamp(&s->preamp,s->knob[CHANNEL]);
    if (fresh || switched || (changed & (1u<<GAIN))) {
        float gain=s->knob[GAIN]*.01f;
        Preamp *k=&s->preamp;
        k->stage[k->gain_stage].gain=k->gain_base+k->gain_range*(gain*gain);
    }
    if (fresh || switched || (changed & ((1u<<BASS)|(1u<<MID)|(1u<<TREBLE)))) configure_tone(s);
    if (s->knob[MODE] == AMP && (fresh || switched || (changed & ((1u<<MASTER)|(1u<<PRESENCE)|(1u<<RESONANCE)))))
        configure_power(&s->power,s->knob[CHANNEL],s->knob[MASTER]*.01f,s->knob[PRESENCE]*.01f,s->knob[RESONANCE]*.01f);
    if (fresh || changed & (1u<<LOW_CUT)) {
        float omega=s->knob[LOW_CUT]*(6.2831853f/48000.f);
        s->cut=sample_pole(omega/(1.f+.5f*omega));
    }
    if (fresh || changed & (1u<<BOOST)) s->boost_target=s->knob[BOOST]*.01f;
    if (fresh || switched || changed & (1u<<PRESENCE)) s->presence=((int)s->knob[PRESENCE]-50)*.017f;
    if (fresh || switched || changed & (1u<<VOLUME)) {
        float level=s->knob[VOLUME]*.01f;
        unsigned model=s->knob[CHANNEL];
        s->level=level*(model==CLEAN ? 1.7f-.7f*level : level);
        if (s->knob[MODE] == AMP) {
            // Leave room for the speaker response and for the pedal's Master.
            float trim=model==CLEAN ? .43f : model==BREAKUP ? .36f :
                       model==CRUNCH ? .33f : model==LEAD ? .245f : .31f;
            s->level*=trim;
        }
    }
    if (fresh) {
        s->boost_level=s->boost_target;
        s->fade=1.f;
        s->ready=1;
    }
    if (fresh || switched) clear_lane(s);
}

void llfx_process(void *memory, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Amp *s=memory;
    while (frames) {
        if (s->tick == 0) {
            control_tick(s,p);
            s->tick=8;
        }
        unsigned run=frames < s->tick ? frames : s->tick;
        frames-=run;
        s->tick-=run;
        unsigned switching=s->knob[CHANNEL]!=p[CHANNEL] || s->knob[MODE]!=p[MODE];
        float step=(switching ? -1.f : 1.f)/(64.f*RITMIK_RATE_FACTOR);
        for (; run; --run,pcm+=2) {
            float fade=s->fade+step;
            s->fade=fade < 0.f ? 0.f : fade > 1.f ? 1.f : fade;
            float x=llfx_mono(pcm)*(1.f/8388608.f);
            float out=sample(s,x)*(s->level*s->fade*8388608.f);
            pcm[0]=pcm[1]=llfx_audio_sample(out);
        }
    }
}
