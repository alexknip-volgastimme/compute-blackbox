// SPDX-License-Identifier: GPL-3.0-only
// Derived from TNMSCHN ALPHA (Pocket Synth POLY mode, isod89 contributors,
// upstream e5934968ec6c397958a5b099883f250e8934672f).
// POLY24: 24 kHz streaming spectral waveshaper, optional tracked oscillator
// release, staggered all-pass drift, 48 kHz resonant VCF. No audio buffers.
#include "dsp.h"
#include "levels.h"
enum { NB=24 };
#define P_DRIVE(data) llfx_bits(data,0,7)
#define P_FUNDAMENTAL(data) llfx_bits(data,7,7)
#define P_SUB(data) llfx_bits(data,14,7)
#define P_OCT_UP(data) llfx_bits(data,21,7)
#define P_Q(data) llfx_bits(data,28,6)
#define P_FLATTEN(data) llfx_bits(data,34,7)
#define P_ATTACK(data) llfx_bits(data,41,11)
#define P_TAKEOVER(data) llfx_bits(data,52,7)
#define P_RELEASE(data) llfx_bits(data,59,14)
#define P_DRIFT(data) llfx_bits(data,73,7)
#define P_DRIFT_RATE(data) llfx_bits(data,80,7)
#define P_CHAOS(data) llfx_bits(data,87,7)
#define P_DRIFT_WAVE(data) llfx_bits(data,94,2)
#define P_FILTER(data) llfx_bits(data,96,3)
#define P_POSITION(data) llfx_bits(data,99,1)
#define P_CUTOFF(data) llfx_bits(data,100,7)
#define P_RESONANCE(data) llfx_bits(data,107,7)
#define P_ENV_AMOUNT(data) llfx_bits(data,114,9)
#define P_ENV_SENS(data) llfx_bits(data,123,6)
#define P_ENV_ATTACK(data) llfx_bits(data,129,9)
#define P_ENV_DECAY(data) llfx_bits(data,138,11)
#define P_LFO_SYNC(data) llfx_bits(data,149,5)
#define P_LFO_RATE(data) llfx_bits(data,154,7)
#define P_LFO_DEPTH(data) llfx_bits(data,161,7)
#define P_LFO_WAVE(data) llfx_bits(data,168,3)
#define P_DRY(data) llfx_bits(data,171,7)
#define P_WET(data) llfx_bits(data,178,7)
#define P_TRANS_RELEASE(data) llfx_bits(data,185,5)
#define P_TRANS_DELAY(data) llfx_bits(data,190,10)
#define P_TRANS_TIME(data) llfx_bits(data,200,14)
typedef struct { float b0,a1,a2,w,nominal,offset; } Coeff;
typedef struct {
    Coeff c;
    float z1,z2,env,prev,inv,ff,lastout;
    float lift,lift_gain,artgain,apz,apa,driftprev,rand0,rand1;
    // Freeze ref at tail entry for the reattack gate. Tracking resumes
    // with a fresh reference when the oscillator releases the band.
    float ref,period,lastfrac,osc,inc,tailamp,mix,minenv;
    float trans_inc,apz2,noise_phase,noise0,noise1,fund_weight;
    uint16_t age,artage,trans_ticks,qualify;
    uint8_t valid,tail,holding;
    unsigned seed;
} Band;
typedef struct { float s1,s2; } SVF;
typedef struct {
    Band b[NB]; LlfxLevels levels;
    SVF f1,f2;
    float input_pair,wet_now,dc_x,dc_y,band_peak;
    float qinv,drive,sub,up,flatten,attack_inv,relcoef,drift,drate,chaos,dphase;
    float takeover,release_fade,fundamental,noise_step;
    float cutoff,res,envamt,envsens,eattack,edecay,env,envpeak,lrate,ldepth,lphase,lheld;
    float coeff_res,g,k,ga,gb,gc,ha,hb,hc,cut_smooth,wetfade,res_sat;
    unsigned phase,tick,init,q,qindex,qpass,attack,release,dwave,filter,position;
    unsigned lwave,lfo_tick,seed,filter_req,position_req,bank_only,clear_tails;
    float trans_octaves,trans_ratio,trans_time_inv;
    unsigned trans_delay_ticks,trans_time_ticks;
    unsigned fund_index,fund_pending,fund_count,take_ticks;
    uint32_t keys[7];
} State;
_Static_assert(sizeof(State)==4104,"POLY24 manifest state size");
INLINE float clip(float x,float lo,float hi) {return __builtin_fminf(__builtin_fmaxf(x,lo),hi);}
INLINE float ab(float x) {return __builtin_fabsf(x);}
INLINE float wrap(float x) {return x-(int)x;}
INLINE float sine(float p) {float y=lfo_sin(p);return y+.225f*(y*ab(y)-y);}
INLINE float rnd(unsigned *s) {
    unsigned x=*s;if(!x)x=0x9e3779b9u;
    x^=x<<13;x^=x>>17;x^=x<<5;*s=x;
    return (float)(x&65535u)*(2.f/65535.f)-1.f;
}
INLINE float cubic(float x) {x=clip(x,-1.5f,1.5f);return x-.148148148f*x*x*x;}
INLINE float wave(float p,unsigned w,float held) {
    if(w==1)return 1.f-4.f*ab(p-.5f);
    if(w==2)return p<.5f?1.f:-1.f;
    if(w==3)return 2.f*p-1.f;
    if(w==4)return 1.f-2.f*p;
    if(w==5)return held;
    return sine(p);
}
INLINE void coeff(Coeff *c,float q) {
    float w=c->w,w2=w*w;
    float sn=w*(1.f+w2*(-1.f/6.f+w2*(1.f/120.f-w2/5040.f)));
    float cs=1.f+w2*(-.5f+w2*(1.f/24.f-w2/720.f));
    float a=sn*q, inv=1.f/(1.f+a);
    c->b0=a*inv;c->a1=-2.f*cs*inv;c->a2=(1.f-a)*inv;
}
INLINE void art(Band *b,float peak,float attack_inv) {
    if(b->artage&&(b->env<.00008f||b->env<.005f*peak)) {
        b->artage=0;b->artgain=0.f;
    }
    if(!b->artage) {
        if(b->env<.00015f||b->env<.01f*peak)return;
        b->artage=1;
    }
    b->artgain=clip((b->artage-1)*attack_inv,0.f,1.f);
    if(b->artage<6001u)++b->artage;
}
// Positive zero crossings are measured before drift and shaping.
// Accept only repeatable periods near the band center. Fractional crossing
// interpolation avoids integer-sample tuning error.
INLINE void track(Band *b,const Coeff *c,float y,float peak) {
    if(b->age<1024u)++b->age;
    if(y>=0.f&&b->prev<0.f) {
        if(b->env>.0002f&&b->env>.012f*peak) {
            float frac=y/(y-b->prev);
            float per=(float)b->age+b->lastfrac-frac;
            if(per>.70f*c->nominal&&per<1.43f*c->nominal) {
                if(b->period>0.f&&ab(per-b->period)<.07f*b->period) {
                    b->period+=.25f*(per-b->period);
                    if(b->valid<8u)++b->valid;
                    if(b->valid>=3u && b->mix>0.f)b->inc=1.f/b->period;
                } else {b->period=per;b->valid=1;}
            } else b->valid=0;
            b->lastfrac=frac;
        }
        b->age=0;
    }
}
INLINE float drift_sample(State *s,Band *b,const Coeff *c,float x,unsigned update) {
    if(update) {
        float p=wrap(s->dphase+c->offset);
        float m=0.f;
        if(s->dwave==2) {
            if(p<b->driftprev){b->rand0=b->rand1;b->rand1=rnd(&b->seed);}
            m=b->rand0+(b->rand1-b->rand0)*p*p*(3.f-2.f*p);
        } else if(s->dwave!=3) m=wave(p,s->dwave,0.f);
        b->driftprev=p;
        // Independent band-limited random phase motion. RATE sets its
        // bandwidth; CHAOS increases bandwidth and replaces coherent LFO
        // motion with independent random motion, not additive audio noise.
        if(s->chaos>0.f||s->dwave==3) {
            float np=b->noise_phase+s->noise_step*(.8f+.4f*c->offset);
            if(np>=1.f){np-=1.f;b->noise0=b->noise1;b->noise1=rnd(&b->seed);}
            b->noise_phase=np;
            float n=b->noise0+(b->noise1-b->noise0)*np;
            if(s->dwave==3)m=n;
            else m+=s->chaos*(n-m);
        }
        // Sweep pole distance more deeply and cascade a second all-pass
        // at high depth. Keep both lattices stable at every control value.
        float q=1.f+.98f*s->drift*m;
        float t=clip(.5f*c->w*q*q,.0001f,.55f);
        float a=clip(1.f-2.f*t*(1.f-t+t*t),.10f,.9997f);
        b->apa+=.35f*(a-b->apa);
    }
    float old=b->apz,d=b->apa*(old-x);
    b->apz=x+d;
    float y=old+d;
    old=b->apz2;d=b->apa*(old-y);
    b->apz2=y+d;
    return y+s->drift*((old+d)-y);
}
// The reciprocal is needed only by a sounding or crossfading oscillator.
INLINE void release_gate(State *s,Band *b,const Coeff *c,float previous_peak) {
    if(!b->tail) {
        b->ref+=(b->env-b->ref)*(b->env>b->ref?.12f:.002f);
        // Zero takeover waits for a sustained fall. At halfway the settled
        // sustain qualifies; at maximum a stable tracked period is enough.
        float threshold=.55f+s->takeover;
        if(b->valid>=3u&&b->ref>.0004f&&b->ref>.015f*previous_peak&&
           b->age<2.f*c->nominal&&
           (s->takeover>=1.f||b->env<threshold*b->ref)) {
            if(++b->qualify>=s->take_ticks) {
                b->tail=1;b->inc=1.f/b->period;b->tailamp=b->env;
                b->holding=s->takeover>0.f&&b->env>.60f*b->ref;
                b->minenv=b->env;b->qualify=0;
                b->osc=wrap(((float)b->age+b->lastfrac)*b->inc);
                b->trans_ticks=0;b->trans_inc=b->inc;
            }
        } else b->qualify=0;
    } else if(b->holding) {
        // Early takeover is a sustain voice, not a release timer. Follow
        // the live envelope and tracked pitch until actual note decay.
        b->ref+=(b->env-b->ref)*(b->env>b->ref?.12f:.002f);
        b->tailamp+=.12f*(b->env-b->tailamp);
        if(s->takeover==0.f||
           (b->valid<3u&&b->env>.65f*b->ref&&b->age<2.f*c->nominal)) {
            b->tail=b->holding=0;b->qualify=0;
            b->trans_inc=b->inc;
        } else if(b->env<.55f*b->ref||b->age>=2.f*c->nominal) {
            if(++b->qualify>=24u) {
                b->holding=0;b->minenv=b->env;b->qualify=0;
                b->trans_ticks=0;b->trans_inc=b->inc;
            }
        } else b->qualify=0;
    } else {
        if(b->env<b->minenv)b->minenv=b->env;
        if(b->env>.0002f&&b->env>.28f*b->ref&&
           b->env>1.8f*b->minenv) {
            b->tail=0;b->ref=b->env;b->valid=0;b->qualify=0;
        }
    }
}
// A band reaches this control tick every eight samples at 24 kHz (3 kHz).
// Age is independent of amplitude decay. Preserve the unshifted tracked
// increment for retracking and the old, bit-identical neutral path.
INLINE void release_trans_tick(State *s,Band *b) {
    unsigned age=b->trans_ticks;
    if(s->trans_octaves!=0.f) {
        if(age<s->trans_delay_ticks)b->trans_inc=b->inc;
        else {
            unsigned elapsed=age-s->trans_delay_ticks;
            if(elapsed>=s->trans_time_ticks)b->trans_inc=b->inc*s->trans_ratio;
            else {
                float t=elapsed*s->trans_time_inv;
                // Ease out in semitones, not in Hz.
                b->trans_inc=b->inc*exp2_control(s->trans_octaves*t*(2.f-t));
            }
        }
    }
    // Maximum selectable delay + glide = 11 s at 3 kHz.
    if(age<33000u)++b->trans_ticks;
}
INLINE float analyze(Band *b,float x) {
    const Coeff *c=&b->c;
    float v=c->b0*x,y=v+b->z1;
    b->z1=b->z2-c->a1*y;b->z2=-v-c->a2*y;
    float a=ab(y);
    b->env+=(a-b->env)*(a>b->env?.0369f:.003684f);
    return y;
}
INLINE void sub_phase(Band *b,float u) {
    if(u>=0.f && b->lastout<0.f)b->ff=b->ff>0.f?-1.f:1.f;
    b->lastout=u;
}
// Select the lowest persistent local spectral maximum, rather than the
// lowest nonzero band (which would select filter leakage). Existing bank
// signals are used directly; no added oscillator, pitch shift or SUB change.
INLINE void fundamental_tick(State *s,float peak) {
    unsigned candidate=NB;
    float threshold=__builtin_fmaxf(.00015f,.08f*peak);
    for(unsigned j=0;j<NB;++j) {
        float e=s->b[j].env;
        if(e>=threshold&&(j==0||e>=s->b[j-1].env)&&
           (j==NB-1||e>=s->b[j+1].env)){candidate=j;break;}
    }
    if(candidate!=s->fund_pending){s->fund_pending=candidate;s->fund_count=1;}
    else if(s->fund_count<3u)++s->fund_count;
    if(s->fund_count>=3u)s->fund_index=candidate;
}
INLINE float half(State *s,float x,int bank_only) {
    if(s->clear_tails) {
        s->clear_tails=0;
        for(unsigned j=0;j<NB;++j) {
            Band *b=&s->b[j];
            b->tail=b->valid=b->holding=0;
            b->age=b->qualify=b->trans_ticks=0;
            b->mix=b->tailamp=b->ref=b->period=b->lastfrac=0.f;
        }
    }
    if(s->qpass&&!(s->tick&7u)) {
        unsigned j=s->qindex;coeff(&s->b[j].c,s->qinv);
        if(++s->qindex==NB){s->qindex=0;s->qpass=0;}
    }
    const unsigned tick=s->tick;
    const float previous_peak=s->band_peak, drive=s->drive, sub=s->sub, up=s->up;
    const float flatten=s->flatten, drift=s->drift, attack_inv=s->attack_inv;
    const unsigned attack=s->attack, release=s->release;
    if(drift>0.f) {
        s->dphase+=s->drate;
        if(s->dphase>=1.f)s->dphase-=1.f;
    }
    float peak=0.f,sum=0.f;
    // With no articulation or lift, each band can run straight through.
    // Keep the histories needed when enabling RELEASE, FLATTEN or SUB.
    if(bank_only) {
        for(unsigned j=0;j<NB;++j) {
            Band *b=&s->b[j];
            float y=analyze(b,x);
            peak=__builtin_fmaxf(peak,b->env);
            b->prev=y;
            if(!((tick+j)&7u)) {
                b->inv=b->env>1.e-5f?1.f/(1.6f*b->env):0.f;
                b->lift+=.12f*(0.f-b->lift);
            }
            if(b->env<1.e-5f)continue;
            float u=b->prev*b->inv;
            sub_phase(b,u);
            sum+=cubic(drive*u)*b->env;
        }
        s->band_peak=peak;++s->tick;
        return 8.f*sum;
    }
    for(unsigned j=0;j<NB;++j) {
        Band *b=&s->b[j];Coeff *c=&b->c;
        float y=analyze(b,x);
        peak=__builtin_fmaxf(peak,b->env);
        if(release && (!b->tail||b->holding))track(b,c,y,previous_peak);
        b->prev=y;
    }
    if(s->fundamental>0.f&&!(tick&127u))fundamental_tick(s,peak);
    // Each control tick visits three bands. The other 21 use the
    // previously held inverse, articulation, release gate and lift.
    for(unsigned j=(-tick)&7u;j<NB;j+=8) {
        Band *b=&s->b[j];Coeff *c=&b->c;
        b->inv=b->env>1.e-5f?1.f/(1.6f*b->env):0.f;
        if(flatten>0.f&&b->env>.0001f&&b->inv>0.f) {
            float ratio=1.6f*b->inv*previous_peak;
            float t=clip(ratio-1.f,0.f,3.f);
            if(ratio>4.f)t*=clip((12.f-ratio)*.125f,0.f,1.f);
            t*=clip((b->env-.0001f)*3333.3333f,0.f,1.f);
            b->lift+=.12f*(t-b->lift);
        } else b->lift+=.12f*(0.f-b->lift);
        b->lift_gain=1.f+flatten*b->lift;
        if(attack)art(b,previous_peak,attack_inv);
        if(s->fundamental>0.f)
            b->fund_weight+=.018f*((j==s->fund_index?1.f:0.f)-b->fund_weight);
        if(release) {
            release_gate(s,b,c,previous_peak);
            if(b->tail&&!b->holding)release_trans_tick(s,b);
        }
    }
    for(unsigned j=0;j<NB;++j) {
        Band *b=&s->b[j];Coeff *c=&b->c;
        unsigned update=((tick+j)&7u)==0;
        float amplitude=b->env;
        float u=b->prev*b->inv;
        // Disabling RELEASE has already cleared the tail and its fade.
        if(b->tail||b->mix>0.f) {
            if(b->tail)b->mix+=s->release_fade*(1.f-b->mix);
            else {
                b->mix+=.008f*(0.f-b->mix);
                if(b->mix<.0001f)b->mix=0.f;
            }
            b->osc+=s->trans_octaves!=0.f&&!b->holding?b->trans_inc:b->inc;
            if(b->osc>=1.f)b->osc-=1.f;
            u+=b->mix*(sine(b->osc)-u);
            amplitude+=b->mix*(b->tailamp-amplitude);
            if(!b->holding)b->tailamp*=s->relcoef;
            if(b->tailamp<.000001f) {
                b->tailamp=0.f;
                if(b->tail){b->tail=b->holding=0;b->valid=0;b->qualify=0;b->ref=b->env;}
            }
        }
        if(s->fundamental>0.f)
            sum+=2.f*s->fundamental*b->fund_weight*b->prev;
        if(amplitude<1.e-5f)continue;
        if(drift>0.f)u=drift_sample(s,b,c,u,update);
        sub_phase(b,u);
        float o=cubic(drive*u);
        o+=sub*b->ff;
        o+=up*(2.f*ab(u)-.9f);
        amplitude*=b->lift_gain;
        if(attack)amplitude*=b->artgain+(1.f-b->artgain)*b->mix;
        sum+=o*amplitude;
    }
    s->band_peak=peak;++s->tick;
    return 8.f*sum;
}
INLINE float ratep(unsigned v,float lo,float slope){return lo*exp2_control(v*slope);}
INLINE float envpole(float ms){return 1.f-exp2_control(-.96179669f/ms);}
INLINE void filter_coeff(State *s) {
    float x=clip(s->cut_smooth,30.f,12000.f)*(.00006544984695f),x2=x*x;
    float g=x*(1.f+x2*(.3333333333f+x2*(.1333333333f+x2*(.053968254f+x2*.0218694885f))));
    s->coeff_res=s->res;s->g=g;s->k=1.41421356f-1.33421356f*s->res;
    s->ga=1.f/(1.f+g*(g+s->k));s->gb=g*s->ga;s->gc=g*s->gb;
    if(s->filter==2) {
        s->ha=1.f/(1.f+g*(g+1.41421356f));s->hb=g*s->ha;s->hc=g*s->hb;
    }
}
INLINE float sv(SVF *f,float x,float a,float b,float c,float k,float g,float sat,unsigned type) {
    // TPT SVF; bounded feedback and input for high graph headroom.
    x=clip(x,-8.f,8.f);
    float v=x-f->s2, bp=a*f->s1+b*v,lp=f->s2+b*f->s1+c*v;
    // At high resonance introduce a cubic dissipative term in the
    // resonant loop, not an output clipper. Estimate the additional
    // positive damping from the linear predictor, then solve the TPT
    // step with that damping. This keeps both integrators consistent.
    // The knee is bounded; low levels retain the linear resonance.
    if(sat>0.f) {
        float damping=sat*clip(2.f*bp*bp,0.f,1.f);
        bp=bp/(1.f+b*damping);
        lp=f->s2+g*bp;
        k+=damping;
    }
    f->s1=clip(2.f*bp-f->s1,-16.f,16.f);f->s2=clip(2.f*lp-f->s2,-16.f,16.f);
    if(type==3)return bp;
    if(type==4)return x-k*bp-lp;
    return lp;
}
INLINE float vcf(State *s,float x) {
    float y=sv(&s->f1,x,s->ga,s->gb,s->gc,s->k,s->g,s->res_sat,s->filter);
    if(s->filter==2)y=sv(&s->f2,y,s->ha,s->hb,s->hc,1.41421356f,s->g,0.f,1);
    return y;
}
INLINE void control_tick(State *s,float hz) {
    // Detector-only sensitivity; the audio path remains at its original gain.
    float target_env=clip(s->envpeak*s->envsens,0.f,1.f);
    s->env+=(target_env-s->env)*(target_env>s->env?s->eattack:s->edecay);
    s->envpeak=0.f;
    if(s->ldepth>0.f) {
        s->lphase+=hz*(32.f/48000.f);
        if(s->lphase>=1.f){s->lphase=wrap(s->lphase);if(s->lwave==5)s->lheld=rnd(&s->seed);}
    }
    float oct=s->envamt*s->env;
    if(s->ldepth>0.f)oct+=s->ldepth*wave(s->lphase,s->lwave,s->lheld);
    float target=clip(oct==0.f?s->cutoff:s->cutoff*exp2_control(clip(oct,-16.f,16.f)),30.f,12000.f);
    float next=s->cut_smooth+.25f*(target-s->cut_smooth);
    if(next!=s->cut_smooth || s->res!=s->coeff_res) {
        s->cut_smooth=next;filter_coeff(s);
    }
    s->lfo_tick=32;
}
INLINE void configure(State *s,const uint8_t *v) {
    unsigned i=0;
    while(i<7 && s->keys[i]==llfx_clock_word(v,i*4))++i;
    if(i==7 && s->init)return;
    unsigned first=!s->init;
    uint32_t delta[7]={0};
    for(;i<7;++i) {
        uint32_t value=llfx_clock_word(v,i*4);
        delta[i]=s->keys[i]^value;s->keys[i]=value;
    }
    const uint8_t *dirty=(const uint8_t *)delta;
    // The XOR has the same packed layout as the parameter snapshot.
    // Use the descriptor bit positions for expensive coefficient changes.
    if(first || P_DRIVE(dirty))s->drive=.25f*exp2_control(P_DRIVE(v)*(1.f/15.f));
    s->sub=.01f*clip(P_SUB(v),0.f,100.f);s->up=.01f*clip(P_OCT_UP(v),0.f,100.f);
    float flatten=.01f*clip(P_FLATTEN(v),0.f,100.f);
    if(first || flatten!=s->flatten) {
        s->flatten=flatten;
        for(unsigned j=0;j<NB;++j)s->b[j].lift_gain=1.f+flatten*s->b[j].lift;
    }
    unsigned q=(unsigned)clip(P_Q(v),4.f,40.f);
    if(first||q!=s->q){s->q=q;s->qinv=1.f/q;s->qpass=1;s->qindex=0;}
    s->attack=3u*P_ATTACK(v);
    if(first || P_ATTACK(dirty))s->attack_inv=1.f/(s->attack?s->attack:1u);
    s->takeover=.01f*clip(P_TAKEOVER(v),0.f,100.f);
    float take_wait=1.f-s->takeover;
    s->take_ticks=1u+(unsigned)(24.f*take_wait*take_wait);
    unsigned next_release=P_RELEASE(v);
    if((next_release==0u)!=(s->release==0u))s->clear_tails=1;
    s->release=next_release;
    if(first || P_RELEASE(dirty)) {
        s->relcoef=s->release?exp2_control(-9.965784285f/(24.f*s->release)):0.f;
        float fade_ms=clip(.15f*s->release,8.f,35.f);
        s->release_fade=1.f-exp2_control(-4.321928095f/(24.f*fade_ms));
    }
    float fund=.01f*clip(P_FUNDAMENTAL(v),0.f,100.f);
    if((fund==0.f)!=(s->fundamental==0.f)) {
        s->fund_index=s->fund_pending=NB;s->fund_count=0;
        for(unsigned j=0;j<NB;++j)s->b[j].fund_weight=0.f;
    }
    s->fundamental=fund;
    if(first || P_TRANS_RELEASE(dirty)) {
        s->trans_octaves=((int)clip(P_TRANS_RELEASE(v),0.f,24.f)-12)*(1.f/12.f);
        s->trans_ratio=exp2_control(s->trans_octaves);
    }
    s->trans_delay_ticks=3u*(unsigned)clip(P_TRANS_DELAY(v),0.f,1000.f);
    if(first || P_TRANS_TIME(dirty)) {
        s->trans_time_ticks=3u*(unsigned)clip(P_TRANS_TIME(v),0.f,10000.f);
        s->trans_time_inv=s->trans_time_ticks?1.f/s->trans_time_ticks:0.f;
    }
    s->drift=.01f*clip(P_DRIFT(v),0.f,100.f);
    if(first || P_DRIFT_RATE(dirty))s->drate=ratep(P_DRIFT_RATE(v),.05f,.079068906f)*(1.f/24000.f);
    s->chaos=.01f*clip(P_CHAOS(v),0.f,100.f);
    s->noise_step=s->drate*8.f*(4.f+12.f*s->chaos);
    s->dwave=P_DRIFT_WAVE(v);
    s->filter_req=P_FILTER(v);s->position_req=P_POSITION(v);
    if(first || P_CUTOFF(dirty))s->cutoff=ratep(P_CUTOFF(v),30.f,.086438562f);
    s->res=.01f*clip(P_RESONANCE(v),0.f,100.f);
    // Continuous onset at RESONANCE 65; no extra per-sample work below it.
    float sat=clip((s->res-.65f)*(1.f/.35f),0.f,1.f);
    s->res_sat=.85f*sat*sat*(3.f-2.f*sat);
    s->envamt=((int)clip(P_ENV_AMOUNT(v),0.f,300.f)-100)*.06f;
    if(first || P_ENV_SENS(dirty))s->envsens=exp2_control(clip(P_ENV_SENS(v),0.f,36.f)*.166096405f);
    if(first || P_ENV_ATTACK(dirty))s->eattack=envpole(clip(P_ENV_ATTACK(v),1.f,500.f));
    if(first || P_ENV_DECAY(dirty))s->edecay=envpole(clip(P_ENV_DECAY(v),5.f,2000.f));
    if(first || P_LFO_RATE(dirty))s->lrate=ratep(P_LFO_RATE(v),.02f,.099657843f);
    s->ldepth=.04f*clip(P_LFO_DEPTH(v),0.f,100.f);s->lwave=P_LFO_WAVE(v);
    llfx_levels_set(&s->levels,P_DRY(v),P_WET(v));
    s->bank_only=!(s->release || s->attack || s->drift || s->sub || s->up || s->flatten || s->fundamental);
    if(first) {
        float w=.0209439510239f,nom=300.f;
        for(unsigned j=0;j<NB;++j) {
            Band *b=&s->b[j];Coeff *c=&b->c;c->w=w;c->nominal=nom;coeff(c,s->qinv);
            b->apa=clip(1.f-w,.25f,.9997f);b->seed=0x97e2c34du+12347u*j;
            c->offset=j*(1.f/23.f);
            b->rand0=rnd(&b->seed);b->rand1=rnd(&b->seed);
            b->noise_phase=wrap(.5f+.5f*rnd(&b->seed));
            b->noise0=rnd(&b->seed);b->noise1=rnd(&b->seed);
            w*=1.12246204830937f;nom*=.89089871814f;
        }
        s->fund_index=s->fund_pending=NB;
        s->seed=0x4af23b61u;s->lheld=rnd(&s->seed);
        s->filter=s->filter_req;s->position=s->position_req;s->wetfade=1.f;
        s->cut_smooth=s->cutoff;filter_coeff(s);s->qpass=0;s->init=1;
    }
}
void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames) {
    State *s=state;
    if(p[LLFX_RESET]) {
        volatile uint32_t *z=(volatile uint32_t *)s;
        for(unsigned i=0;i<sizeof(*s)/4;++i)z[i]=0;
    }
    const uint8_t *v=llfx_parameter_data(p);configure(s,v);
    float hz=s->ldepth>0.f && (s->filter||s->filter_req)?clip(llfx_sync_hz(p,s->lrate),.001f,60.f):0.f;
    const int bank_only=s->bank_only;
    for(unsigned i=0;i<frames;++i,pcm+=2) {
        float input=(float)llfx_mono(pcm)*(1.f/LLFX_FS);
        if(s->filter!=s->filter_req||s->position!=s->position_req) {
            s->wetfade-=1.f/128.f;
            if(s->wetfade<=0.f) {
                s->wetfade=0.f;s->filter=s->filter_req;s->position=s->position_req;
                s->f1.s1=s->f1.s2=s->f2.s1=s->f2.s2=0.f;
                s->coeff_res=-1.f;s->lfo_tick=0;
            }
        } else if(s->wetfade<1.f)s->wetfade=clip(s->wetfade+1.f/128.f,0.f,1.f);
        if(s->filter) {
            float a=ab(input);if(a>s->envpeak)s->envpeak=a;
            if(!s->lfo_tick)control_tick(s,hz);
            --s->lfo_tick;
            if(!s->position)input=vcf(s,input);
        }
        float wet=s->wet_now;
        if(s->phase) {
            float old=s->wet_now, pair=.5f*(s->input_pair+input);
            s->wet_now=half(s,pair,bank_only);
            wet=.5f*(old+s->wet_now);
        } else s->input_pair=input;
        s->phase^=1u;
        float dc=wet-s->dc_x+.998f*s->dc_y;
        s->dc_x=wet;s->dc_y=dc;
        if(s->filter&&s->position)dc=vcf(s,dc);
        llfx_levels_tick(&s->levels);
        float out=dc*(LLFX_FS*s->levels.wet*s->wetfade);
        if(s->levels.dry==0.f)pcm[0]=pcm[1]=llfx_audio_sample(out);
        else {
            pcm[0]=llfx_audio_sample(pcm[0]*s->levels.dry+out);
            pcm[1]=llfx_audio_sample(pcm[1]*s->levels.dry+out);
        }
    }
}
