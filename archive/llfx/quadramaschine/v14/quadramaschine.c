// SPDX-License-Identifier: GPL-3.0-or-later
#include "../pitch-grains.h"
#include "multirate_delay.h"
#include "midi.h"
#include "../../ettorebox/math.h"
#define YIN_CLASSIC_RANGE
#include "../polyharm/yin.h"

enum { VOICES=4, INPUT_RING=3104, FIR_RADIUS=12, PITCH_RING=2816, FIR_RING=32,
       PITCH_FILTER_RADIUS=10, CONTROL_HOP=48, VOICE_BITS=48, FIRST_VOICE=17 };
enum { ALGO=0, MODE=1, KEY=2, SCALE=6, DRY=10, SYNC=16, DRIVE=209, WET=216 };
enum { VOL=0, PITCH=6, DEGREE=12, DETUNE=17, TIME_MS=24, TIME_DIV=32, FB=37, PAN=44 };

enum { MIX_UNITY=61, VOICE_UNITY=57, DRIVE_RAMP_FRAMES=240 };

typedef struct {
    Grain heads;
    float gain, gain_target, left, right, pan_left, pan_right;
    float feedback, fb_target, previous, ratio, pitch_mix;
    float cutoff;
    int pitch, degree, detune;
    unsigned age, private_age, private_tail, glide_left, alignment_shared, delay_start;
    float glide_step, inc_width, inc_ratio, phase_inc;
    // Store the filtered slot signal plus this voice's return once, before
    // either head reads it. Clean downward voices read the shared input.
    float fir[FIR_RING*2], kernel[PITCH_FILTER_RADIUS+1];
    LlfxMultirateDelay delay;
    float history[PITCH_RING+WINDOW];
} Voice;

typedef struct {
    unsigned limited;
    uint8_t previous_values[32];
    unsigned write, local_write, initialized, tracking, poly, diatonic, bpm, tick;
    unsigned scale, key, note, pending;
    float period, width, width_target, dry, dry_target;
    unsigned drive_knob, ramp_left, control_note;
    float pre, master, clip_mix, pre_target, master_target, mix_target;
    float pre_ratio, master_ratio, mix_step;
    float wet, wet_target;
    Yin yin;
    float input[INPUT_RING+WINDOW];
    Voice voice[VOICES];
} Quad;
_Static_assert(sizeof(Quad)==160884,"manifest state size");

INLINE float smooth(float a,float b,float step) { return a+(b-a)*step; }
INLINE float gain_db(unsigned value,unsigned unity)
{
    return value ? exp2_control(((int)value-(int)unity)*.166096405f) : 0.f;
}

INLINE unsigned time_frames(const uint8_t *p,unsigned ms,unsigned division,float beat)
{
    if (!llfx_bits(p,SYNC,1)) {
        unsigned millis=ms<=125 ? 2*ms : ms<=175 ? 250+(ms-125)*5 : 500+(ms-175)*10;
        return millis*48;
    }
    if (!division) return 0;
    unsigned choice=division-1;
    float base=beat*(1u<<(choice/3))*.125f;
    unsigned feel=choice%3;
    unsigned frames=(unsigned)((division==16 ? 4.f*beat :
        base*(feel==0 ? 2.f/3.f : feel==2 ? 1.5f : 1.f))+.5f);
    return frames;
}

INLINE float soft_knee(float x,float start,float limit)
{
    float mag=__builtin_fabsf(x);
    if (mag<=start) return x;
    float over=mag-start, room=limit-start;
    return __builtin_copysignf(start+room*over/(room+over),x);
}

INLINE unsigned scale_mask(unsigned scale)
{
    volatile unsigned index=scale;
    // One bit per pitch class. Natural minor and modes use their own masks.
    if (index==1) return 0x5ad;
    if (index==2) return 0x6ad;
    if (index==3) return 0x5ab;
    if (index==4) return 0xad5;
    if (index==5) return 0x6b5;
    if (index==6) return 0x56b;
    if (index==7) return 0x9ad;
    if (index==8) return 0xaad;
    return 0xab5;
}

INLINE int degree_shift(const Quad *s,int degree)
{
    if (!degree) return 0;
    unsigned mask=scale_mask(s->scale);
    int pc=(s->note+12-s->key)%12;
    int closest=pc;
    for (unsigned d=0;!(mask&(1u<<(closest+12)%12));++d) {
        closest=pc+(int)((d+2)/2)*(d&1 ? -1 : 1);
    }
    int target=closest;
    int direction=degree<0 ? -1 : 1;
    for (;degree;degree-=direction)
        do { target+=direction; } while (!(mask&(1u<<((target+36)%12))));
    return target-pc;
}

INLINE void track_sample(Quad *s,float x)
{
    float period=yin_feed(&s->yin,x,0);
    if (period<0.f) return;
    if (!period || s->yin.error>s->yin.energy*.28f) {
        s->pending=0;
        // Hold the last reliable note and period across releases and noisy attacks.
        return;
    }

    float pitch=69.f+eb_logf((48000.f/440.f)/period)*17.31234f;
    unsigned note=(unsigned)(pitch+.5f);
    if (s->note && __builtin_fabsf(pitch-s->note)<.66f) note=s->note;
    if (s->note!=note && s->pending!=note) {
        s->pending=note;
        return;
    }
    s->note=s->pending=note;
    s->period=period;
    if (!s->poly) {
        // A whole number of periods between heads makes the overlap coherent.
        unsigned cycles=(unsigned)(.5f*POLY_PITCH_WIDTH/period+.5f);
        s->width_target=period>1100.f ? period : 2.f*period*(cycles ? cycles : 1);
    }
}

INLINE int controls_changed(Quad *s,const uint8_t *p)
{
    unsigned changed=0;
    for (unsigned i=0;i<32;i+=4) {
        uint32_t old,new;
        __builtin_memcpy(&old,s->previous_values+i,4);
        __builtin_memcpy(&new,p+i,4);
        changed|=old^new;
        __builtin_memcpy(s->previous_values+i,&new,4);
    }
    return changed!=0;
}

static __attribute__((noinline)) void configure_drive(Quad *s,unsigned value,int cold)
{
    if (!cold && value==s->drive_knob) return;
    s->drive_knob=value;
    float drive=value*.01f;
    // Gentle onset with 48 dB available at full DRIVE.
    s->pre_target=exp2_control(drive*(2.f+6.f*drive));
    float db=value<=25 ? value*.12f : value<=75 ? 3.f+(value-25)*.24f : 15.f+(value-75)*.20f;
    s->master_target=exp2_control(-db*.166096405f);
    // Cross the bypass boundary continuously even for inputs above 0 dBFS.
    s->mix_target=value<5 ? value*.2f : 1.f;
    if (cold) {
        s->pre=s->pre_target; s->master=s->master_target; s->clip_mix=s->mix_target;
    } else {
        // Slew gain and compensation in dB. A linear gain ramp hits the
        // clipping ceiling early, before the output trim catches up.
        const float log_step=1.44269504f/DRIVE_RAMP_FRAMES;
        s->ramp_left=DRIVE_RAMP_FRAMES;
        s->pre_ratio=exp2_control(eb_logf(s->pre_target/s->pre)*log_step);
        s->master_ratio=exp2_control(eb_logf(s->master_target/s->master)*log_step);
        s->mix_step=(s->mix_target-s->clip_mix)/DRIVE_RAMP_FRAMES;
    }
}

static __attribute__((noinline)) void controls(Quad *s,const uint8_t *p,unsigned bpm,int cold)
{
    s->bpm=bpm;
    configure_drive(s,llfx_bits(p,DRIVE,7),cold);
    unsigned poly=llfx_bits(p,ALGO,1);
    s->diatonic=llfx_bits(p,MODE,1);
    unsigned tracking=!poly || s->diatonic;
    if (s->tracking!=tracking) {
        yin_reset(&s->yin);
        s->note=s->pending=0;
        s->period=0.f;
    }
    s->tracking=tracking;
    s->key=llfx_bits(p,KEY,4);
    s->scale=llfx_bits(p,SCALE,4);
    if (poly) s->width_target=POLY_PITCH_WIDTH;
    else if (!s->period || s->poly) s->width_target=POLY_PITCH_WIDTH;
    s->poly=poly;
    if (cold) s->width=s->width_target;
    float beat=2880000.f/bpm;
    s->dry_target=gain_db(llfx_bits(p,DRY,6),MIX_UNITY);
    s->wet_target=gain_db(llfx_bits(p,WET,7),MIX_UNITY);
    s->limited=0;
    if (cold) {
        s->dry=s->dry_target;
        s->wet=s->wet_target;
    }
    for (unsigned i=0;i<VOICES;++i) {
        Voice *v=&s->voice[i];
        unsigned b=FIRST_VOICE+i*VOICE_BITS;
        v->gain_target=gain_db(llfx_bits(p,b+VOL,6),VOICE_UNITY);
        v->pitch=(int)llfx_bits(p,b+PITCH,6)-24;
        v->degree=(int)llfx_bits(p,b+DEGREE,5)-14;
        v->detune=(int)llfx_bits(p,b+DETUNE,7)-50;
        v->fb_target=llfx_bits(p,b+FB,7)*.01f;
        float pan=llfx_bits(p,b+PAN,4)*(1.f/14.f);
        v->pan_left=eb_sqrtf(1.f-pan);
        v->pan_right=eb_sqrtf(pan);
        unsigned frames=time_frames(p,llfx_bits(p,b+TIME_MS,8),llfx_bits(p,b+TIME_DIV,5),beat);
        if (frames && !v->delay.request && !v->delay.age && !cold)
            v->delay_start=MRD_FADE;
        llfx_delay_time(&v->delay,frames);
        s->limited|=(frames>MRD_MAX)<<i;
        if (cold) {
            v->left=v->pan_left; v->right=v->pan_right;
            v->feedback=v->fb_target;
        }
    }
    if (cold) for (unsigned i=0;i<VOICES;++i) s->voice[i].gain=s->voice[i].gain_target;
}

static __attribute__((noinline)) void update_voice(Quad *s,Voice *v)
{
    int pitch=s->diatonic ? (s->note ? degree_shift(s,v->degree) : 0) : v->pitch;
    float semi=pitch+v->detune*.01f;
    float target=exp2_control(semi*(1.f/12.f));
    if (target!=v->heads.inc || !v->age) {
        v->heads.inc=target;
        v->glide_left=v->age ? 1152 : 0;
        if (v->glide_left) v->glide_step=(target-v->ratio)/v->glide_left;
        else v->ratio=target;
    }
}

// A normalized 21-tap Hamming-windowed sinc before upward resampling.
// Keep the 12-frame center used by the shared/private history crossfade.
// Generate only on a bandwidth change. sin(k*x) uses one trig pair and
// the two-term recurrence. The window constants fold into the LLFX text.
static __attribute__((noinline)) void set_cutoff(Voice *v,float ratio)
{
    if (ratio<=1.f) return;
    float cutoff=.46f/ratio;
    if (__builtin_fabsf(cutoff-v->cutoff)<.00025f) return;
    v->cutoff=cutoff;
    float angle=TWOPI_F*cutoff, prev=0.f, sn=eb_sinf(angle), cs=2.f*eb_cosf(angle);
    float sum=v->kernel[0]=2.f*cutoff;
#define TAP(k,window_over_pi_k) do { \
    v->kernel[k]=sn*(window_over_pi_k); sum+=2.f*v->kernel[k]; \
    float next=cs*sn-prev; prev=sn; sn=next; \
} while (0)
    TAP(1,0.3111434566f);
    TAP(2,0.1451728340f);
    TAP(3,0.0859841175f);
    TAP(4,0.0542835985f);
    TAP(5,0.0343774677f);
    TAP(6,0.0211067138f);
    TAP(7,0.0122603321f);
    TAP(8,0.0066786261f);
    TAP(9,0.0036256912f);
    TAP(10,0.0025464791f);
#undef TAP
    float norm=1.f/sum;
    for (unsigned i=0;i<=PITCH_FILTER_RADIUS;++i) v->kernel[i]*=norm;
}

INLINE float cubic(float a,float b,float c,float d,float t)
{
    return b+.5f*t*(c-a+t*(2.f*a-5.f*b+4.f*c-d+t*(3.f*(b-c)+d-a)));
}

INLINE float filtered_input(Voice *v,unsigned w,float x,int retune)
{
    unsigned at=w&(FIR_RING-1);
    v->fir[at]=v->fir[at+FIR_RING]=x;
    const float *center=v->fir+at+FIR_RING-FIR_RADIUS;
    if (v->ratio<=1.f) return center[0];
    // Reject unchanged bandwidth without a divide; set_cutoff applies the
    // exact threshold within the guard band.
    if (!v->cutoff || (retune && __builtin_fabsf(.46f-v->cutoff*v->ratio)>=.00024f*v->ratio)) set_cutoff(v,v->ratio);
    if (v->private_age<2*FIR_RADIUS) return 0.f;
    float y=v->kernel[0]*center[0];
#if defined(__clang__)
#pragma clang loop unroll(full)
#endif
    for (int k=1;k<=PITCH_FILTER_RADIUS;++k) y+=v->kernel[k]*(center[-k]+center[k]);
    return y;
}

INLINE float read_head(const float *ring,unsigned w,unsigned capacity,float delay)
{
    unsigned n=(unsigned)delay;
    unsigned end=w+capacity+1-n;
    if (end>=capacity) end-=capacity;
    const float *x=ring+(end<WINDOW ? end+capacity : end)-1;
    return cubic(x[1],x[0],x[-1],x[-2],delay-n);
}

// At ordinary settings the first pass retains unity gain. Above 50%
// feedback, scale injection so even a coherent sustained input stays bounded.
INLINE float injection(float feedback)
{
    return feedback>.5f ? 2.f*(1.f-feedback) : 1.f;
}

// 27-tap halfband, with unity DC and a minimax stopband from 0.30 Fs.
// The 4:1 quarter phase is the cascade of the same filter at both rates.
// Both integer synthesis phases are Q15 and fit a signed 32-bit accumulator.
INLINE float delay_decimate(float *ring,unsigned t,float value)
{
    unsigned i=t&31;
    ring[i]=ring[i+32]=value;
    if (t&1) return 0.f;
    const float *p=ring+i+32;
    return .5f*p[-13]+.0036454420f*(p[0]+p[-26])-.0080595292f*(p[-2]+p[-24])
        +.0152878213f*(p[-4]+p[-22])-.0283282710f*(p[-6]+p[-20])
        +.0499631002f*(p[-8]+p[-18])-.0976889301f*(p[-10]+p[-16])
        +.3151803668f*(p[-12]+p[-14]);
}

INLINE int32_t delay_quarter(const int16_t *p,int step)
{
    return -4*p[-9*step]-5*p[-8*step]-33*p[-7*step]+227*p[-6*step]
        -452*p[-5*step]+866*p[-4*step]-1456*p[-3*step]+2655*p[-2*step]
        -5586*p[-step]+29397*p[0]+9606*p[step]-3794*p[2*step]+1993*p[3*step]
        -1058*p[4*step]+589*p[5*step]-312*p[6*step]+115*p[7*step]
        +15*p[8*step]+3*p[9*step]+2*p[10*step];
}

static __attribute__((noinline)) LlfxDelayTap delay_tap(const LlfxMultirateDelay *d,unsigned frames)
{
    if (frames>d->age+90) return (LlfxDelayTap){0,0};
    float gain=1.f;
    if (d->reset_history) {
        unsigned start=frames+(frames ? 90 : 0);
        if (d->age<=start) return (LlfxDelayTap){0,0};
        if (d->age<start+MRD_FADE) gain=(d->age-start)*(1.f/MRD_FADE);
    }
    if (!frames) return (LlfxDelayTap){0,gain};
    unsigned factor=1u<<d->shift;
    // Cancel the analysis delay of 13 frames per halfband stage.
    unsigned distance=frames-13*(factor-1)-(d->clock&(factor-1));
    unsigned lag=distance>>d->shift, phase=distance&(factor-1);
    unsigned at=(d->cursor<lag ? d->cursor+MRD_CAPACITY : d->cursor)-lag;
    float sample=d->pcm[at];
    if (phase) {
        unsigned end=at+10;
        if (end>=MRD_CAPACITY) end-=MRD_CAPACITY;
        const int16_t *p=d->pcm+(end<MRD_MIRROR ? end+MRD_CAPACITY : end)-10;
        int32_t sum;
        if (2*phase==factor)
            sum=239*(p[6]+p[-7])-528*(p[5]+p[-6])+1002*(p[4]+p[-5])
                -1857*(p[3]+p[-4])+3274*(p[2]+p[-3])-6402*(p[1]+p[-2])
                +20656*(p[0]+p[-1]);
        else sum=phase==1 ? delay_quarter(p,-1) : delay_quarter(p-1,1);
        sample=sum*(1.f/32768.f);
    }
    return (LlfxDelayTap){sample*(gain/16384.f),0};
}

static __attribute__((noinline)) LlfxDelayTap voice_tap(LlfxMultirateDelay *d)
{
    if (d->fade==MRD_FADE+1) {
        if (d->switching) llfx_delay_discard(d);
        else { d->current=d->target; d->fade=0; }
    }
    if (!d->fade && (d->request!=d->current || d->shift!=d->requested_shift)) {
        d->target=d->request;
        d->switching=d->shift!=d->requested_shift;
        d->fade=1;
    }
    LlfxDelayTap a=delay_tap(d,d->current);
    if (!d->fade) return a;
    LlfxDelayTap b=d->switching ? (LlfxDelayTap){0,0} : delay_tap(d,d->target);
    float t=d->fade++*(1.f/MRD_FADE);
    return (LlfxDelayTap){a.past+(b.past-a.past)*t,a.direct+(b.direct-a.direct)*t};
}

static __attribute__((noinline)) void store_tap(LlfxMultirateDelay *d,float value)
{
    float x=soft_knee(value,1.8f,2.f);
    if (!d->age && !d->reset_history && x==0.f) return;
    unsigned shift=d->shift, t=d->clock++, mask=(1u<<shift)-1;
    if (shift) {
        x=delay_decimate(d->down[0],t,x);
        if (shift==2 && !(t&1)) x=delay_decimate(d->down[1],t>>1,x);
    }
    if (!(t&mask)) {
        float scaled=x*16384.f;
        int16_t sample=(int16_t)(scaled>32767.f ? 32767.f : scaled< -32768.f ? -32768.f : scaled);
        d->pcm[d->cursor]=sample;
        if (d->cursor<MRD_MIRROR) d->pcm[d->cursor+MRD_CAPACITY]=sample;
    }
    if ((t&mask)==mask && ++d->cursor==MRD_CAPACITY) d->cursor=0;
    if (d->age<MRD_MAX+90+MRD_FADE) ++d->age;
}

INLINE float run_voice(Quad *s,Voice *v,unsigned w,float input,int retune,unsigned moving)
{
    if (moving) {
        v->gain=smooth(v->gain,v->gain_target,.0125f);
        v->left=smooth(v->left,v->pan_left,.0125f);
        v->right=smooth(v->right,v->pan_right,.0125f);
        v->feedback=smooth(v->feedback,v->fb_target,.008f);
    }
    if (v->glide_left) {
        if (--v->glide_left) v->ratio+=v->glide_step;
        else v->ratio=v->heads.inc;
    }
    int shifting=__builtin_fabsf(v->ratio-1.f)>1.e-5f || v->heads.inc!=1.f;
    v->pitch_mix=v->age ? smooth(v->pitch_mix,shifting ? 1.f : 0.f,.016f) : shifting;
    LlfxMultirateDelay *delay=&v->delay;
    int use_delay=delay->request || delay->current || delay->fade ||
        (delay->reset_history && delay->age && delay->age<=MRD_FADE);
    LlfxDelayTap tap=use_delay ? voice_tap(delay) : (LlfxDelayTap){0,1};
    if (use_delay && v->delay_start) {
        float dry=v->delay_start--*(1.f/MRD_FADE);
        tap.past*=1.f-dry;
        tap.direct+=dry*(1.f-tap.direct);
    }
    float direct=input;
    if (v->feedback>0.f && (tap.past || tap.direct<1.f || v->pitch_mix>0.f)) {
        float feedback=v->feedback;
        float send=injection(feedback*(1.f-tap.direct*(1.f-v->pitch_mix)));
        direct=send*input+feedback*(tap.past+tap.direct*v->pitch_mix*v->previous);
    }
    float signal=direct;
    if (shifting || v->pitch_mix>.0001f) {
        unsigned pos=s->local_write;
        if (v->ratio>1.f || v->feedback>.000001f || v->fb_target)
            v->private_tail=PITCH_RING+2*FIR_RADIUS;
        else if (v->private_tail) --v->private_tail;
        int shared=!v->private_tail;
        if (!shared) {
            float band=filtered_input(v,w,direct,retune);
            if (v->private_age<PITCH_RING) ++v->private_age;
            // Do not feed stale FIR samples into a restarted history.
            v->history[pos]=v->private_age>2*FIR_RADIUS ? band : 0.f;
            if (pos<WINDOW) v->history[pos+PITCH_RING]=v->history[pos];
        } else v->private_age=0;
        Grain *g=&v->heads;
        int sola=s->poly || !s->period;
        // Reserve correlation lookahead when returning from a bass window.
        float width=s->width;
        if (sola && width>POLY_PITCH_WIDTH+600.f) width=POLY_PITCH_WIDTH+600.f;
        if (v->ratio!=v->inc_ratio || width!=v->inc_width) {
            v->inc_width=width;
            v->inc_ratio=v->ratio;
            v->phase_inc=(1.f-v->ratio)/width;
        }
        float inc=v->phase_inc;
        if (!sola) {
            g->step=g->pending=0;
            float next=wrap1(g->phase+inc);
            if ((next<.5f)!=(g->phase<.5f)) {
                unsigned head=__builtin_fabsf(next-g->phase)>.5f ? 0 : 1;
                // With a one-period bass window, delay the second head by a
                // further half period. Change offsets only on the silent head.
                g->offset[head]=head && s->period>1100.f ? .5f*s->period : 0.f;
            }
        }
        const float *source=shared ? s->input : v->history;
        unsigned capacity=shared ? INPUT_RING : PITCH_RING;
        unsigned cursor=shared ? w : pos;
        if (g->pending && v->alignment_shared!=(unsigned)shared) g->pending=g->step=0;
        v->alignment_shared=shared;
        unsigned guard=shared ? FIR_RADIUS : 0;
        unsigned guide=(cursor<guard ? cursor+capacity : cursor)-guard;
        PitchHeads h=pitch_heads_ring(g,sola && (shared || v->private_age==PITCH_RING) ? source : 0,capacity,guide,width,inc);
        float a, b;
        if (!shared && v->private_age<PITCH_RING) {
            // At a live edit, the shared ring covers the time before the
            // private FIR started. Blend across its oldest valid samples.
            float wa=(v->private_age-h.first-2*FIR_RADIUS-2)*(1.f/48.f);
            float wb=(v->private_age-h.second-2*FIR_RADIUS-2)*(1.f/48.f);
            a=wa>=1.f ? read_head(source,pos,PITCH_RING,h.first) :
                read_head(s->input,w,INPUT_RING,h.first+FIR_RADIUS);
            b=wb>=1.f ? read_head(source,pos,PITCH_RING,h.second) :
                read_head(s->input,w,INPUT_RING,h.second+FIR_RADIUS);
            if (wa>0.f && wa<1.f) a=smooth(a,read_head(source,pos,PITCH_RING,h.first),wa);
            if (wb>0.f && wb<1.f) b=smooth(b,read_head(source,pos,PITCH_RING,h.second),wb);
        } else {
            a=read_head(source,cursor,capacity,h.first+guard);
            // The second mono head may still hold half a bass period after
            // the common window changes. Fold into the retained private
            // history before unsigned cursor arithmetic at the ring seam.
            float second=h.second;
            if (!shared && second>=PITCH_RING) second-=PITCH_RING;
            b=read_head(source,cursor,capacity,second+guard);
        }
        signal=smooth(direct,smooth(b,a,h.gain),v->pitch_mix);
    } else {
        v->private_age=v->private_tail=0;
        v->pitch_mix=0.f;
        v->heads.step=v->heads.pending=0;
    }
    v->age=1;
    if (use_delay) store_tap(delay,signal);
    else if (delay->age) llfx_delay_discard(delay);
    v->previous=signal;
    return tap.past+tap.direct*signal;
}

// A solicited, 7-bit-clean USB SysEx readout. Descriptor indices let the
// editor attach each result to the currently visible TIME field.
static __attribute__((noinline)) void report_rates(const Quad *s,const uint8_t *port,const uint8_t *p)
{
    LlfxMidiBlock *m=llfx_midi(port);
    if (!m || !m->count) return;
    for (unsigned i=0;i<m->count;++i) {
        const LlfxMidiEvent *e=&m->input[i];
        const uint8_t *q=e->bytes;
        if (e->source!=LLFX_MIDI_USB || e->length!=12 || q[0]!=0xf0 || q[1]!=0x7d ||
            q[2]!='L' || q[3]!='D' || q[4]!=1 || q[11]!=0xf7) continue;
        unsigned id=0x51554144u;
        int match=1;
        for (unsigned j=0;j<5;++j,id>>=7) match &= q[6+j]==(id&127);
        if (!match) continue;
        uint8_t reply[12+2*VOICES];
        for (unsigned j=0;j<11;++j) reply[j]=q[j];
        reply[4]=2;
        unsigned sync=llfx_bits(p,SYNC,1);
        for (unsigned j=0;j<VOICES;++j) {
            unsigned shift=s->voice[j].delay.shift;
            reply[11+2*j]=10+8*j+sync;
            reply[12+2*j]=(48u>>shift) | (((s->limited>>j)&1)<<6);
        }
        reply[sizeof reply-1]=0xf7;
        llfx_midi_send(m,LLFX_MIDI_USB,0,reply,sizeof reply);
    }
}

void llfx_process(void *state,const uint8_t *port,int32_t *pcm,unsigned frames)
{
    Quad *s=state;
    const uint8_t *p=llfx_parameter_data(port);
    unsigned bpm=llfx_master_bpm(port);
    if (bpm<LLFX_MIN_BPM || bpm>LLFX_MAX_BPM) bpm=LLFX_DEFAULT_BPM;
    int cold=!s->initialized;
    int changed=controls_changed(s,p);
    if (cold || changed || bpm!=s->bpm) {
        controls(s,p,bpm,cold);
        s->initialized=1;
    }
    unsigned active=0, moving=0;
    for (unsigned v=0;v<VOICES;++v) {
        Voice *voice=&s->voice[v];
        if (voice->gain!=voice->gain_target || voice->left!=voice->pan_left ||
            voice->right!=voice->pan_right || voice->feedback!=voice->fb_target) moving|=1u<<v;
        if (voice->gain_target>0.f || voice->gain>.00001f) active|=1u<<v;
        else {
            voice->gain=voice->feedback=voice->previous=voice->pitch_mix=0.f;
            if (voice->delay.age) llfx_delay_discard(&voice->delay);
            voice->age=voice->private_age=voice->private_tail=voice->delay_start=0;
            voice->heads.step=voice->heads.pending=0;
        }
    }
    const int32_t *raw=active && s->tracking ? llfx_raw_input(port) : 0;
    // Prepare the pitch kernels during a silent first DMA slice. All wet
    // histories already contain zero. Non-silent input takes the normal path.
    if (cold) {
        uint32_t level=0;
        for (unsigned i=0;i<2*frames;++i) level|=pcm[i] | (raw ? raw[i] : 0);
        if (!level) {
            for (unsigned mask=active; mask; mask&=mask-1) {
                Voice *v=&s->voice[__builtin_ctz(mask)];
                update_voice(s,v);
                set_cutoff(v,v->ratio);
            }
            report_rates(s,port,p);
            return;
        }
    }
    if (s->tracking && !raw && (s->yin.filled || s->yin.samples)) { yin_reset(&s->yin); s->pending=0; }
    unsigned w=s->write;
    for (unsigned i=0;i<frames;++i,pcm+=2) {
        if (raw) {
            int32_t x=llfx_raw_input_sample(raw,i,0)+llfx_raw_input_sample(raw,i,1);
            track_sample(s,x*(1.f/16777216.f));
        }
        float input=llfx_mono(pcm)*(1.f/8388608.f);
        s->input[w]=input;
        if (w<WINDOW) s->input[w+INPUT_RING]=input;
        s->width=smooth(s->width,s->width_target,.001f);
        int retune=!s->tick || (!i && (changed || cold));
        int repitch=(!i && (changed || cold)) || (retune && s->control_note!=s->note);
        if (retune) s->control_note=s->note;
        unsigned driven=s->drive_knob || s->ramp_left;
        if (s->ramp_left) {
            if (--s->ramp_left) {
                s->pre*=s->pre_ratio; s->master*=s->master_ratio; s->clip_mix+=s->mix_step;
            } else {
                s->pre=s->pre_target; s->master=s->master_target; s->clip_mix=s->mix_target;
            }
        }
        float left=0.f,right=0.f;
        for (unsigned mask=active; mask; mask&=mask-1) {
            Voice *v=&s->voice[__builtin_ctz(mask)];
            if (repitch || !v->age) update_voice(s,v);
            float wet=run_voice(s,v,w,input,retune,moving & (mask & -mask));
            if (driven) {
                float boosted=wet*s->pre;
                float clipped=boosted>1.f ? 1.f : boosted< -1.f ? -1.f : boosted;
                wet=s->clip_mix==1.f ? clipped : smooth(wet,clipped,s->clip_mix);
            }
            wet*=v->gain;
            left+=wet*v->left;
            right+=wet*v->right;
        }
        s->dry=smooth(s->dry,s->dry_target,.0125f);
        float dry=s->dry/8388608.f;
        s->wet=smooth(s->wet,s->wet_target,.0125f);
        left=left*s->wet+pcm[0]*dry;
        right=right*s->wet+pcm[1]*dry;
        if (driven) { left*=s->master; right*=s->master; }
        pcm[0]=pcm24(left*8388608.f);
        pcm[1]=pcm24(right*8388608.f);
        s->tick=s->tick+1==CONTROL_HOP ? 0 : s->tick+1;
        if (++s->local_write==PITCH_RING) s->local_write=0;
        if (++w==INPUT_RING) w=0;
    }
    s->write=w;
    report_rates(s,port,p);
}
