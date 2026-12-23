// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"
#include "levels.h"

// Use DDLY's time-indexed directory. A page occupies 128 or 64 PCM16
// words, so a change of write rate leaves each older page readable.
enum { PAGE=128, PAGES=256, LINE=19712, CROSS=19200, MAX_TIME=28800,
       GUARD=244, TICK=16, RATE_FADE=32, PCM_SCALE=2048 };
enum { TIME, HEADS, FEEDBACK, WET, DRY, WIDTH, MOD_RATE, MOD_DEPTH, MOD_SHAPE,
       LOW_CUT, HIGH_CUT, HEAD1, FB_MODE=HEAD1+4 };
enum { GLIDE=1, LEVELS=2, CUTS=4 };
typedef struct {
    float z[4];
} Halfband;
typedef struct {
    float gain, target, blend, enabled, z;
} Tone;
typedef struct {
    float left, right, feed, left_target, right_target, feed_target;
} Head;
typedef struct {
    unsigned ready, key[4], sync, spill, clock, age, uniform, write, half, short_pages;
    unsigned rate_fade, previous_half, tick, wave, random;
    Halfband down;
    float odd, src[32], up_l[16], up_r[16];
    float base, base_target, wet_gain, wet_target, dry_gain, dry_target, fb, fb_target;
    float dc_x, dc_y, phase, increment, depth, amp, mod, mod_step, rand0, rand1;
    Tone low, high;
    Head head[4];
    unsigned moving, mask, history_needed;
} Controls;
typedef struct {
    Controls c;
    uint16_t page[PAGES];
    int16_t pcm[LINE];
} Nietzsche;
_Static_assert(sizeof(Nietzsche)==40504, "NIETZSCHE DLY state size");
_Static_assert(CROSS+GUARD+PAGE<LINE && MAX_TIME+GUARD<PAGE*PAGES,
               "history must cover the longest modulated tap");

INLINE float clamp(float x,float low,float high)
{
    return x<low ? low : x>high ? high : x;
}

INLINE float smooth(float value,float target)
{
    float delta=target-value;
    return __builtin_fabsf(delta)<.00001f ? target : value+.01f*delta;
}

INLINE float sine(float phase)
{
    float y=lfo_sin(phase);
    return y+.225f*(y*__builtin_fabsf(y)-y);
}

INLINE float time_frames(unsigned index)
{
    // At 24 kHz. Keep in step with the TIME labels in the manifest.
    if(index<=45) return 12.f+2.4f*index;
    if(index<=75) return 120.f+12.f*(index-45);
    if(index<=105) return 480.f+24.f*(index-75);
    if(index<=135) return 1200.f+120.f*(index-105);
    if(index<=185) return 4800.f+240.f*(index-135);
    if(index<=215) return 16800.f+120.f*(index-185);
    return 20400.f+240.f*(index-215);
}

INLINE unsigned heads(unsigned index)
{
    if(index<4) return 1u<<index;
    // 12, 13, 14, 23, 24, 34, 123, 124, 134, 234, 1234.
    return index<12 ? (0xb7ca6953u>>(4*(index-4)))&15u :
                      (0xfedu>>(4*(index-12)))&15u;
}

INLINE float random_value(Controls *c)
{
    unsigned x=c->random;
    x^=x<<13; x^=x>>17; x^=x<<5;
    c->random=x;
    return (float)(x&65535u)*(2.f/65535.f)-1.f;
}

INLINE void mod_tick(Controls *c)
{
    c->amp += .15f*(c->depth-c->amp);
    if(c->depth==0.f && c->amp<.001f && __builtin_fabsf(c->mod)<.001f) {
        c->amp=c->mod=c->mod_step=0.f;
        return;
    }
    c->phase+=c->increment;
    if(c->phase>=1.f) {
        c->phase-=1.f;
        c->rand0=c->rand1;
        c->rand1=random_value(c);
    }
    float p=c->phase;
    // POLY24's SMOOTH RAND: the slope is zero at both random endpoints.
    float wave=c->wave==2 ? c->rand0+(c->rand1-c->rand0)*p*p*(3.f-2.f*p) :
               c->wave==1 ? 1.f-4.f*__builtin_fabsf(p-.5f) : sine(p);
    c->mod_step=(c->amp*wave-c->mod)*(1.f/TICK);
    c->tick=TICK;
}

INLINE float allpass(float x,float *z,float a)
{
    float y=*z+a*x;
    *z=x-a*y;
    return y;
}

// Two 2nd-order polyphase branches. This 2x input decimator provides
// at least 69 dB of rejection from 14.4 kHz to 24 kHz.
INLINE float even(Halfband *h,float x)
{
    x=allpass(x,&h->z[0],.07986637f);
    return allpass(x,&h->z[1],.54532358f);
}

INLINE float odd(Halfband *h,float x)
{
    x=allpass(x,&h->z[2],.28382924f);
    return allpass(x,&h->z[3],.83441187f);
}

// A 15-tap linear-phase halfband centered on p[-7].
INLINE float storage_filter(const float *p)
{
    return .5f*p[-7]-.00365145f*(p[0]+p[-14])
           +.01618069f*(p[-2]+p[-12])-.06841178f*(p[-4]+p[-10])
           +.30588254f*(p[-6]+p[-8]);
}

INLINE void begin_page(Nietzsche *s)
{
    Controls *c=&s->c;
    // Give the centered storage FIR time to write before any moving tap
    // can reach it. At short TIME the full-rate path writes immediately.
    unsigned half=(c->base_target>CROSS && c->base>=512.f) || c->base>CROSS;
    if(half) c->short_pages=0;
    else if(c->half && ++c->short_pages<4) half=1;
    c->previous_half=c->age ? c->half : 0;
    c->rate_fade=c->age && c->half!=half;
    if(c->half!=half) {
        c->uniform=0;
        c->half=half;
    }
    // A half-rate page still has three aligned samples in flight.
    unsigned first=c->write+3*c->previous_half;
    if(first>=LINE) first-=LINE;
    s->page[(c->clock>>7)&(PAGES-1)]=(uint16_t)((first>>6)*2+half);
}

INLINE unsigned address(unsigned desc,unsigned t)
{
    unsigned pos=(desc>>1)*64+((t&(PAGE-1))>>(desc&1));
    return pos<LINE ? pos : pos-LINE;
}

INLINE unsigned advance(unsigned pos)
{
    return pos+1==LINE ? 0 : pos+1;
}

INLINE unsigned retreat(unsigned pos)
{
    return pos ? pos-1 : LINE-1;
}

INLINE void store(Nietzsche *s,float x)
{
    unsigned write=s->c.write;
    s->pcm[write]=(int16_t)clamp(x*PCM_SCALE,-32768.f,32767.f);
    s->c.write=advance(write);
}

static __attribute__((noinline)) void store_delayed(Nietzsche *s,const float *p,unsigned t)
{
    Controls *c=&s->c;
    unsigned offset=t&(PAGE-1);
    // Keep timestamps aligned at the boundary. The symmetric FIR result
    // available now belongs seven ticks earlier than the current input.
    if(offset<7) {
        if(c->previous_half && (t&1u)) store(s,storage_filter(p));
        return;
    }
    if(!c->half && offset==7+RATE_FADE) {
        // Both page-rate fades are complete. Write the eight recent raw
        // samples and return to the undelayed 24 kHz write position.
        for(int lag=7;lag>=0;--lag) store(s,p[-lag]);
        c->rate_fade=0;
        return;
    }
    if(!c->half || (t&1u)) {
        float low=storage_filter(p);
        if(c->rate_fade && offset<7+RATE_FADE) {
            float alpha=(offset-7)*(1.f/RATE_FADE);
            if(!c->half) alpha=1.f-alpha;
            low=p[-7]+alpha*(low-p[-7]);
        }
        store(s,low);
    }
}

INLINE float linear(const Nietzsche *s,unsigned a,unsigned b,float t)
{
    float x=s->pcm[a];
    return x+t*((float)s->pcm[b]-x);
}

INLINE float cubic(const Nietzsche *s,unsigned a,unsigned b,float t)
{
    float x=s->pcm[a],y=s->pcm[b],prev=s->pcm[retreat(a)],next=s->pcm[advance(b)];
    float slope=.5f*(y-prev);
    float end=.5f*(next-x),delta=y-x;
    return x+t*(slope+t*(3.f*delta-2.f*slope-end+t*(slope+end-2.f*delta)));
}

static __attribute__((noinline)) float historical_tap(const Nietzsche *s,float delay)
{
    const Controls *c=&s->c;
    unsigned n=(unsigned)delay;
    if(n>c->age) return 0.f;
    float fraction=delay-(float)n;
    if(n==c->age && fraction!=0.f) {
        // Silence immediately before the first write of this epoch.
        unsigned t=c->clock-n;
        return s->pcm[address(s->page[(t>>7)&(PAGES-1)],t)]*(1.f-fraction);
    }
    unsigned t=c->clock-n;
    if(fraction!=0.f) { --t; fraction=1.f-fraction; }
    unsigned desc=s->page[(t>>7)&(PAGES-1)];
    unsigned half=desc&1u;
    if(half) {
        fraction=.5f*(fraction+(float)(t&1u));
        t&=~1u;
    }
    unsigned a=address(desc,t);
    if(fraction==0.f) return s->pcm[a];
    unsigned btime=t+1u+half;
    unsigned b=address(s->page[(btime>>7)&(PAGES-1)],btime);
    if(half && (t&(PAGE-1))>=2 && (t&(PAGE-1))<=PAGE-5 &&
       n>=5 && c->age>=n+4)
        return cubic(s,a,b,fraction);
    return linear(s,a,b,fraction);
}

INLINE float half_rate_tap(const Nietzsche *s,float delay)
{
    const Controls *c=&s->c;
    // The next 12 kHz write belongs to the logical even tick at t-6 or t-7.
    float lag=.5f*(delay-(6.f+(float)(c->clock&1u)));
    unsigned whole=(unsigned)lag;
    unsigned b=(c->write>=whole ? c->write : c->write+LINE)-whole;
    float t=lag-(float)whole;
    if(t==0.f) return s->pcm[b];
    return whole<2 ? linear(s,b,retreat(b),t) : cubic(s,retreat(b),b,1.f-t);
}

INLINE float filter_gain(float hz)
{
    float phase=hz*(.5f/24000.f);
    float sin=sine(phase), cos=sine(phase+.25f);
    return sin/(sin+cos);
}

INLINE void set_filter(Tone *tone,unsigned ready,float hz)
{
    tone->enabled=hz>0.f;
    // Retain the last corner while a cut fades out.
    if(hz>0.f) tone->target=filter_gain(hz);
    if(!ready) {
        tone->gain=tone->target;
        tone->blend=tone->enabled;
    }
}

INLINE float tone(Tone *t,float x,unsigned highpass)
{
    if(t->blend==0.f) { t->z=x; return x; }
    // Bilinear first-order filter with a cutoff calibrated at 24 kHz.
    float v=(x-t->z)*t->gain, y=t->z+v;
    t->z=y+v;
    if(t->blend==1.f) return highpass ? x-y : y;
    return highpass ? x-t->blend*y : x+t->blend*(y-x);
}

INLINE void set_time(Controls *c,const uint8_t *p,unsigned sync)
{
    c->base_target=clamp(sync ? .5f*llfx_clock_float(p,LLFX_SYNC_FRAMES) :
                         time_frames(p[TIME]>250 ? 250 : p[TIME]),12.f,MAX_TIME);
    c->sync=sync;
    float longest=c->base>c->base_target ? c->base : c->base_target;
    c->history_needed=(unsigned)longest+GUARD;
    if(c->base!=c->base_target) c->moving|=GLIDE;
}

static __attribute__((noinline)) void configure(Controls *c,const uint8_t *p,unsigned spill)
{
    unsigned mask=heads((unsigned)clamp(p[HEADS],0.f,14.f));
    float gain[4], sum=0.f;
    unsigned active=0;
    for(unsigned i=0;i<4;++i) {
        unsigned level=p[HEAD1+i];
        gain[i]=((mask>>i)&1u) && level ?
                exp2_control((clamp(level,1.f,43.f)-37.f)*.16609640f) : 0.f;
        sum+=gain[i];
        active+=gain[i]!=0.f;
    }
    float width=clamp(p[WIDTH],0.f,100.f)*.00125f;
    float norm=active<=1 ? 1.f : active==2 ? .70710678f :
               active==3 ? .57735027f : .5f;
    float norm_fb=sum>1.f ? 1.f/sum : 1.f;
    for(unsigned i=0;i<4;++i) {
        float pan=i==0 ? -width : i==1 ? .6f*width : i==2 ? -.6f*width : width;
        float g=norm*gain[i];
        Head *h=&c->head[i];
        h->left_target=g*sine(.125f-pan);
        h->right_target=g*sine(.125f+pan);
        h->feed_target=(p[FB_MODE]&1u) ? norm_fb*gain[i] : (i==3 ? 1.f : 0.f);
        if(!c->ready) {
            h->left=h->left_target;
            h->right=h->right_target;
            h->feed=h->feed_target;
        }
    }

    c->wet_target=llfx_level_gain(p[WET]);
    c->dry_target=llfx_level_gain(p[DRY]);
    c->fb_target=.01f*clamp(p[FEEDBACK],0.f,150.f);
    // A detached sync tail is processed without the borrowed RAW INPUT
    // slice. Release regenerative settings only after bypass.
    if(spill && p[FEEDBACK]>=100) c->fb_target=.55f;
    unsigned rate=p[MOD_RATE]>140 ? 140 : p[MOD_RATE];
    float hz=rate<=50 ? .05f*exp2_control(rate*.05614710f) :
                        .35f*exp2_control((rate-50)*0.05373890f);
    c->increment=hz*(TICK/24000.f);
    c->depth=2.4f*clamp(p[MOD_DEPTH],0.f,100.f);
    c->wave=p[MOD_SHAPE]>2 ? 0 : p[MOD_SHAPE];
    set_filter(&c->low,c->ready,10.f*clamp(p[LOW_CUT],0.f,100.f));
    set_filter(&c->high,c->ready,p[HIGH_CUT]>=106 ? 0.f : 500.f+100.f*p[HIGH_CUT]);
    c->moving|=LEVELS|CUTS;
    c->spill=spill;
    if(!c->ready) {
        c->base=c->base_target;
        c->wet_gain=c->wet_target;
        c->dry_gain=c->dry_target;
        c->fb=c->fb_target;
        c->random=0x5da83f29u;
        c->rand0=random_value(c);
        c->rand1=random_value(c);
        c->ready=1;
        c->moving=0;
        for(unsigned i=0;i<4;++i) {
            if((c->wet_gain!=0.f && gain[i]!=0.f) || (c->fb!=0.f && c->head[i].feed!=0.f))
                c->mask|=1u<<i;
        }
    }
}

static __attribute__((noinline)) void move_controls(Controls *c)
{
    if(c->moving&GLIDE) {
        // A slower write rate expands the reachable time window gradually.
        float delta=c->base_target-c->base;
        float limit=c->half ? .45f : .80f;
        float step=clamp(.0016f*delta,-4.f,limit);
        if(__builtin_fabsf(step)<.004f) step=clamp(delta,-.004f,.004f);
        c->base+=step;
        if(c->base==c->base_target) c->moving&=~GLIDE;
    }
    if(c->moving&CUTS) {
        c->low.blend=smooth(c->low.blend,c->low.enabled);
        c->low.gain=smooth(c->low.gain,c->low.target);
        c->high.blend=smooth(c->high.blend,c->high.enabled);
        c->high.gain=smooth(c->high.gain,c->high.target);
        if(c->low.blend==c->low.enabled && c->low.gain==c->low.target &&
           c->high.blend==c->high.enabled && c->high.gain==c->high.target)
            c->moving&=~CUTS;
    }
    if(c->moving&LEVELS) {
        c->wet_gain=smooth(c->wet_gain,c->wet_target);
        c->dry_gain=smooth(c->dry_gain,c->dry_target);
        c->fb=smooth(c->fb,c->fb_target);
        unsigned moving=c->wet_gain!=c->wet_target || c->dry_gain!=c->dry_target || c->fb!=c->fb_target;
        unsigned wet=0,feed=0;
        for(unsigned i=0;i<4;++i) {
            Head *h=&c->head[i];
            h->left=smooth(h->left,h->left_target);
            h->right=smooth(h->right,h->right_target);
            h->feed=smooth(h->feed,h->feed_target);
            moving|=h->left!=h->left_target || h->right!=h->right_target || h->feed!=h->feed_target;
            if(h->left!=0.f || h->right!=0.f || h->left_target!=0.f || h->right_target!=0.f) wet|=1u<<i;
            if(h->feed!=0.f || h->feed_target!=0.f) feed|=1u<<i;
        }
        if(!moving) c->moving&=~LEVELS;
        c->mask=(c->wet_gain!=0.f ? wet : 0)|(c->fb!=0.f ? feed : 0);
    }
    if(!c->moving) c->history_needed=(unsigned)c->base+GUARD;
}

typedef struct { float left, right, feed; } Taps;

INLINE void mix_tap(Taps *mix,const Head *h,float sample)
{
    mix->left+=sample*h->left;
    mix->right+=sample*h->right;
    mix->feed+=sample*h->feed;
}

INLINE void full_rate_tap(const Nietzsche *s,Taps *mix,unsigned head,float delay)
{
    unsigned n=(unsigned)delay;
    unsigned write=s->c.write;
    unsigned pos=(write>=n ? write : write+LINE)-n;
    mix_tap(mix,&s->c.head[head],linear(s,pos,retreat(pos),delay-(float)n));
}

INLINE Taps wet_tick(Nietzsche *s,float x)
{
    Controls *c=&s->c;
    unsigned t=c->clock;
    if(!(t&(PAGE-1))) begin_page(s);
    if(c->moving) move_controls(c);
    if(!c->tick && (c->depth!=0.f || c->amp!=0.f)) mod_tick(c);
    if(c->tick) { c->mod+=c->mod_step; --c->tick; }
    // Even the first head stays at least two past 24 kHz frames away.
    float quarter=.25f*(c->base+c->mod);
    if(c->base<480.f) {
        float limit=.5f*c->base;
        quarter=.25f*(c->base+clamp(c->mod,-limit,limit));
        if(quarter<2.f) quarter=2.f;
    }
    unsigned mask=c->mask;
    unsigned direct=c->uniform>=c->history_needed;
    Taps mix={0.f,0.f,0.f};
    if(direct && !c->half) {
        // Fixed head indices avoid a bit scan and rate test for every tap.
        if(mask&1u) full_rate_tap(s,&mix,0,quarter);
        if(mask&2u) full_rate_tap(s,&mix,1,quarter*2.f);
        if(mask&4u) full_rate_tap(s,&mix,2,quarter*3.f);
        if(mask&8u) full_rate_tap(s,&mix,3,quarter*4.f);
    } else {
        for(;mask;mask&=mask-1) {
            unsigned i=__builtin_ctz(mask);
            float delay=quarter*(i+1);
            float sample=direct ? half_rate_tap(s,delay) : historical_tap(s,delay);
            mix_tap(&mix,&c->head[i],sample);
        }
    }
    if(c->fb!=0.f) {
        float limited=clamp((c->fb*(1.f/PCM_SCALE))*mix.feed,-.65f,1.f);
        float dc=limited-c->dc_x+.99921491f*c->dc_y;
        c->dc_x=limited;
        c->dc_y=dc;
        x+=dc;
    } else c->dc_x=c->dc_y=0.f;
    x=tone(&c->low,x,1);
    x=tone(&c->high,x,0);
    unsigned src=t&15u;
    c->src[src]=c->src[src+16]=x;
    if(c->half || c->rate_fade) store_delayed(s,c->src+src+16,t);
    else store(s,x);
    c->clock=t+1;
    // The uniform-rate span can never exceed the total valid history.
    if(c->uniform<MAX_TIME+GUARD) {
        ++c->uniform;
        if(c->age<MAX_TIME+GUARD) ++c->age;
    }
    return mix;
}

// Two polyphase branches of an 11-tap halfband interpolator. The odd
// phase is a copy and the even phase needs three symmetric pairs.
INLINE void synthesize(float *h,unsigned i,float x)
{
    h[i]=h[i+8]=x;
}

INLINE float synthesis_even(const float *p)
{
    return .06434966f*(p[0]+p[-5])-.15871108f*(p[-1]+p[-4])
           +.59436142f*(p[-2]+p[-3]);
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Nietzsche *s=state;
    Controls *c=&s->c;
    if(p[LLFX_RESET] && c->ready) {
        // Invalidate the history without a ring clear in the audio IRQ.
        volatile unsigned char *dst=(volatile unsigned char *)c;
        for(unsigned i=0;i<sizeof *c;++i) dst[i]=0;
    }
    unsigned spill=llfx_raw_input(p)==0;
    unsigned sync=llfx_clock_word(p,LLFX_SYNC_FRAMES);
    unsigned a=llfx_clock_word(p,0),b=llfx_clock_word(p,4);
    unsigned d=llfx_clock_word(p,8),e=llfx_clock_word(p,12);
    if(!c->ready || c->key[0]!=a || c->key[1]!=b || c->key[2]!=d ||
       c->key[3]!=e || c->sync!=sync || c->spill!=spill) {
        // Bytes 1..14 and bit 0 of byte 15 are the audio controls.
        // Clock edits leave pending level and tone ramps running.
        set_time(c,p,sync);
        if(!c->ready || c->spill!=spill || (c->key[0]>>8)!=(a>>8) ||
           c->key[1]!=b || c->key[2]!=d || ((c->key[3]^e)&0x1ffffffu))
            configure(c,p,spill);
        c->key[0]=a; c->key[1]=b; c->key[2]=d; c->key[3]=e;
    }
    for(unsigned i=0;i<frames;i+=2,pcm+=4) {
        unsigned j=c->clock&7u;
        float x=(float)llfx_mono(pcm);
        Taps out=wet_tick(s,(.5f/LLFX_FS)*(even(&c->down,x)+odd(&c->down,c->odd)));
        c->odd=(float)llfx_mono(pcm+2);
        synthesize(c->up_l,j,out.left);
        synthesize(c->up_r,j,out.right);
        float dry=c->dry_gain;
        if(c->wet_gain!=0.f) {
            const float *l=c->up_l+j+8, *r=c->up_r+j+8;
            float wet=c->wet_gain*(LLFX_FS/PCM_SCALE);
            pcm[0]=pcm24(dry*pcm[0]+wet*synthesis_even(l));
            pcm[1]=pcm24(dry*pcm[1]+wet*synthesis_even(r));
            pcm[2]=pcm24(dry*pcm[2]+wet*l[-2]);
            pcm[3]=pcm24(dry*pcm[3]+wet*r[-2]);
        } else if(dry!=1.f) {
            for(unsigned k=0;k<4;++k) pcm[k]=pcm24(dry*pcm[k]);
        }
    }
}
