// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

enum { ATTACK, DECAY, SENS, ENV, MODE, CUTOFF, RES };
enum { CLOSED, RISING, FALLING, RESTART, CLOSING };
enum {
    TICK = 16,
    PEAK_HOLD = 51,  // 17 ms covers a full rectified period of low B.
    COOLDOWN = 96,  // 32 ms excludes the initial transient and low-B ripple.
    RESTART_TICKS = 6,
    MODE_FADE = 64
};

typedef struct { float a1, a2, a3; } LowPass;

typedef struct {
    Filter left, right;
    LowPass filter, filter_step;
    float envelope, next_envelope, envelope_step, restart_level;
    float fast, slow, floor, sensitivity;
    float attack_rate, decay_rate, follow_open, follow_close;
    float cycle_open, cycle_close;
    float span, damping, tuned_envelope;
    unsigned key, filter_key, peak;
    uint16_t attack_ticks, decay_ticks, cycle_attack, cycle_decay, elapsed;
    uint8_t frames, hold, cooldown, armed, stage, ready, filter_ready, blend;
} EnvShaper;
_Static_assert(sizeof(EnvShaper) == 140, "ENV SHAPER private state");

INLINE unsigned cap(unsigned x, unsigned high) { return x < high ? x : high; }
INLINE float unit(float x) { return x <= 0.f ? 0.f : x < 1.f ? x : 1.f; }

static __attribute__((noinline)) float shaper_exp2(float x)
{
    return exp2_control(x);
}

INLINE float sweep(unsigned position, unsigned split, float low, float high,
                   float low_step, float high_step)
{
    float octave=position < split ? position*low_step : (position-split)*high_step;
    return shaper_exp2(octave)*(position < split ? low : high);
}

INLINE unsigned attack_ms(unsigned position)
{
    if (position <= 10) return position;
    return (unsigned)(sweep(position-10,14,10.f,80.f,.214285714f,.193494008f)+.5f);
}

INLINE unsigned decay_ms(unsigned position)
{
    return (unsigned)(sweep(position,27,5.f,300.f,.218773725f,.193280652f)+.5f);
}

INLINE float cutoff_span(unsigned position)
{
    return position < 49 ? position*.139056759f
                         : 6.81378119f+(position-49)*.143466873f;
}

INLINE void controls(EnvShaper *s, const uint8_t *p)
{
    uint32_t key;
    __builtin_memcpy(&key,p,sizeof(key));
    if (s->ready && key==s->key) return;
    if (!s->ready || p[ATTACK]!=(s->key&255)) {
        unsigned ticks=3*attack_ms(cap(p[ATTACK],48));
        // At 0 ms the first sample starts opening. One tick avoids a step.
        s->attack_ticks=ticks ? ticks : 1;
        s->attack_rate=1.f/s->attack_ticks;
        s->follow_open=ticks ? 1.f-shaper_exp2(-4.32192809f*s->attack_rate) : 1.f;
    }
    if (!s->ready || p[DECAY]!=((s->key>>8)&255)) {
        s->decay_ticks=3*decay_ms(cap(p[DECAY],48));
        s->decay_rate=1.f/s->decay_ticks;
        s->follow_close=1.f-shaper_exp2(-4.32192809f*s->decay_rate);
    }
    if (!s->ready || p[SENS]!=((s->key>>16)&255)) {
        float gain=shaper_exp2(cap(p[SENS],100)*.06f);
        s->floor=131072.f/gain;
        s->sensitivity=gain*(1.f/(15.f*131072.f));
    }
    if (!s->ready || p[ENV]!=(s->key>>24)) {
        s->stage=CLOSED;
        // A live FOLLOW-to-AD edit closes smoothly without firing an onset.
        if (s->ready && p[ENV] && s->envelope>0.f) {
            s->stage=CLOSING;
            s->restart_level=s->envelope;
        }
        s->elapsed=0;
        s->slow=s->fast;
        s->armed=1;
    }
    s->key=key;
}

INLINE float envelope_tick(EnvShaper *s, unsigned ad)
{
    float peak=s->peak, prior=s->fast;
    s->peak=0.f;
    if (peak>=prior) {
        s->fast=peak;
        s->hold=PEAK_HOLD;
    } else if (s->hold) {
        --s->hold;
    } else {
        s->fast+=.032f*(peak-s->fast);
    }

    if (!ad) {
        float target=unit((s->fast-s->floor)*s->sensitivity);
        float envelope=s->next_envelope;
        float delta=target-envelope;
        if (__builtin_fabsf(delta)<.00001f) return target;
        return unit(envelope+delta*(delta>0.f ? s->follow_open : s->follow_close));
    }

    // Fast/slow onset and rearm hysteresis follow the SDK/POLY24 detector
    // pattern. The held reference stops bass zero crossings from rearming.
    if (s->cooldown) --s->cooldown;
    if (prior<1.08f*s->slow+.35f*s->floor) s->armed=1;
    if (!s->cooldown && s->armed && peak>1.04f*prior+.45f*s->floor &&
        peak>1.12f*s->slow+s->floor) {
        s->cooldown=COOLDOWN;
        s->armed=0;
        s->elapsed=0;
        s->restart_level=s->envelope;
        s->stage=s->envelope>0.f ? RESTART : RISING;
        s->cycle_attack=s->attack_ticks;
        s->cycle_decay=s->decay_ticks;
        s->cycle_open=s->attack_rate;
        s->cycle_close=s->decay_rate;
    }
    s->slow+=(s->fast-s->slow)*(s->fast>s->slow ? .025f : .0075f);

    if (s->stage==RISING) {
        if (++s->elapsed>=s->cycle_attack) {
            s->stage=FALLING;
            s->elapsed=0;
            return 1.f;
        }
        float x=s->elapsed*s->cycle_open;
        return x*x*(3.f-2.f*x);
    }
    if (s->stage==FALLING) {
        if (++s->elapsed>=s->cycle_decay) {
            s->stage=CLOSED;
            return 0.f;
        }
        float x=1.f-s->elapsed*s->cycle_close;
        return x*x*(2.f-x);
    }
    if (s->stage==RESTART || s->stage==CLOSING) {
        if (++s->elapsed>=RESTART_TICKS) {
            s->stage=s->stage==RESTART ? RISING : CLOSED;
            s->elapsed=0;
            return 0.f;
        }
        float x=1.f-s->elapsed*(1.f/RESTART_TICKS);
        return s->restart_level*x*x*(3.f-2.f*x);
    }
    return 0.f;
}

INLINE LowPass lowpass(float envelope, float span, float damping)
{
    float x=(40.f*3.14159265359f/48000.f)*shaper_exp2(envelope*span);
    float z=x*x;
    // Padé prewarp of tan(x), accurate through x=pi*20000/48000.
    float g=x*(945.f+z*(-105.f+z))/(945.f+z*(-420.f+15.f*z));
    float a1=1.f/(1.f+g*(g+damping));
    float a2=g*a1;
    return (LowPass){a1,a2,g*a2};
}

static __attribute__((noinline)) void tune(EnvShaper *s, const uint8_t *p, float envelope)
{
    unsigned key=p[CUTOFF]|((unsigned)p[RES]<<8);
    if (!s->filter_ready || key!=s->filter_key) {
        float r=.01f*cap(p[RES],100);
        s->span=cutoff_span(cap(p[CUTOFF],64));
        s->damping=1.f/(.70710678f+2.49289322f*r*(.5f+.5f*r));
        s->filter_key=key;
    } else if (envelope==s->tuned_envelope) {
        s->filter_step=(LowPass){0};
        return;
    }
    LowPass next=lowpass(envelope,s->span,s->damping);
    if (s->filter_ready) {
        // Blend the complete trapezoidal state maps with common weights.
        // Each endpoint is dissipative in the same integrator coordinates.
        s->filter_step=(LowPass){(next.a1-s->filter.a1)*(1.f/TICK),
                                (next.a2-s->filter.a2)*(1.f/TICK),
                                (next.a3-s->filter.a3)*(1.f/TICK)};
    } else {
        s->filter=next;
        s->filter_step=(LowPass){0};
        s->left=s->right=(Filter){0};
        s->filter_ready=1;
    }
    s->tuned_envelope=envelope;
}

INLINE float filter_sample(Filter *history, LowPass c, float x)
{
    float v=x-history->z2;
    float band=c.a1*history->z1+c.a2*v;
    float low=history->z2+c.a2*history->z1+c.a3*v;
    history->z1=(band+band)-history->z1;
    history->z2=(low+low)-history->z2;
    return low;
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

INLINE void volume_block(EnvShaper *s, int32_t *pcm, unsigned count)
{
    float envelope=s->envelope, step=s->envelope_step;
    if (!step && envelope==1.f) return;
    for (unsigned i=0;i<count;++i,pcm+=2) {
        envelope+=step;
        pcm[0]=(int32_t)(envelope*pcm[0]);
        pcm[1]=(int32_t)(envelope*pcm[1]);
    }
    s->envelope=envelope;
}

INLINE void filter_block(EnvShaper *s, int32_t *pcm, unsigned count, unsigned filter_mode)
{
    float envelope=s->envelope, step=s->envelope_step;
    for (unsigned i=0;i<count;++i,pcm+=2) {
        envelope+=step;
        s->filter.a1+=s->filter_step.a1;
        s->filter.a2+=s->filter_step.a2;
        s->filter.a3+=s->filter_step.a3;
        float left=filter_sample(&s->left,s->filter,(float)pcm[0]);
        float right=filter_sample(&s->right,s->filter,(float)pcm[1]);
        if (filter_mode && s->blend<MODE_FADE) ++s->blend;
        if (!filter_mode) --s->blend;
        if (s->blend<MODE_FADE) {
            float mix=s->blend*(1.f/MODE_FADE);
            float gain=envelope*(1.f-mix);
            left=left*mix+gain*pcm[0];
            right=right*mix+gain*pcm[1];
        }
        pcm[0]=llfx_audio_sample(left);
        pcm[1]=llfx_audio_sample(right);
    }
    s->envelope=envelope;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    EnvShaper *s=state;
    if (p[LLFX_RESET]) {
        s->ready=0;
        s->hold=s->cooldown=s->filter_ready=0;
        s->envelope=s->next_envelope=s->envelope_step=s->fast=0.f;
        s->peak=0;
    }
    unsigned filter_mode=p[MODE]!=0, ad=p[ENV]!=0;
    controls(s,p);
    if (!s->ready) {
        s->ready=1;
        s->blend=filter_mode ? MODE_FADE : 0;
        s->frames=TICK;
    }
    const int32_t *raw=llfx_raw_input(p);
    if (filter_mode && !s->filter_ready) tune(s,p,s->envelope);

    while (frames) {
        if (!s->frames) {
            s->envelope=s->next_envelope;
            s->next_envelope=envelope_tick(s,ad);
            s->envelope_step=(s->next_envelope-s->envelope)*(1.f/TICK);
            s->frames=TICK;
            if (filter_mode || s->blend) tune(s,p,s->next_envelope);
        }
        unsigned count=cap(frames,s->frames);
        if (!filter_mode && s->blend) count=cap(count,s->blend);
        s->peak=raw_peak(raw,count,s->peak);
        if (filter_mode || s->blend) {
            filter_block(s,pcm,count,filter_mode);
            if (!s->blend) s->filter_ready=0;
        } else {
            volume_block(s,pcm,count);
        }
        s->frames-=count;
        frames-=count;
        pcm+=2*count;
        if (raw) raw+=2*count;
    }
}
