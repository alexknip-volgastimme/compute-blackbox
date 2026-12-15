// SPDX-License-Identifier: GPL-3.0-only
// Recorder and page-preserving snapshot reused from GLITSCHMASCHINE.
// Its loop-point design derives from Emilie Gillet's Clouds (MIT, 2014);
// see LICENSES/Clouds-MIT.txt.
#include "dsp.h"

#define C_GRID_BPM(p) llfx_bits(p,0,3)
#define C_GRID_TRIP(p) llfx_bits(p,3,4)
#define C_GRID_TIME(p) llfx_bits(p,7,5)
#define C_VARIATION(p) llfx_bits(p,12,7)
#define C_VAR_BPM(p) llfx_bits(p,19,3)
#define C_VAR_TIME(p) llfx_bits(p,22,3)
#define C_VOLUME(p) llfx_bits(p,25,5)
#define C_DECAY(p) llfx_bits(p,30,7)
#define C_MIX(p) llfx_bits(p,37,7)
#define C_PITCH(p) llfx_bits(p,44,5)
#define C_PITCH_DECAY(p) llfx_bits(p,49,8)
#define C_FILTER(p) llfx_bits(p,57,1)
#define C_FREQ(p) llfx_bits(p,58,5)
#define C_WIDTH(p) llfx_bits(p,63,7)
#define C_INTERVAL_B(p) llfx_bits(p,70,3)
#define C_INTERVAL_T(p) llfx_bits(p,73,3)
#define C_OFFSET_B(p) llfx_bits(p,76,4)
#define C_OFFSET_T(p) llfx_bits(p,80,4)
#define C_GATE_B(p) llfx_bits(p,84,4)
#define C_GATE_T(p) llfx_bits(p,88,4)
#define C_CHANCE(p) llfx_bits(p,92,7)
#define C_SYNC(p) llfx_bits(p,99,1)
#define C_TRIGGER(p) llfx_bits(p,100,2)
#define C_TRIPLETS(p) llfx_bits(p,102,1)
#define C_HOLD(p) llfx_bits(p,103,1)
INLINE unsigned grid_ms(unsigned i) {
    if(i>=15) return i==15?800:i==16?1000:i==17?1500:2000;
    if(i<2) return i?8:5;
    return (i&1?15u:10u)<<((i-2)/2);
}
INLINE unsigned freq_hz(unsigned value) {
    volatile unsigned index=value;
    return (index<10?(index<5?(index<2?(index<1?80:100):(index<3?125:(index<4?160:200))):(index<7?(index<6?250:315):(index<8?400:(index<9?500:630)))):(index<15?(index<12?(index<11?800:1000):(index<13?1250:(index<14?1600:2000))):(index<18?(index<16?2500:(index<17?3150:4000)):(index<19?5000:(index<20?6300:8000)))));
}
INLINE unsigned interval_ms(unsigned index) { return 125u<<index; }
INLINE unsigned offset_ms(unsigned value) {
    volatile unsigned index=value;
    return (index<8?(index<4?(index<2?(index<1?0:25):(index<3?50:100)):(index<6?(index<5?125:250):(index<7?500:750))):(index<12?(index<10?(index<9?1000:1500):(index<11?2000:3000)):(index<14?(index<13?4000:5000):(index<15?6000:7000))));
}
INLINE unsigned gate_ms(unsigned value) {
    volatile unsigned index=value;
    return (index<8?(index<4?(index<2?(index<1?25:50):(index<3?75:100)):(index<6?(index<5?125:150):(index<7?200:250))):(index<12?(index<10?(index<9?300:400):(index<11?500:750)):(index<14?(index<13?1000:1250):(index<15?1500:2000))));
}

enum { NEAR=2560, HISTORY=38400, PAGE=16, POINTS=HISTORY/4+8,
       BANK=NEAR*2, WORDS=(BANK+POINTS/8*9+PAGE-1)/PAGE*PAGE,
       GROUPS=(WORDS/PAGE+31)/32, ROOTS=(GROUPS+31)/32 };
enum { MOMENTARY, LATCH, AUTO };
typedef struct { int sum, alternating, magnitude; } Band;
typedef struct {
    unsigned mode, time, triplets, grid, variation, var_rate, chance, filter;
    float quarter, interval, offset, gate, var_period;
    float mix, volume, decay, pitch, pitch_decay;
    float b0, a1, a2;
} Config;
typedef struct {
    int16_t live[WORDS], frozen[WORDS];
    uint32_t root[ROOTS], pages[GROUPS];
    unsigned head, anchor, pcm_head, pcm_anchor, active;
    Band group4[2];
    Config cfg;
    uint8_t previous[16], bpm, initialized, presses, cancel, blocked;
    unsigned length, left, span, chosen, variation_dirty, var_due;
    float phase, rate, pitch_acc, repeat_gain, grid_error;
    unsigned auto_left, gate_left, var_left;
    float auto_error, var_error;
    unsigned fade_left, fade_length;
    float fade_scale, engage, engage_step, volume_now, mix_now;
    unsigned ramp_left;
    int last_wet[2], fade_from[2];
    float filter_z[2][2];
    uint32_t variation_rng, chance_rng;
} Repeat;
_Static_assert(sizeof(Repeat)==64164,"LLFX state budget");

INLINE unsigned noise(uint32_t *state) {
    *state=*state*1664525u+1013904223u;
    return *state>>16;
}
INLINE unsigned next_length(float samples,float *error) {
    unsigned n=(unsigned)samples;
    *error+=samples-n;
    if (*error>=1.f) { *error-=1.f; ++n; }
    return n ? n : 1;
}
// Longer history uses an 8-bit sign/exponent/mantissa per lane. The recent
// ring keeps signed PCM16. No codec, hold or filtering touches the dry lane.
INLINE unsigned pack8(int pcm)
{
    unsigned mag = pcm < 0 ? (unsigned)(-pcm) : (unsigned)pcm;
    unsigned biased = (mag >> 10) + 32;
    unsigned exp = 26u - __builtin_clz(biased);
    if (exp > 7) exp = 7;
    unsigned rounded = (biased + (1u << exp)) >> (exp + 1);
    if (rounded == 32 && exp < 7) { ++exp; rounded = 16; }
    unsigned mant = rounded - 16;
    if (mant > 15) mant = 15;
    return (pcm < 0 ? 128u : 0u) | (exp << 4) | mant;
}

INLINE int unpack8(unsigned code)
{
    unsigned exp = (code >> 4) & 7;
    // Scale the eight exponent bands to the complete 24-bit input range.
    int v = (int)((((code & 15) + 16) << (exp + 1)) - 32) * 1024;
    return code & 128 ? -v : v;
}


INLINE unsigned saved(const Repeat *s, unsigned word)
{
    unsigned page = word / PAGE, group = page / 32;
    return (s->root[group / 32] & (1u << (group % 32))) &&
           (s->pages[group] & (1u << (page % 32)));
}

INLINE void preserve(Repeat *s, unsigned word)
{
    if (saved(s, word)) return;
    unsigned page = word / PAGE, group = page / 32, flag = 1u << (group % 32);
    if (!(s->root[group / 32] & flag)) {
        s->root[group / 32] |= flag;
        s->pages[group] = 0;
    }
    s->pages[group] |= 1u << (page % 32);
    unsigned first = page * PAGE;
    const int16_t *src = s->live + first;
    for (unsigned i = 0; i < PAGE; ++i) s->frozen[first+i] = src[i];
}

INLINE void store_live(Repeat *s, unsigned word, int value)
{
    if (s->active) preserve(s,word);
    s->live[word] = value;
}

INLINE int load_frozen(const Repeat *s, unsigned word)
{
    return (saved(s,word) ? s->frozen : s->live)[word];
}

// The cell average describes baseband audio. For a predominantly alternating
// input use its signed alternating average instead, retaining native polarity
// on reconstruction. Choose independently for each channel.
INLINE unsigned encode_band(const Band *b, unsigned shift, unsigned *high)
{
    int a = __builtin_abs(b->alternating);
    *high = a > __builtin_abs(b->sum) && a > b->magnitude/2;
    return pack8((*high ? b->alternating : b->sum) >> shift);
}

INLINE void write_point(Repeat *s, unsigned point, const Band bands[2])
{
    unsigned left_high, right_high;
    unsigned l = encode_band(&bands[0],2,&left_high);
    unsigned r = encode_band(&bands[1],2,&right_high);
    unsigned group = BANK + (point >> 3)*9, bit = point & 7;
    unsigned flags = (uint16_t)s->live[group+8];
    flags = (flags & ~(0x101u << bit)) | ((left_high | (right_high << 8)) << bit);
    store_live(s,group+bit,l | (r << 8));
    store_live(s,group+8,flags);
}

INLINE void record(Repeat *s, int l, int r)
{
    // Only the destructive sampler uses PCM24/16 history. Preserve the
    // graph input for the independent dry and live paths.
    l = l >= LLFX_FS ? LLFX_FS-1 : l < -LLFX_FS ? -LLFX_FS : l;
    r = r >= LLFX_FS ? LLFX_FS-1 : r < -LLFX_FS ? -LLFX_FS : r;
    unsigned pos=s->pcm_head, m=s->head;
    if (s->active) preserve(s,2*pos);
    s->live[2*pos] = l >> 8;
    s->live[2*pos+1] = r >> 8;
    for (unsigned ch=0; ch<2; ++ch) {
        int v = ch ? r : l;
        Band *b = &s->group4[ch];
        b->sum += v;
        b->alternating += (m & 1) ? -v : v;
        b->magnitude += __builtin_abs(v);
    }
    if ((m & 3) == 3) {
        write_point(s,m >> 2,s->group4);
        for (unsigned ch=0; ch<2; ++ch) s->group4[ch] = (Band){0};
    }
    s->pcm_head = pos+1 == NEAR ? 0 : pos+1;
    s->head = m+1 == POINTS*4 ? 0 : m+1;
}

INLINE void read_point(const Repeat *s, unsigned point, unsigned odd, int v[2])
{
    unsigned group = BANK + (point >> 3)*9, bit = point & 7;
    unsigned pair = (uint16_t)load_frozen(s,group+bit);
    unsigned flags = odd ? (uint16_t)load_frozen(s,group+8) >> bit : 0;
    int l=unpack8(pair & 255), r=unpack8(pair >> 8);
    v[0] = flags & 1 ? -l : l;
    v[1] = flags & 256 ? -r : r;
}

// Reconstruct a native sample from three neighbouring four-frame means.
INLINE int reconstruct(int a, int b, int c, float t)
{
    if (a == b || b == c) return b;
    float second = (a-2*b+c)*.5f, first = (c-a)*.5f;
    float v = (b-(15.f/192.f)*second) + t*(first+t*second);
    return v >= 8388607.f ? 8388607 : v <= -8388608.f ? -8388608 : (int)v;
}


// Fractional native read position. Far history reconstructs directly at
// fractional sub-cell phase instead of twice sampling the compressed cells.
INLINE void read_sample(const Repeat *s,int wet[2]) {
    unsigned i=(unsigned)s->phase;
    float fraction=s->phase-i;
    unsigned age=s->span-i;
    if (age<=NEAR) {
        unsigned pos=s->pcm_anchor+NEAR-age;
        if (pos>=NEAR) pos-=NEAR;
        unsigned word=pos*2;
        const int16_t *src=(saved(s,word)?s->frozen:s->live)+word;
        int l=src[0]*256, r=src[1]*256;
        if (fraction>0.f && age>1) {
            unsigned next=pos+1==NEAR?0:pos+1;
            const int16_t *n=(saved(s,next*2)?s->frozen:s->live)+next*2;
            l+=(int)((n[0]*256-l)*fraction);
            r+=(int)((n[1]*256-r)*fraction);
        }
        wet[0]=l;wet[1]=r;
    } else {
        unsigned pos=s->anchor+POINTS*4-age;
        if (pos>=POINTS*4) pos-=POINTS*4;
        unsigned k=pos>>2,sub=pos&3;
        int a[2],b[2],c[2];
        read_point(s,k?k-1:POINTS-1,pos&1,a);
        read_point(s,k,pos&1,b);
        read_point(s,k+1==POINTS?0:k+1,pos&1,c);
        float t=(sub+.5f+fraction)*.25f-.5f;
        wet[0]=reconstruct(a[0],b[0],c[0],t);
        wet[1]=reconstruct(a[1],b[1],c[1],t);
    }
}
INLINE float duration(const Config *c,unsigned grid) {
    if(c->time) return grid_ms(grid)*48.f;
    unsigned exponent=c->triplets?grid>>1:grid;
    float n=c->quarter*(float)(1u<<exponent)*(1.f/64.f);
    return c->triplets && !(grid&1)?n*(2.f/3.f):n;
}
INLINE unsigned choose_grid(Repeat *s) {
    const Config *c=&s->cfg;
    unsigned max=c->time?18:c->triplets?15:7, i=c->grid;
    if(!c->variation) return i;
    unsigned radius=c->variation; // Number of adjacent selectable grid steps.
    unsigned lo=i>radius?i-radius:0, hi=i+radius<max?i+radius:max;
    return lo+((noise(&s->variation_rng)*(hi-lo+1))>>16);
}
INLINE void seam(Repeat *s) {
    unsigned n=s->span/4;
    s->fade_length=s->fade_left=n<2?2:n>48?48:n;
    s->fade_scale=1.f/s->fade_length;
    s->fade_from[0]=s->last_wet[0];s->fade_from[1]=s->last_wet[1];
}
INLINE void ramp(Repeat *s,float target) {
    s->ramp_left=48;
    s->engage_step=(target-s->engage)*(1.f/48.f);
}
INLINE void stop(Repeat *s) {
    if(s->active) {s->active=0;ramp(s,0.f);}
    s->gate_left=0;
}
INLINE void next_repeat(Repeat *s,unsigned fresh) {
    Config *c=&s->cfg;
    if(fresh || s->variation_dirty || c->var_rate==0 || s->var_due) {
        s->chosen=choose_grid(s);
        s->variation_dirty=s->var_due=0;
    }
    s->length=s->left=next_length(duration(c,s->chosen),&s->grid_error);
    // Keep musical spacing exact even when the shared 800ms recorder
    // cannot supply a whole long division. Tile a power-of-two subfragment.
    unsigned span=s->length;
    while(span>HISTORY) span=(span+1)/2;
    s->span=span;
    s->phase=0.f;
    if(!fresh) {
        s->pitch_acc+=c->pitch_decay;
        if(s->pitch_acc>36.f) s->pitch_acc=36.f;
        if(s->pitch_acc<-36.f) s->pitch_acc=-36.f;
        s->repeat_gain*=c->decay;
        if(s->repeat_gain<.000001f) s->repeat_gain=0.f;
    }
    float pitch=c->pitch+s->pitch_acc;
    if(pitch>24.f) pitch=24.f;
    if(pitch<-24.f) pitch=-24.f;
    s->rate=exp2_control(pitch*(1.f/12.f));
    seam(s);
}
INLINE void capture(Repeat *s) {
    s->anchor=s->head;s->pcm_anchor=s->pcm_head;
    for(unsigned i=0;i<ROOTS;++i) s->root[i]=0;
    s->active=1;
    s->pitch_acc=0.f;s->repeat_gain=1.f;s->grid_error=.5f;
    s->var_error=.5f;s->var_left=0;s->var_due=0;
    s->filter_z[0][0]=s->filter_z[0][1]=s->filter_z[1][0]=s->filter_z[1][1]=0.f;
    next_repeat(s,1);
    if(s->cfg.var_period>0.f) s->var_left=next_length(s->cfg.var_period,&s->var_error);
    ramp(s,1.f);
}
INLINE float wet_filter(Repeat *s,unsigned ch,float x) {
    // RBJ band-pass, constant 0dB peak gain at center.
    float *z=s->filter_z[ch];
    float b=s->cfg.b0*x, y=b+z[0];
    z[0]=z[1]-s->cfg.a1*y;
    z[1]=-b-s->cfg.a2*y;
    return y;
}
INLINE void configure(Repeat *s,const uint8_t *p,unsigned bpm) {
    Config old=s->cfg,*c=&s->cfg;
    c->mode=C_TRIGGER(p);c->time=C_SYNC(p);c->triplets=C_TRIPLETS(p);
    c->grid=c->time?C_GRID_TIME(p):c->triplets?C_GRID_TRIP(p):C_GRID_BPM(p);
    c->variation=C_VARIATION(p);
    if(c->variation>15) c->variation=15;
    c->var_rate=c->time?C_VAR_TIME(p):C_VAR_BPM(p);
    c->quarter=2880000.f/bpm;
    c->var_period=c->var_rate<2?0.f:(c->time?24000.f:c->quarter)/(1u<<(c->var_rate-2));
    c->mix=C_MIX(p)*.01f;
    c->volume=exp2_control(((int)C_VOLUME(p)-12)*.1660964047f);
    c->decay=1.f-C_DECAY(p)*.01f;
    c->pitch=(int)C_PITCH(p)-12;
    c->pitch_decay=((int)C_PITCH_DECAY(p)-100)*.02f;
    c->chance=C_CHANCE(p);
    unsigned interval=c->time?C_INTERVAL_T(p):C_INTERVAL_B(p);
    c->interval=c->time?48.f*interval_ms(interval):c->quarter*.25f*(1u<<interval);
    c->offset=c->time?48.f*offset_ms(C_OFFSET_T(p)):c->quarter*.25f*C_OFFSET_B(p);
    c->gate=c->time?48.f*gate_ms(C_GATE_T(p)):c->quarter*.25f*(C_GATE_B(p)+1);
    if(c->gate>c->interval)c->gate=c->interval;
    if(c->offset>=c->interval)
        c->offset-=c->interval*(unsigned)(c->offset/c->interval);
    c->filter=C_FILTER(p);
    if(c->filter) {
        // Polynomial sin/cos over 0..pi/3; log width in octaves.
        float w=freq_hz(C_FREQ(p))*(6.28318530718f/48000.f);
        float w2=w*w;
        float si=w*(1.f+w2*(-1.f/6.f+w2*(1.f/120.f-w2/5040.f)));
        float co=1.f+w2*(-.5f+w2*(1.f/24.f-w2/720.f));
        float half_band=exp2_control(.125f+C_WIDTH(p)*.02875f);
        float alpha=.5f*si*(half_band-1.f/half_band);
        float norm=1.f/(1.f+alpha);
        c->b0=alpha*norm;c->a1=-2.f*co*norm;c->a2=(1.f-alpha)*norm;
        if(!old.filter) s->filter_z[0][0]=s->filter_z[0][1]=s->filter_z[1][0]=s->filter_z[1][1]=0.f;
    }
    if(!s->initialized || old.time!=c->time || old.triplets!=c->triplets || old.grid!=c->grid || old.variation!=c->variation)
        s->variation_dirty=1;
    if(!s->initialized || old.var_period!=c->var_period || old.var_rate!=c->var_rate) {
        s->var_error=.5f;s->var_left=c->var_period>0.f?next_length(c->var_period,&s->var_error):0;
        s->var_due=1;
    }
    unsigned offset_changed=c->time?C_OFFSET_T(p)!=C_OFFSET_T(s->previous):C_OFFSET_B(p)!=C_OFFSET_B(s->previous);
    if(!s->initialized || old.mode!=c->mode || old.time!=c->time || offset_changed) {
        stop(s);
        s->auto_error=.5f;
        s->auto_left=(unsigned)(c->offset+.5f);
        // Align the local Auto clock to the next quarter note when phase
        // is known, without pretending that the host provides bar position.
        if(!c->time && c->mode==AUTO) {
            float phase=llfx_beat_phase(p);
            if(phase>.001f) s->auto_left+=(unsigned)((1.f-phase)*c->quarter+.5f);
        }
    } else if(old.interval!=c->interval && old.interval>0.f) {
        s->auto_left=(unsigned)(s->auto_left*c->interval/old.interval+.5f);
        s->auto_error=.5f;
    }
    if(s->active && (old.filter!=c->filter || old.b0!=c->b0 || old.a1!=c->a1 || old.a2!=c->a2)) seam(s);
    if(!s->initialized) {s->volume_now=c->volume;s->mix_now=c->mix;}
    for(unsigned i=0;i<16;++i)s->previous[i]=p[i];
    s->bpm=bpm;
}
void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames) {
    Repeat *s=state;
    unsigned bpm=llfx_master_bpm(p);
    if(bpm<30 || bpm>250)bpm=120;
    unsigned cold=!s->initialized, changed=cold || s->bpm!=bpm;
    for(unsigned i=0;i<16;++i)changed|=s->previous[i]!=p[i];
    unsigned oldmode=s->cfg.mode;
    if(changed)configure(s,p,bpm);
    Config *c=&s->cfg;
    unsigned held=llfx_foot_held(p,LLFX_FOOT_UP);
    uint8_t presses=llfx_foot_presses(p,LLFX_FOOT_UP);
    unsigned events=(uint8_t)(presses-s->presses);
    unsigned cancel=s->cancel!=p[LLFX_HOLD_CANCEL];
    if(cold) {
        s->variation_rng=0xc651ab3bu;s->chance_rng=0x189ac71du;
        s->initialized=1;
    }
    if(cold || p[LLFX_RESET] || cancel || oldmode!=c->mode) {
        events=0;
        s->blocked=held;
        stop(s);
    }
    if(!held)s->blocked=0;
    s->presses=presses;s->cancel=p[LLFX_HOLD_CANCEL];
    if(c->mode==MOMENTARY) {
        if(held && !s->blocked) {if(!s->active)capture(s);}
        else stop(s);
    } else if(c->mode==LATCH && !s->blocked && (events&1u)) {
        if(s->active)stop(s);else capture(s);
    }
    for(unsigned i=0;i<frames;++i,pcm+=2) {
        if(c->mode==AUTO) {
            if(!s->auto_left) {
                s->auto_left=next_length(c->interval,&s->auto_error);
                if(c->chance && (c->chance==100 || noise(&s->chance_rng)*100u<(c->chance<<16))) {
                    capture(s);
                    s->gate_left=(unsigned)(c->gate+.5f);
                } else stop(s);
            }
            --s->auto_left;
            if(s->active && !s->gate_left)stop(s);
        }
        if(s->active) {
            if(!s->left)next_repeat(s,0);
            if(c->var_period>0.f && s->var_left && !--s->var_left) {
                s->var_due=1;s->var_left=next_length(c->var_period,&s->var_error);
            }
            int wet[2];
            read_sample(s,wet);
            s->phase+=s->rate;
            unsigned wrap=s->phase>=s->span;
            if(wrap)s->phase-=s->span;
            for(unsigned ch=0;ch<2;++ch) {
                float v=wet[ch]*s->repeat_gain;
                if(c->filter)v=wet_filter(s,ch,v);
                if(s->fade_left) v+=(s->fade_from[ch]-v)*(s->fade_left*s->fade_scale);
                s->last_wet[ch]=(int)v;
            }
            if(s->fade_left)--s->fade_left;
            --s->left;
            if(wrap && s->left)seam(s);
            if(c->mode==AUTO && s->gate_left)--s->gate_left;
        }
        record(s,pcm[0],pcm[1]);
        if(s->ramp_left) {
            s->engage+=s->engage_step;
            if(!--s->ramp_left)s->engage=s->active?1.f:0.f;
        }
        if(s->active || s->engage>0.f) {
            s->volume_now+=(c->volume-s->volume_now)*(1.f/48.f);
            s->mix_now+=(c->mix-s->mix_now)*(1.f/48.f);
            float a=s->engage;
            for(unsigned ch=0;ch<2;++ch) {
                float v=s->volume_now*(pcm[ch]+s->mix_now*(s->last_wet[ch]-pcm[ch]));
                pcm[ch]=llfx_audio_sample(pcm[ch]+a*(v-pcm[ch]));
            }
        } else {s->volume_now=c->volume;s->mix_now=c->mix;}
    }
}
