// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"
#include "levels.h"
#include "lfo-random.h"

// Each 128-frame page stores either 128 PCM16 words or 64 filtered words.
// A time-indexed directory keeps old taps readable across rate changes.
enum { PAGE=128, PAGES=512, LINE=40960, CROSS=38400, MAX_TIME=57600,
       MIN_TIME=48, TICK=16 };
typedef struct {
    int16_t ring[LINE];
    uint16_t page[PAGES];
    unsigned clock, half, uniform, short_pages;
    float aa[6], odd;
    unsigned write, age, ready, tick, random, wave, key[4], bpm;
    float base, base_target, spread, spread_target;
    float wet_gain, wet_target, dry_gain, dry_target, fb, fb_target;
    float lp, hp, lc, hc;
    float phase, increment, depth, amp, held, mod, mod_step;
    uint32_t cycle;
} Ddly;
_Static_assert(sizeof(Ddly)==83120, "DDLY state size");
INLINE unsigned u16(const uint8_t *p,unsigned n) { return p[n]|((unsigned)p[n+1]<<8); }
INLINE float clamp(float x,float lo,float hi) { return x<lo?lo:x>hi?hi:x; }
INLINE float smooth(float v,float target,float k)
{
    float d=target-v;
    if(d<.00001f && d>-.00001f) return target;
    float next=v+k*d;
    return next==v ? target : next;
}
INLINE float time_slew(float v,float target)
{
    float d=target-v;
    if(d<.001f && d>-.001f) return target;
    // Moving the read head (not crossfading) makes the pitch follow TIME.
    // Avoid reversing the read head on large upward changes.
    float step=clamp(.0008f*d,-3.f,.85f);
    // At long delays one float ULP can exceed the remaining slew step.
    if(d>0.f && step<.004f) step=d<.004f?d:.004f;
    if(d<0.f && step>-.004f) step=d>-.004f?d:-.004f;
    return v+step;
}
INLINE float random_value(Ddly *s)
{
    unsigned x=s->random;
    x^=x<<13; x^=x>>17; x^=x<<5;
    s->random=x;
    return (float)(x&65535u)*(2.f/65535.f)-1.f;
}
INLINE float shape(Ddly *s)
{
    float p=s->phase;
    if(s->wave==1) return p<.5f?1.f:-1.f;
    if(s->wave==2) return s->held;
    if(s->wave==3) {
        if(p<.85f) return -1.f+(2.f/.85f)*p;
        float t=(p-.85f)*(1.f/.15f);
        return 1.f-2.f*t*t*(3.f-2.f*t);
    }
    if(s->wave==4) return 2.f*lfo_smooth_random(s->cycle,p)-1.f;
    float y=lfo_sin(p);
    return y+.225f*(y*__builtin_fabsf(y)-y);
}
INLINE void mod_tick(Ddly *s)
{
    s->amp=smooth(s->amp,s->depth,.2f);
    if(s->depth==0.f && s->amp<.001f && __builtin_fabsf(s->mod)<.001f) {
        s->amp=s->mod=s->mod_step=0.f;
        s->tick=0;
        return;
    }
    s->phase+=s->increment;
    if(s->phase>=1.f) {
        s->phase-=1.f;
        ++s->cycle;
        if(s->wave==2) s->held=random_value(s);
    }
    float target=s->amp*shape(s);
    if(s->wave==1 || s->wave==2) target=s->mod+.19f*(target-s->mod);
    s->mod_step=(target-s->mod)*(1.f/TICK);
    s->tick=TICK;
}
// Directory entries pack a physical page start (in 64-word units) and rate.
INLINE unsigned address(unsigned desc,unsigned t)
{
    unsigned i=(desc >> 1)*64 + ((t & (PAGE-1)) >> (desc & 1));
    return i>=LINE ? i-LINE : i;
}
INLINE float linear(const Ddly *s,unsigned pos,unsigned next,float f)
{
    float first=s->ring[pos];
    return (first+f*((float)s->ring[next]-first))*(1.f/16384.f);
}
INLINE float uniform_tap(const Ddly *s,float delay)
{
    if(s->half) delay=(delay+(s->clock&1u))*.5f;
    unsigned n=(unsigned)delay;
    unsigned pos=s->write>=n ? s->write-n : s->write+LINE-n;
    return linear(s,pos,pos?pos-1:LINE-1,delay-(float)n);
}
INLINE float historical_tap(const Ddly *s,float delay)
{
    unsigned n=(unsigned)delay;
    if(n>s->age) return 0.f;
    float f=delay-(float)n;
    // The sample preceding the first write is silence.
    float valid=1.f;
    if(n==s->age) { valid-=f; f=0.f; }
    unsigned t=s->clock-n;
    if(f!=0.f) { --t; f=1.f-f; }
    unsigned desc=s->page[(t>>7)&(PAGES-1)];
    unsigned stride=1u+(desc&1u);
    if(stride==2) { f=.5f*(f+(t&1u)); t &= ~1u; }
    unsigned pos=address(desc,t);
    if(f==0.f) return s->ring[pos]*(valid*(1.f/16384.f));
    t+=stride;
    return valid*linear(s,pos,address(s->page[(t>>7)&(PAGES-1)],t),f);
}
// Two polyphase allpass branches. Each stage runs only at 24 kHz.
INLINE float allpass(float x,float *z,float a)
{
    float y=*z+a*x;
    *z=x-a*y;
    return y;
}
INLINE float decimate(Ddly *s,float x)
{
    float a=allpass(x,&s->aa[0],.04963832f);
    a=allpass(a,&s->aa[1],.36245150f);
    a=allpass(a,&s->aa[2],.73405380f);
    float b=allpass(s->odd,&s->aa[3],.18273658f);
    b=allpass(b,&s->aa[4],.55268642f);
    b=allpass(b,&s->aa[5],.90867010f);
    return .5f*(a+b);
}
INLINE void page_start(Ddly *s,float base)
{
    unsigned half=s->base_target>CROSS || base>CROSS;
    if(half) s->short_pages=0;
    else if(s->half && ++s->short_pages<4) half=1;
    if(half!=s->half) {
        s->uniform=0;
        if(half) {
            // Initialize the allpass sections at the last input's DC state.
            s->aa[0]=s->odd*(1.f-.04963832f); s->aa[1]=s->odd*(1.f-.36245150f);
            s->aa[2]=s->odd*(1.f-.73405380f); s->aa[3]=s->odd*(1.f-.18273658f);
            s->aa[4]=s->odd*(1.f-.55268642f); s->aa[5]=s->odd*(1.f-.90867010f);
        }
        s->half=half;
    }
    s->page[(s->clock>>7)&(PAGES-1)]=(uint16_t)((s->write>>6)*2+half);
}
INLINE float soft_bound(float x)
{
    // Feedback can exceed unity, but its amplitude cannot grow unbounded.
    if(x>.75f) return clamp(.75f+.25f*(x-.75f),0.f,1.25f);
    if(x<-.75f) return clamp(-.75f+.25f*(x+.75f),-1.25f,0.f);
    return x;
}
// Filter the shared write once, including the first echo at zero feedback.
// Keep lp in PCM16 units in both paths and track the input during bypass.
INLINE float record_sample(Ddly *s,float x)
{
    x=clamp(x,-32767.f,32767.f);
    if(s->lc<1.f) x=s->lp+s->lc*(x-s->lp);
    s->lp=x;
    return x;
}
INLINE float division_frames(unsigned div,unsigned bpm)
{
    // Same 18 straight/triplet/dotted values as the native clock service.
    unsigned group=div/6, note=div-group*6;
    float quarter=2880000.f/(float)bpm;
    float length=quarter*4.f/(float)(1u<<note);
    return group==1?length*(2.f/3.f):group==2?length*1.5f:length;
}
INLINE void configure(Ddly *s,const uint8_t *p)
{
    unsigned a=llfx_clock_word(p,0),b=llfx_clock_word(p,4);
    unsigned c=llfx_clock_word(p,8),d=llfx_clock_word(p,12);
    unsigned bpm=p[7]?llfx_master_bpm(p):LLFX_DEFAULT_BPM;
    if(bpm<LLFX_MIN_BPM || bpm>LLFX_MAX_BPM) bpm=LLFX_DEFAULT_BPM;
    if(s->ready && s->key[0]==a && s->key[1]==b && s->key[2]==c &&
       s->key[3]==d && s->bpm==bpm) return;
    s->key[0]=a; s->key[1]=b; s->key[2]=c; s->key[3]=d; s->bpm=bpm;
    unsigned div=p[2]>17?17:p[2];
    s->base_target=clamp(p[7]?division_frames(div,bpm):48.f*u16(p,0),MIN_TIME,MAX_TIME);
    s->fb_target=.01f*clamp(p[3],0.f,110.f);
    s->wet_target=llfx_level_gain(p[4]);
    s->dry_target=llfx_level_gain(p[5]);
    s->spread_target=14.4f*clamp(p[6],0.f,100.f);
    float hi=clamp(u16(p,8),450.f,20000.f);
    float lo=clamp(u16(p,10),20.f,1000.f);
    // One-pole coefficients at control rate; endpoints bypass exactly.
    s->lc=hi>=20000.f?1.f:1.f-exp2_control(-hi*.00018884834f);
    s->hc=lo<=20.f?0.f:1.f-exp2_control(-lo*.00018884834f);
    s->depth=12.f*clamp(p[12]&127u,0.f,60.f);
    float rate=.05f*exp2_control(clamp(llfx_bits(p,103,9),0.f,160.f)*.0540241012f);
    s->increment=rate*(TICK/48000.f);
    s->wave=p[14]<=4?p[14]:0;
    if(!s->ready) {
        s->ready=1;
        s->base=s->base_target; s->spread=s->spread_target;
        s->fb=s->fb_target; s->wet_gain=s->wet_target; s->dry_gain=s->dry_target;
        s->write=s->clock=s->age=s->tick=s->uniform=0;
        s->half=s->short_pages=0; s->odd=0.f;
        for(unsigned j=0;j<6;++j) s->aa[j]=0.f;
        s->lp=s->hp=s->phase=s->mod=s->mod_step=0.f;
        s->amp=s->depth;
        s->random=0x5da83f29u;
        s->held=random_value(s);
        s->cycle=0xc2b2ae35u;
    }
}
void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Ddly *s=state;
    if(p[LLFX_RESET]) s->ready=0;
    configure(s,p);
    float base=s->base, spread=s->spread, fb=s->fb, wet_gain=s->wet_gain, dry=s->dry_gain;
    unsigned n=(unsigned)base;
    unsigned stationary=base==s->base_target && base==n && s->half==(n>CROSS) && (!s->half || !(n&1u));
    if(stationary && !s->spread_target && !spread && !s->depth && !s->amp && !s->mod &&
       fb==s->fb_target && wet_gain==s->wet_target && dry==s->dry_target &&
       (s->uniform>=n+2 || s->uniform==s->age)) {
        // Integer TIME, no moving taps. A half-rate tap advances once per
        // pair; odd positions interpolate adjacent words. No page lookups.
        unsigned half=s->half, lag=n>>half;
        unsigned read=s->write>=lag?s->write-lag:s->write+LINE-lag;
        float wet=wet_gain*512.f;
        for(unsigned j=0;j<frames;++j,pcm+=2) {
            unsigned odd=s->clock&1u;
            if(!(s->clock&(PAGE-1))) s->page[(s->clock>>7)&(PAGES-1)]=(uint16_t)((s->write>>6)*2+half);
            float x=0.f;
            if(s->age>=n) {
                x=s->ring[read];
                if(half && odd) x=.5f*(x+s->ring[read?read-1:LINE-1]);
            }
            float feed=x*(1.f/16384.f);
            if(fb!=0.f && s->hc>0.f) { s->hp+=s->hc*(feed-s->hp); feed-=s->hp; }
            else s->hp=0.f;
            float input=(float)llfx_mono(pcm)*(1.f/512.f);
            float q=record_sample(s,input+fb*16384.f*soft_bound(feed));
            if(!half || !odd) {
                if(half) q=clamp(decimate(s,q),-32767.f,32767.f);
                s->ring[s->write]=(int16_t)q;
                if(++s->write==LINE) s->write=0;
                if(++read==LINE) read=0;
            }
            if(wet_gain!=0.f || dry!=1.f) {
                pcm[0]=pcm24(dry*pcm[0]+wet*x);
                pcm[1]=pcm24(dry*pcm[1]+wet*x);
            }
            if(odd) s->odd=q;
            ++s->clock;
            if(s->age<65535) ++s->age;
        }
        if(s->uniform<65535) s->uniform+=frames;
        return;
    }
    // Once the entire reachable window has the current rate, both
    // modulated wet taps can use ordinary ring addressing for this block.
    int direct=base==s->base_target && s->half==(base>CROSS) &&
               s->uniform>=base+2162.f;
    for(unsigned i=0;i<frames;++i,pcm+=2) {
        if(!(s->clock & (PAGE-1))) page_start(s,base);
        if(base!=s->base_target) {
            float next=time_slew(base,s->base_target);
            // While compacting into half-rate pages history grows by at
            // least half a frame per frame. Never outrun surviving history.
            base=s->half && next-base>.49f ? base+.49f : next;
        }
        if(spread!=s->spread_target) spread=smooth(spread,s->spread_target,.002f);
        if(fb!=s->fb_target) fb=smooth(fb,s->fb_target,.01f);
        if(wet_gain!=s->wet_target) wet_gain=smooth(wet_gain,s->wet_target,.01f);
        if(dry!=s->dry_target) dry=smooth(dry,s->dry_target,.01f);
        if(s->depth!=0.f || s->amp!=0.f || s->mod!=0.f) {
            if(!s->tick) mod_tick(s);
            if(s->tick) { s->mod+=s->mod_step; --s->tick; }
        }
        float length=clamp(base+s->mod,MIN_TIME,MAX_TIME+720.f);
        float l=direct?uniform_tap(s,length):historical_tap(s,length);
        float r=l;
        if(spread!=0.f) r=direct?uniform_tap(s,length+spread):historical_tap(s,length+spread);
        float feed=l;
        if(fb!=0.f) {
            if(s->hc>0.f) { s->hp+=s->hc*(feed-s->hp); feed-=s->hp; }
            else s->hp=0.f;
            feed=fb*soft_bound(feed);
        } else { feed=0.f; s->hp=0.f; }
        float input=(float)llfx_mono(pcm)*(1.f/LLFX_FS);
        // Truncate toward zero, preventing PCM16 quantization limit cycles.
        float q=record_sample(s,(input+feed)*16384.f);
        if(!s->half || !(s->clock&1u)) {
            if(s->half) q=clamp(decimate(s,q),-32767.f,32767.f);
            s->ring[s->write]=(int16_t)q;
            if(++s->write==LINE) s->write=0;
        }
        if(s->clock&1u) s->odd=q;
        ++s->clock;
        if(s->age<65535) ++s->age;
        if(s->uniform<65535) ++s->uniform;
        if(wet_gain!=0.f || dry!=1.f) {
            float wet=wet_gain*LLFX_FS;
            pcm[0]=pcm24(dry*(float)pcm[0]+wet*l);
            pcm[1]=pcm24(dry*(float)pcm[1]+wet*r);
        }
    }
    s->base=base; s->spread=spread; s->wet_gain=wet_gain; s->dry_gain=dry; s->fb=fb;
}
