// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

enum { LP24, LP12, BP, HP };
enum { TRI, SAW, INV_SAW, HOLD, RANDOM };
enum { TICK=16 };
typedef struct { float a, b, c; } Coeff;
typedef struct {
    Filter first, second;
    Coeff now, step, end;
    float pitch;
} Channel;
typedef struct {
    Channel ch[2];
    float peak, envelope, base, res, amount, depth, width, rate, damping;
    float dry, wet, dry_step, wet_step, dry_end, wet_end;
    float previous, current, next;
    unsigned phase, seed, tick, ready, mode, rate_key;
    float target_rate;
} Vcf;
_Static_assert(sizeof(Vcf)==212, "STEREO VCF manifest");

INLINE unsigned cap(unsigned x,unsigned hi) { return x>hi ? hi : x; }
INLINE float glide(float x,float y,float k)
{
    float d=y-x, t=x+k*d;
    return __builtin_fabsf(d)<.00001f || t==x ? y : t;
}

INLINE float draw(Vcf *s)
{
    s->seed=1664525u*s->seed+1013904223u;
    return (int)(s->seed>>8)*(1.f/8388608.f)-1.f;
}

INLINE void advance(Vcf *s)
{
    unsigned old=s->phase;
    s->phase+=(unsigned)(int)(s->rate*(4294967296.f*TICK/48000.f));
    if(s->phase<old) {
        s->previous=s->current; s->current=s->next; s->next=draw(s);
    }
}

// Right reads the same timeline up to half a cycle behind left. Keep the
// preceding knot so crossing the seam needs neither a second RNG nor a delay.
INLINE float wave(const Vcf *s,unsigned shape,float p)
{
    unsigned prior=p<0.f;
    if(prior) p+=1.f;
    if(shape==TRI) return 1.f-4.f*__builtin_fabsf(p-.5f);
    if(shape==SAW) return 2.f*p-1.f;
    if(shape==INV_SAW) return 1.f-2.f*p;
    float a=prior?s->previous:s->current;
    if(shape==HOLD) return a;
    float b=prior?s->current:s->next;
    return a+(b-a)*p*p*(3.f-2.f*p);
}

// ENV SHAPER's prewarped TPT map. Interpolate all three coefficients
// together, including during saw resets. Snap to each exact endpoint.
INLINE Coeff tune(float pitch,float k)
{
    float x=(20.f*3.141592654f/48000.f)*exp2_control(pitch);
    float z=x*x;
    float g=x*(945.f+z*(-105.f+z))/(945.f+z*(-420.f+15.f*z));
    float a=1.f/(1.f+g*(g+k)), b=g*a;
    return (Coeff){a,b,g*b};
}
INLINE void ramp(Channel *c,float pitch,float k,unsigned changed,unsigned first)
{
    if(pitch<0.f) pitch=0.f;
    if(pitch>9.9657843f) pitch=9.9657843f;
    if(changed || pitch!=c->pitch) {
        c->pitch=pitch;
        c->end=tune(pitch,k);
    }
    if(first) c->now=c->end;
    c->step=(Coeff){(c->end.a-c->now.a)/TICK,(c->end.b-c->now.b)/TICK,
                    (c->end.c-c->now.c)/TICK};
}
INLINE void control_tick(Vcf *s,const uint8_t *p)
{
    unsigned first=!s->ready, mode=cap(p[3],HP);
    float base=cap(p[0],200)*.0498289214f;
    float res=cap(p[1],100)*.01f;
    float amount=((int)cap(p[2],200)-100)*.06f;
    float depth=cap(p[4],100)*.04f, width=cap(p[7],100)*.005f;
    unsigned bpm=llfx_master_bpm(p);
    unsigned key=p[10] ? 256u+(bpm<<8)+p[11] : p[5];
    if(first || key!=s->rate_key) {
        s->rate_key=key;
        s->target_rate=p[10] ? llfx_tempo_hz(bpm,p[11]) :
            .02f*exp2_control(cap(p[5],100)*.099657843f);
    }
    float dry=.01f*cap(p[8],200), wet=.01f*cap(p[9],200);
    // Once the last ramp has landed, a static patch only needs its clock.
    // Keep advancing even at zero depth so enabling it preserves phase.
    if(s->ready==2 && !amount && !depth && s->base==base && s->res==res &&
       s->mode==mode && s->dry==dry && s->wet==wet && s->width==width &&
       s->rate==s->target_rate) {
        advance(s);
        s->tick=TICK;
        return;
    }
    if(first) {
        s->base=base; s->res=res; s->amount=amount;
        s->depth=depth; s->width=width; s->rate=s->target_rate;
        s->mode=mode;
        s->phase=0; s->seed=0x53564346u;
        s->previous=draw(s); s->current=draw(s); s->next=draw(s);
        s->envelope=s->peak=0.f;
        s->ch[0].first=s->ch[1].first=(Filter){0};
        s->ch[0].second=s->ch[1].second=(Filter){0};
    } else {
        s->base=glide(s->base,base,.1f);
        s->res=glide(s->res,res,.1f);
        s->amount=glide(s->amount,amount,.1f);
        s->depth=glide(s->depth,depth,.1f);
        s->width=glide(s->width,width,.1f);
        s->rate=glide(s->rate,s->target_rate,.1f);
        s->dry=s->dry_end; s->wet=s->wet_end;
        s->ch[0].now=s->ch[0].end; s->ch[1].now=s->ch[1].end;
    }
    // Fade through silence on a topology change. No parallel old LP24 path.
    if(mode!=s->mode && s->wet==0.f) {
        s->mode=mode;
        s->ch[0].second=s->ch[1].second=(Filter){0};
    }
    if(mode!=s->mode) wet=0.f;
    if(first) { s->dry=dry; s->wet=wet; }
    float dd=dry-s->dry, dw=wet-s->wet;
    s->dry_end=dd>.125f?s->dry+.125f:dd<-.125f?s->dry-.125f:dry;
    s->wet_end=dw>.125f?s->wet+.125f:dw<-.125f?s->wet-.125f:wet;
    s->dry_step=(s->dry_end-s->dry)/TICK;
    s->wet_step=(s->wet_end-s->wet)/TICK;

    // 3 kHz linked RAW peak follower: 5 ms attack, 110 ms release.
    float level=s->peak*(1.f/LLFX_FS);
    s->peak=0.f;
    s->envelope+= (level-s->envelope)*(level>s->envelope?.064493f:.0030257f);
    float center=s->base;
    if(s->amount!=0.f) center+=s->amount*s->envelope/(.125f+s->envelope);
    float left=center, right=center;
    if(s->depth!=0.f) {
        float phase=(int)(s->phase>>8)*(1.f/16777216.f);
        left+=s->depth*wave(s,p[6],phase);
        right=s->width==0.f ? left : center+s->depth*wave(s,p[6],phase-s->width);
    }
    advance(s);
    // Q=.707..10, or .707..sqrt(10) per LP24 stage.
    float r=1.f-s->res;
    float floor_k=s->mode==LP24?.31622777f:.1f;
    float k=floor_k+(1.41421356f-floor_k)*r*r;
    unsigned changed=first || k!=s->damping;
    s->damping=k;
    ramp(&s->ch[0],left,k,changed,first);
    if(left==right) {
        s->ch[1].end=s->ch[0].end;
        s->ch[1].pitch=s->ch[0].pitch;
        right=s->ch[0].pitch;
        changed=0;
    }
    ramp(&s->ch[1],right,k,changed,first);
    s->tick=TICK;
    if(!s->amount && !s->depth && !s->dry_step && !s->wet_step &&
       !s->ch[0].step.b && !s->ch[1].step.b &&
       !s->ch[0].step.a && !s->ch[1].step.a &&
       !s->ch[0].step.c && !s->ch[1].step.c) {
        s->envelope=0.f;
        s->ready=2;
    } else s->ready=1;
}

INLINE float svf(Filter *f,Coeff c,float x,float k,unsigned mode)
{
    float d=x-f->z2;
    float bp=c.a*f->z1+c.b*d;
    float lp=f->z2+(c.b*f->z1+c.c*d);
    f->z1=(bp+bp)-f->z1;
    f->z2=(lp+lp)-f->z2;
    return mode==HP ? (x-lp)-k*bp : mode==BP ? bp : lp;
}

// Unity slope through -6 dBFS, quadratic knee to a horizontal tangent.
// Only the resonant signal is coloured. Both output trims remain linear.
INLINE float soften(float x)
{
    float a=__builtin_fabsf(x);
    if(a<=.5f*LLFX_FS) return x;
    float d=a-.5f*LLFX_FS;
    float y=d>=LLFX_FS ? LLFX_FS : a-d*d*(.5f/LLFX_FS);
    return x<0.f ? -y : y;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Vcf *s=state;
    if(p[LLFX_RESET]) s->ready=s->tick=0;
    const int32_t *raw=p[2]==100 ? 0 : llfx_raw_input(p);
    while(frames) {
        if(!s->tick) control_tick(s,p);
        unsigned n=frames<s->tick?frames:s->tick;
        if(raw) {
            float peak=s->peak;
            for(unsigned i=0;i<n;++i) {
                float l=__builtin_fabsf((float)llfx_raw_input_sample(raw,i,0));
                float r=__builtin_fabsf((float)llfx_raw_input_sample(raw,i,1));
                if(l>peak) peak=l;
                if(r>peak) peak=r;
            }
            s->peak=peak; raw+=2*n;
        }
        unsigned mode=s->mode;
        float dry=s->dry,wet=s->wet,k=s->damping;
        for(unsigned j=0;j<2;++j) {
            Channel *c=&s->ch[j];
            Coeff a=c->now, step=c->step;
            dry=s->dry; wet=s->wet;
            int32_t *io=pcm+j;
            for(unsigned i=0;i<n;++i,io+=2) {
                a.a+=step.a; a.b+=step.b; a.c+=step.c;
                dry+=s->dry_step; wet+=s->wet_step;
                float x=(float)*io;
                float y=svf(&c->first,a,x,k,mode);
                if(mode==LP24) y=svf(&c->second,a,y,k,LP12);
                if(wet!=0.f || dry!=1.f) *io=pcm24(dry*x+wet*soften(y));
            }
            c->now=a;
        }
        s->dry=dry; s->wet=wet;
        pcm+=2*n; frames-=n; s->tick-=n;
    }
}
