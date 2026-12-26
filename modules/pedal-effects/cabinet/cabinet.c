// SPDX-License-Identifier: GPL-3.0-only
#include "../dsp.h"

// CABINET v5, derived from CAB2.
enum { SECTIONS = 12, AP = SECTIONS, TAPS = 8, PROFILES = 58 };
typedef struct { uint32_t section[SECTIONS]; float gain; } Model;
typedef struct { uint16_t delay; int16_t mid, side; } Tap;
typedef struct { Model models[PROFILES]; Tap rooms[8][TAPS]; } Bank;

_Static_assert(sizeof(Model)==52 && sizeof(Bank)==PROFILES*52+384, "packed bank");

// Same PC-relative, relocation-free table access as FLUERESCENT MICRO.
#ifdef __PI32V2__
#define BANK_DATA __attribute__((used, section(".text")))
__asm__(".text\n.balign 4\n.Lbank_offset:\n.long bank - .Lbank_offset\n"
        ".local cabinet_bank\ncabinet_bank:\n"
        "r2 = rets\nnop\ncall .Lbank_pc\n.Lbank_pc:\nr0 = rets\nr0 += -12\n"
        "r1 = [r0+0]\nr0 += r1\nrets = r2\nrts\n");
extern const Bank *cabinet_bank(void);
#else
#define BANK_DATA
#endif
#include "bank.h"
#ifndef __PI32V2__
static inline const Bank *cabinet_bank(void) { return &bank; }
#endif

typedef struct {
    uint16_t ring[1024];
    unsigned clock, valid;
    float history[6], mid, side, mid_step, side_step;
} Room;

typedef struct {
    Filter memory;
    float amount;
} Bell;

typedef struct {
    Room room;
    Bell air_mid, air_high, thump;
    Poles poles[SECTIONS+1];
    Filter memory[SECTIONS+1];
    uint16_t model, count;
    unsigned room_index;
    float ratio;
    uint8_t shift, next_section, cut;
    float integrator;
    float gain, fade, wet, predelay, width, volume;
} State;
_Static_assert(sizeof(State) == 2436, "manifest state");

INLINE float unpack(unsigned bits)
{
    union { uint32_t u; float f; } value = { (99u << 23) + bits };
    return value.f;
}

INLINE float shift_ratio(unsigned shift)
{
    return exp2_control(((float)shift-50.f)*.01f);
}

// Share the cold-load and live SHIFT decoder. Pass a pointer to avoid
// an out-of-image struct copy on PI32.
static __attribute__((noinline)) void section(Poles *k, const Model *m, unsigned j, float ratio)
{
    // HP/LP derive their numerator from C and D. The 22 upper bits
    // store AP C (11), AP D (10) and the sign of the whole cascade.
    uint32_t u = j==AP ? (m->section[0]>>21) | ((m->section[1]>>10)&0x1ff800u)
                       : m->section[j];
    float c = unpack((u & 2047) << 17);
    float d = unpack(((u >> 11) & 1023) << 18);
    float t = unpack(((u >> 21) & 1023) << 18);
    if (u >> 31) t = -t;
    // Scale analog frequency before the bilinear transform. The packed
    // denominator in s=(1-z^-1)/(1+z^-1) is (4-c-2d)s^2 + 2ds + c.
    if (ratio!=1.f) {
        float square=ratio*ratio;
        float norm=1.f/(1.f+.25f*c*(square-1.f)+.5f*d*(ratio-1.f));
        c*=square*norm;
        d*=ratio*norm;
        t*=ratio*norm;
    }
    if (j==0) t=1.f-.5f*d-.25f*c;
    if (j==1) t=.25f*c;
    // t=-D reverses the denominator. This shares both the peaking
    // kernel and its bilinear SHIFT with the optional all-pass.
    if (j==AP) t=-d;
    k->b0=t; k->a1=c+d-2.f; k->a2=1.f-d;
}

INLINE void move_shift(State *s, const Bank *bank, unsigned target)
{
    // Finish each sweep even if another MIDI value arrives mid-sweep.
    if (!s->next_section) {
        if (target==s->shift) return;
        int delta=(int)target-s->shift;
        s->shift+=delta>5 ? 5 : delta<-5 ? -5 : delta;
        s->ratio=shift_ratio(s->shift);
    }
    unsigned j=s->next_section;
    section(&s->poles[j],&bank->models[s->model-1],j,s->ratio);
    s->next_section=(j+1==s->count) ? 0 : j+1;
}

INLINE void select_model(State *s, const Bank *bank, unsigned index, unsigned cab, unsigned shift)
{
    const Model *m = &bank->models[index];
    s->air_mid.memory = s->air_high.memory = s->thump.memory = (Filter){0};
    s->model = index+1;
    // Extra close mics have no room recording. Share v4 reflections.
    s->room_index = cab<8 ? cab : cab==8 ? 0 : cab==9 ? 1 : 2;
    s->count = SECTIONS + ((m->section[0]>>21)!=0);
    s->gain = m->section[1]>>31 ? -m->gain : m->gain;
    s->shift=shift;
    s->ratio=shift_ratio(shift);
    s->next_section=0;
    for (unsigned j=0; j<s->count; ++j) {
        section(&s->poles[j],m,j,s->ratio);
        s->memory[j] = (Filter){0,0};
    }
    s->room.valid = 0;
    s->room.clock = 0;
}

INLINE void cabinet(State *s, float *x, unsigned frames)
{
    for (unsigned j=0; j<s->count; ++j) {
        Poles k = s->poles[j];
        float z1=s->memory[j].z1, z2=s->memory[j].z2;
        if (j<2) {
            float sign = j ? 2.f : -2.f;
            for (unsigned i=0; i<frames; ++i) {
                float b=k.b0*x[i], y=b+z1;
                z1=sign*b-k.a1*y+z2;
                z2=b-k.a2*y;
                x[i]=y;
            }
        } else {
            // Peaking EQ = direct path + t*(1-z^-2)/A(z).
#ifdef __PI32V2__
#pragma clang loop unroll_count(4)
#endif
            for (unsigned i=0; i<frames; ++i) {
                float b=k.b0*x[i], delta=b+z1;
                z1=z2-k.a1*delta;
                z2=-b-k.a2*delta;
                x[i]+=delta;
            }
        }
        s->memory[j]=(Filter){z1,z2};
    }
}

INLINE float slew(float x, float target, float step)
{
    if (target-x > step) return x+step;
    if (x-target > step) return x-step;
    return target;
}

// Fixed poles for the full-depth RBJ bell. Scale only its bandpass
// contribution, with a quadratic taper matching half the dB at 50%.
static __attribute__((noinline)) void apply_bell(Bell *band, float *x, unsigned frames,
                                                float b0, float a1, float a2, float target)
{
    float amount=band->amount;
    // A constant ramp keeps control comparisons out of the sample loop.
    float end=slew(amount,target,frames*(1.f/256));
    float step=(end-amount)/frames;
    float z1=band->memory.z1, z2=band->memory.z2;
    for (unsigned i=0; i<frames; ++i) {
        float b=b0*x[i], delta=b+z1;
        z1=z2-a1*delta;
        z2=-b-a2*delta;
        amount+=step;
        x[i]+=amount*delta;
    }
    band->amount=end;
    band->memory=end==0.f ? (Filter){0} : (Filter){z1,z2};
}

INLINE void bell(Bell *band, float *x, unsigned frames, Poles k, float target)
{
    if (frames && (band->amount!=0.f || target!=0.f))
        apply_bell(band,x,frames,k.b0,k.a1,k.a2,target);
}

// The room sees PCM counts with 3 guard bits. A linear int16 ring would
// quantize quiet decays in steps of 2048 counts. Store sign, four exponent
// bits and eleven fraction bits, with a bias giving unit steps near silence.
INLINE uint16_t store_room(float x)
{
    union { float f; uint32_t u; } v = { __builtin_fabsf(x)+2048.f };
    unsigned mag = (v.u - (138u<<23) + 2048u) >> 12;
    if (mag>32767) mag=32767;
    return (uint16_t)(mag | (x<0 ? 32768 : 0));
}

INLINE float read_room(uint16_t word)
{
    union { uint32_t u; float f; } v = { (138u<<23) + ((word & 32767u)<<12) };
    v.f-=2048.f;
    v.u|=(word & 32768u)<<16;
    return v.f;
}

// Downsample only the damped room feed. All taps share one ring. Interpolate
// between consecutive returns while the dry signal stays at native rate.
INLINE void reflect(Room *r, float x, const Tap *taps, float delay)
{
    if (!r->clock && !r->valid) {
        for (unsigned k=0; k<6; ++k) r->history[k]=0.f;
        r->mid=r->side=r->mid_step=r->side_step=0.f;
    }
    float *h=r->history;
    if (!(r->clock & 1)) {
        float low=.5f*h[2]+.28125f*(h[1]+h[3])-.03125f*(x+h[5]);
        unsigned w=(r->clock>>1)&1023;
        r->ring[w]=store_room(low);
        unsigned whole=(unsigned)delay;
        float frac=delay-whole, m=0.f, s=0.f;
        for (unsigned k=0; k<TAPS; ++k) {
            unsigned d=whole+taps[k].delay;
            if (r->valid<d) continue;
            float y=read_room(r->ring[(w-d)&1023]);
            // Integer milliseconds are whole samples at 24 kHz.
            if (frac!=0.f) {
                float b=r->valid>d ? read_room(r->ring[(w-d-1)&1023]) : 0.f;
                y+=frac*(b-y);
            }
            m+=y*taps[k].mid;
            s+=y*taps[k].side;
        }
        if (r->valid<1024) ++r->valid;
        r->mid_step=.5f*(m*(1.f/32768.f)-r->mid);
        r->side_step=.5f*(s*(1.f/32768.f)-r->side);
    }
    for (unsigned j=5; j; --j) h[j]=h[j-1];
    h[0]=x;
    r->mid+=r->mid_step;
    r->side+=r->side_step;
    ++r->clock;
}

INLINE void cabinet_output(int32_t *pcm, float left, float right, float dry,
                           unsigned mode, const int32_t *raw, unsigned frame)
{
    // The dry branch is the module input at unity at 100%. The split
    // modes reserve the left channel for their original direct signal.
    if (dry != 0.f) {
        if (!mode) left += dry*pcm[0];
        right += dry*pcm[1];
    }
    if (mode==2) pcm[0]=raw ? llfx_raw_input_sample(raw,frame,0) : 0;
    else if (!mode) pcm[0]=pcm24(left);
    pcm[1]=pcm24(right);
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    State *s=state;
    const Bank *bank=cabinet_bank();
    unsigned cab=p[0], mic=p[1], mode=p[6];
    unsigned index=6*cab+mic;
    if (cab>=8) index=49+3*(cab-8)+p[11];
    else if (mic==6) index=cab==2 ? 48 : 6*cab;
    float wet=p[2]*.01f, delay=p[3]*24.f;
    float width=p[4]*.01f, volume=p[5]*.01f, dry=p[7]*.01f;
    const int32_t *raw=mode==2 ? llfx_raw_input(p) : 0;
    float air=p[8]*.01f, thump=p[9]*.01f;
    float mid_cut=air*(1.412286f-.412286f*air);
    float treble=air*(.341030f+.658970f*air);
    float bass=thump*(.374120f+.625880f*thump);
    if (!s->model) {
        s->air_mid.amount=mid_cut;
        s->air_high.amount=treble;
        s->thump.amount=bass;
        s->fade=1.f;
        s->wet=wet;
        s->predelay=delay; s->width=width; s->volume=volume;
    }
    if (!s->model || (s->model!=index+1 && s->fade==0.f)) {
        s->cut=p[12];
        s->integrator=0.f;
        select_model(s,bank,index,cab,p[10]);
    }
    move_shift(s,bank,p[10]);
    float fade=s->model==index+1 ? 1.f : 0.f;
    float x[16];
    for (unsigned i=0; i<frames; ++i) x[i]=(float)llfx_mono(pcm+2*i);
    cabinet(s,x,frames);
    // Air.ffp: 2618 Hz -7.27 dB Q 1 and 12876 Hz +11.89 dB Q ~0.62.
    bell(&s->air_mid,x,frames,(Poles){-.11525726f,-1.50067307f,.59330603f},mid_cut);
    bell(&s->air_high,x,frames,(Poles){.84748967f,.16275091f,.42178997f},treble);
    // thump.ffp: 72.95 Hz +11.25 dB Q 1.
    bell(&s->thump,x,frames,(Poles){.006609048f,-1.99492435f,.99501531f},bass);
    // Separate one-pole HP before the room. Keep the integrated output
    // unscaled so reducing the cutoff to zero also removes the feedback.
    // g = pi*f/Fs approximates tan(pi*f/Fs) within 0.01% up to 250 Hz.
    if (p[12] || s->cut) {
        int delta=(int)p[12]-s->cut;
        s->cut+=delta>5 ? 5 : delta<-5 ? -5 : delta;
        float g=s->cut*(3.14159265f/48000.f);
        float b=g/(1.f+g);
        float z=s->integrator;
        for (unsigned i=0; i<frames; ++i) {
            float y=x[i]-b*(x[i]+2.f*z);
            z+=y;
            x[i]=y;
        }
        s->integrator=s->cut ? z : 0.f;
    }
    // With no room or gain transition, both channels share the wet signal.
    if (wet==0.f && s->wet==0.f && s->fade==fade && s->volume==volume && s->width==width) {
        s->predelay=delay;
        float level=volume*fade;
        if (dry==0.f) {
            for (unsigned i=0; i<frames; ++i) {
                int32_t y=pcm24(level*(x[i]*s->gain));
                if (mode==2) pcm[2*i]=raw ? llfx_raw_input_sample(raw,i,0) : 0;
                else if (!mode) pcm[2*i]=y;
                pcm[2*i+1]=y;
            }
        } else {
            for (unsigned i=0; i<frames; ++i) {
                float y=level*(x[i]*s->gain);
                cabinet_output(pcm+2*i,y,y,dry,mode,raw,i);
            }
        }
        return;
    }
    int moving=s->fade!=fade || s->wet!=wet || s->width!=width ||
               s->volume!=volume || s->predelay!=delay;
    for (unsigned i=0; i<frames; ++i) {
        float mid=x[i]*s->gain, side=0.f;
        if (moving) {
            s->fade=slew(s->fade,fade,1.f/128);
            s->wet=slew(s->wet,wet,1.f/256);
            s->width=slew(s->width,width,1.f/256);
            s->volume=slew(s->volume,volume,1.f/256);
            s->predelay=slew(s->predelay,delay,.0625f);
        }
        if (s->wet>0.f) {
            reflect(&s->room,mid,bank->rooms[s->room_index],s->predelay);
            mid+=s->wet*s->room.mid;
            side=s->wet*s->room.side*s->width;
        } else {
            s->room.valid=s->room.clock=0;
            s->predelay=delay;
        }
        float level=s->volume*s->fade;
        cabinet_output(pcm+2*i,level*(mid+side),level*(mode ? mid : mid-side),
                       dry,mode,raw,i);
    }
}
