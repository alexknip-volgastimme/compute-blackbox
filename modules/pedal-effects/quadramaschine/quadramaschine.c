// SPDX-License-Identifier: GPL-3.0-or-later
#include "../pitch-grains.h"
#include "../../ettorebox/math.h"
#define YIN_CLASSIC_RANGE
#include "../polyharm/yin.h"

enum { VOICES=4, INPUT_RING=2208, FIR_RADIUS=12, PITCH_FILTER_RADIUS=10,
       CONTROL_HOP=48, VOICE_BITS=17, FIRST_VOICE=56, DRIVE_RAMP_FRAMES=240 };
enum { WET=0, DRY=7, DRIVE=13, SHAPE=20, FOLD=27, MODE=34, KEY=35,
       SCALE=39, DETUNE=43, GLIDE=49 };
enum { INTERVAL=0, VOL=6, PAN=12, MIX_UNITY=61, VOICE_UNITY=56 };

typedef struct {
    Grain heads;
    float left, right, pan_left, pan_right, ratio, pitch_mix, cutoff;
    float cents, glide_step;
    unsigned age, private_age, glide_left, alignment_shared;
    int interval;
    float kernel[PITCH_FILTER_RADIUS+1], previous, dc, last, output, join;
    // Only upward shifts need a separately band-limited pitch history.
    float history[INPUT_RING+WINDOW];
} Voice;

typedef struct {
    uint8_t previous_values[16];
    unsigned write, initialized, tracking, diatonic, tick;
    unsigned scale, key, note, pending, votes, attack, control_note, glide;
    float energy, dry, dry_target, wet, wet_target;
    unsigned drive_knob, ramp_left, active, leader[4];
    float pre, master, clip_mix, pre_target, master_target, mix_target;
    float pre_ratio, master_ratio, mix_step;
    float shape, fold, shape_target, fold_target, shape_step, fold_step;
    Yin yin;
    float input[INPUT_RING+WINDOW];
    Voice voice[VOICES];
} Quad;
_Static_assert(sizeof(Quad)==48036,"manifest state size");

INLINE float smooth(float a,float b,float step) { return a+(b-a)*step; }
INLINE float gain_db(unsigned value,unsigned unity)
{
    return value ? exp2_control(((int)value-(int)unity)*.166096405f) : 0.f;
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

// Shift relative to the scale anchor, never relative to instantaneous tuning.
INLINE int degree_shift(const Quad *s,int degree)
{
    unsigned mask=scale_mask(s->scale);
    int pc=(s->note+12-s->key)%12;
    int target=pc, direction=degree<0 ? -1 : 1;
    for (;degree;degree-=direction)
        do { target+=direction; } while (!(mask&(1u<<((target+36)%12))));
    return target-pc;
}

static __attribute__((noinline)) void track_pitch(Quad *s,float pitch,int attack)
{
    float glide=s->glide*.01f;
    if (!attack && s->note && __builtin_fabsf(pitch-s->note)<.55f+.30f*glide) {
        s->votes=0;
        return;
    }
    unsigned note=(unsigned)(pitch+.5f);
    unsigned mask=scale_mask(s->scale);
    if (!(mask&(1u<<((note+12-s->key)%12)))) {
        // Keep passing tones continuous. At a fresh attack choose the nearer degree.
        if (!attack && s->note && __builtin_fabsf(pitch-s->note)<1.f+.6f*glide) {
            s->votes=0;
            return;
        }
        int step=pitch<note ? -1 : 1;
        if (!(mask&(1u<<((note+12+step-s->key)%12)))) step=-step;
        note+=step;
    }
    if (s->pending!=note) { s->pending=note; s->votes=0; }
    if (attack || ++s->votes>=2+s->glide/30) {
        s->note=note;
        s->votes=0;
    }
}

INLINE void track_sample(Quad *s,float x)
{
    float period=yin_feed(&s->yin,x,0);
    if (period<0.f) return;
    if (s->yin.energy>8.f*s->energy) s->attack=2;
    s->energy=s->yin.energy;
    if (!period || s->yin.error>s->yin.energy*.28f) {
        s->votes=0;
        return;
    }
    float pitch=69.f+eb_logf((48000.f/440.f)/period)*17.31234f;
    track_pitch(s,pitch,s->attack && s->yin.error<s->yin.energy*.10f);
    if (s->attack) --s->attack;

}

INLINE int controls_changed(Quad *s,const uint8_t *p)
{
    unsigned changed=0;
    for (unsigned i=0;i<16;i+=4) {
        uint32_t old,new;
        __builtin_memcpy(&old,s->previous_values+i,4);
        __builtin_memcpy(&new,p+i,4);
        changed|=old^new;
        __builtin_memcpy(s->previous_values+i,&new,4);
    }
    return changed!=0;
}

static __attribute__((noinline)) void configure_drive(Quad *s,unsigned value,unsigned shape,unsigned fold,int cold)
{
    float a=shape*.01f,b=fold*.01f;
    if (!cold && value==s->drive_knob && a==s->shape_target && b==s->fold_target) return;
    s->shape_target=a;
    s->fold_target=b;
    if (cold || (!value && !s->drive_knob && !s->ramp_left)) {
        s->shape=a; s->fold=b;
        if (!cold) return;
    }
    s->shape_step=(a-s->shape)/DRIVE_RAMP_FRAMES;
    s->fold_step=(b-s->fold)/DRIVE_RAMP_FRAMES;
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

static __attribute__((noinline)) void controls(Quad *s,const uint8_t *p,int cold)
{
    configure_drive(s,llfx_bits(p,DRIVE,7),llfx_bits(p,SHAPE,7),llfx_bits(p,FOLD,7),cold);
    unsigned key=llfx_bits(p,KEY,4), scale=llfx_bits(p,SCALE,4);
    if (key!=s->key || scale!=s->scale) s->note=s->pending=s->votes=0;
    s->diatonic=llfx_bits(p,MODE,1);
    s->glide=s->diatonic ? llfx_bits(p,GLIDE,7) : 0;
    s->key=key;
    s->scale=scale;
    s->dry_target=gain_db(llfx_bits(p,DRY,6),MIX_UNITY);
    s->wet_target=gain_db(llfx_bits(p,WET,7),MIX_UNITY);
    if (cold) { s->dry=s->dry_target; s->wet=s->wet_target; }
    unsigned active=0,count=0;
    for (unsigned i=0;i<VOICES;++i) {
        unsigned n=llfx_bits(p,FIRST_VOICE+i*VOICE_BITS,6);
        if (n) { active|=1u<<i; ++count; }
    }
    unsigned previous=s->active;
    s->active=active;
    unsigned tracking=active && s->diatonic;
    if (tracking!=s->tracking) {
        yin_reset(&s->yin);
        s->energy=0.f;
        s->note=s->pending=s->votes=s->attack=0;
    }
    s->tracking=tracking;
    float spread=llfx_bits(p,DETUNE,6);
    unsigned rank=0;
    for (unsigned i=0;i<VOICES;++i) if (active&(1u<<i)) {
        Voice *v=&s->voice[i];
        unsigned b=FIRST_VOICE+i*VOICE_BITS;
        int st=(int)llfx_bits(p,b,6)-25;
        v->interval=s->diatonic ? (st*7+(st<0 ? -6 : 6))/12 : st;
        v->cents=count<2 ? 0.f : spread*(2.f*rank/(count-1)-1.f);
        ++rank;
        float gain=exp2_control(((int)llfx_bits(p,b+VOL,6)-VOICE_UNITY)*.166096405f);
        float pan=llfx_bits(p,b+PAN,5)*.05f;
        v->pan_left=gain*eb_sqrtf(1.f-pan);
        v->pan_right=gain*eb_sqrtf(pan);
        if (cold) { v->left=v->pan_left; v->right=v->pan_right; }
        // Identical voices use one pair of heads, filter and shaper. Fade
        // between paths on a live split or join, retaining individual pans.
        unsigned leader=i;
        if (!spread) for (unsigned j=0;j<i;++j)
            if ((active&(1u<<j)) && s->voice[j].interval==v->interval) { leader=j; break; }
        if ((previous&(1u<<i)) && leader==i && s->leader[i]!=i && !v->age) {
            // Split a unison pair at the current phase and ratio. The shared
            // input covers the new filter's warmup. Keep this voice's pan.
            Voice *from=&s->voice[s->leader[i]];
            v->heads.phase=from->heads.phase;
            v->heads.offset[0]=from->heads.offset[0];
            v->heads.offset[1]=from->heads.offset[1];
            v->heads.inc=0.f;
            v->pitch_mix=from->pitch_mix;
            v->ratio=from->ratio;
            v->previous=from->previous;
            v->last=from->last;
            v->dc=from->dc;
            v->age=1;
        }
        if (leader!=s->leader[i]) v->join=0.f;
        s->leader[i]=leader;
    }
    // A removed leader may still be needed by a splitting voice above.
    for (unsigned mask=previous&~active;mask;mask&=mask-1) {
        Voice *v=&s->voice[__builtin_ctz(mask)];
        v->age=v->private_age=v->heads.step=v->heads.pending=0;
        v->previous=v->last=v->dc=v->left=v->right=v->join=0.f;
        v->heads.phase=v->heads.offset[0]=v->heads.offset[1]=0.f;
    }
}

static __attribute__((noinline)) void update_voice(Quad *s,Voice *v)
{
    int pitch=s->diatonic ? (s->note ? degree_shift(s,v->interval) : 0) : v->interval;
    float semi=pitch+v->cents*.01f;
    float target=exp2_control(semi*(1.f/12.f));
    if (target!=v->heads.inc || !v->age) {
        v->heads.inc=target;
        v->glide_left=v->age ? (s->diatonic ? 192+12*s->glide : 1152) : 0;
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

INLINE float filtered_input(Voice *v,const float *center,int retune)
{
    // Reject unchanged bandwidth without a divide; set_cutoff applies the
    // exact threshold within the guard band.
    if (!v->cutoff || (retune && __builtin_fabsf(.46f-v->cutoff*v->ratio)>=.00024f*v->ratio)) set_cutoff(v,v->ratio);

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

INLINE float run_voice(Quad *s,Voice *v,unsigned w,float input,int retune)
{
    if (v->glide_left) {
        if (--v->glide_left) v->ratio+=v->glide_step;
        else v->ratio=v->heads.inc;
    }
    int shifting=__builtin_fabsf(v->ratio-1.f)>1.e-5f || v->heads.inc!=1.f;
    v->pitch_mix=v->age ? smooth(v->pitch_mix,shifting ? 1.f : 0.f,.016f) : shifting;

    if (!shifting && v->pitch_mix<=.0001f) {
        v->private_age=v->heads.step=v->heads.pending=0;
        v->age=1;
        return input;
    }
    int shared=v->ratio<=1.f;
    if (!shared) {
        const float *center=s->input+(w<WINDOW ? w+INPUT_RING : w)-FIR_RADIUS;
        v->history[w]=filtered_input(v,center,retune);
        if (w<WINDOW) v->history[w+INPUT_RING]=v->history[w];
        if (v->private_age<INPUT_RING) ++v->private_age;
    } else v->private_age=0;
    Grain *g=&v->heads;
    float inc=(1.f-v->ratio)*POLY_PITCH_INV_WIDTH;
    const float *source=shared ? s->input : v->history;
    unsigned capacity=INPUT_RING;
    unsigned cursor=w;
    if (g->pending && v->alignment_shared!=(unsigned)shared) g->pending=g->step=0;
    v->alignment_shared=shared;
    unsigned guard=shared ? FIR_RADIUS : 0;
    unsigned guide=(cursor<guard ? cursor+capacity : cursor)-guard;
    PitchHeads h=pitch_heads_ring(g,shared || v->private_age==INPUT_RING ? source : 0,capacity,guide,POLY_PITCH_WIDTH,inc);
    float a, b;
    if (!shared && v->private_age<INPUT_RING) {
        // At a live edit, the shared ring covers the time before the
        // private FIR started. Blend across its oldest valid samples.
        float wa=(v->private_age-h.first-2*FIR_RADIUS-2)*(1.f/48.f);
        float wb=(v->private_age-h.second-2*FIR_RADIUS-2)*(1.f/48.f);
        a=wa>=1.f ? read_head(source,w,INPUT_RING,h.first) :
            read_head(s->input,w,INPUT_RING,h.first+FIR_RADIUS);
        b=wb>=1.f ? read_head(source,w,INPUT_RING,h.second) :
            read_head(s->input,w,INPUT_RING,h.second+FIR_RADIUS);
        if (wa>0.f && wa<1.f) a=smooth(a,read_head(source,w,INPUT_RING,h.first),wa);
        if (wb>0.f && wb<1.f) b=smooth(b,read_head(source,w,INPUT_RING,h.second),wb);
    } else {
        a=read_head(source,cursor,capacity,h.first+guard);
        b=read_head(source,cursor,capacity,h.second+guard);
    }

    v->age=1;
    return smooth(input,smooth(b,a,h.gain),v->pitch_mix);
}

// Alternate the slope every two units. Compress the folder input softly
// before wrapping to bound the number of crossings at +48 dB.
INLINE float distort(float x,float shape,float fold)
{
    if (x<0.f) x*=1.f-.995f*shape;
    float y=x>1.f ? 1.f : x< -1.f ? -1.f : x;
    if (fold>0.f) {
        float z=__builtin_fabsf(x)*(1.f+3.f*fold);
        z=z/(1.f+z*.064f)+1.f;
        z-=4.f*(int)(z*.25f);
        float triangle=1.f-__builtin_fabsf(z-2.f);
        y=smooth(y,x<0.f ? -triangle : triangle,fold);
    }
    return y;
}

INLINE float drive_voice(Quad *s,Voice *v,float sample)
{
    // Two phases per sample and a [1 2 1]/4 decimator.
    float x=sample*s->pre;
    float mid=distort(.5f*(v->previous+x),s->shape,s->fold);
    float now=distort(x,s->shape,s->fold);
    float wet=(v->last+2.f*mid+now)*.25f;
    v->previous=x;
    v->last=now;
    v->dc+=.001f*(wet-v->dc);
    return smooth(sample,(wet-v->dc)*s->master,s->clip_mix);
}

void llfx_process(void *state,const uint8_t *port,int32_t *pcm,unsigned frames)
{
    Quad *s=state;
    const uint8_t *p=llfx_parameter_data(port);
    int cold=!s->initialized, changed=controls_changed(s,p);
    if (cold || changed) {
        controls(s,p,cold);
        s->initialized=1;
    }
    unsigned active=s->active;
    const int32_t *raw=s->tracking ? llfx_raw_input(port) : 0;
    unsigned w=s->write;
    for (unsigned i=0;i<frames;++i,pcm+=2) {
        if (raw) {
            int32_t x=llfx_raw_input_sample(raw,i,0)+llfx_raw_input_sample(raw,i,1);
            track_sample(s,x*(1.f/16777216.f));
        }
        float input=llfx_mono(pcm)*(1.f/8388608.f);
        s->input[w]=input;
        if (w<WINDOW) s->input[w+INPUT_RING]=input;
        int retune=!s->tick || (!i && (changed || cold));
        int repitch=(!i && (changed || cold)) || (retune && s->control_note!=s->note);
        if (retune) s->control_note=s->note;
        unsigned driven=s->drive_knob || s->ramp_left;
        if (s->ramp_left) {
            if (--s->ramp_left) {
                s->pre*=s->pre_ratio; s->master*=s->master_ratio; s->clip_mix+=s->mix_step;
                s->shape+=s->shape_step; s->fold+=s->fold_step;
            } else {
                s->pre=s->pre_target; s->master=s->master_target; s->clip_mix=s->mix_target;
                s->shape=s->shape_target; s->fold=s->fold_target;
                if (!s->drive_knob) {
                    driven=0;
                    for (unsigned k=0;k<VOICES;++k) {
                        Voice *v=&s->voice[k];
                        v->previous=v->last=v->dc=0.f;
                    }
                }
            }
        }
        float left=0.f,right=0.f;
        for (unsigned mask=active; mask; mask&=mask-1) {
            unsigned k=__builtin_ctz(mask);
            Voice *v=&s->voice[k];
            unsigned leader=s->leader[k];
            float signal=s->voice[leader].output;
            if (leader==k || v->age) {
                if (repitch || !v->age) update_voice(s,v);
                float wet=run_voice(s,v,w,input,retune);
                v->output=driven ? drive_voice(s,v,wet) : wet;
                if (leader==k) signal=v->output;
                else {
                    v->join+=1.f/1024.f;
                    signal=smooth(v->output,signal,v->join);
                    if (v->join>=1.f) v->age=v->private_age=v->heads.step=v->heads.pending=0;
                }
            }
            v->left=smooth(v->left,v->pan_left,.0125f);
            v->right=smooth(v->right,v->pan_right,.0125f);
            left+=signal*v->left;
            right+=signal*v->right;
        }
        s->dry=smooth(s->dry,s->dry_target,.0125f);
        s->wet=smooth(s->wet,s->wet_target,.0125f);
        pcm[0]=pcm24(left*s->wet*8388608.f+pcm[0]*s->dry);
        pcm[1]=pcm24(right*s->wet*8388608.f+pcm[1]*s->dry);
        s->tick=s->tick+1==CONTROL_HOP ? 0 : s->tick+1;
        if (++w==INPUT_RING) w=0;
    }
    s->write=w;
}
