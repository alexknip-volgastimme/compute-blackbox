// SPDX-License-Identifier: GPL-3.0-only
// Reduced LM833 circuit. kOhms, mA, nF, us, AC volts. 96 kHz.
#define TINLINE static inline __attribute__((always_inline))
typedef struct { REAL k,w,inv; } Junction;
typedef struct {
    REAL xhp,yhp,dc,leak,leg_g,leg_inv,bass_k,fast_k,tone_k,outer_g,outer_k;
    REAL drive,zin,share,rc,coupling,level,forward;
    Junction pos,neg;
} Coef;
typedef struct { REAL input,ref,mid,slow,cap,tone,fb,output,prev; } Memory;

// Approximate y solving y + exp(y) = 1 + x. Rational approximations on
// opposite sides of the knee keep both the tails and the origin continuous.
TINLINE REAL junction(REAL v, REAL k, REAL w, REAL inv)
{
    REAL x=(v-k)*inv-1.f;
#ifndef VECTOR
    if (x>=0.f)
#endif
    {
        REAL top=x*(.49452366f+x*(3.25047065f+.05647869f*x));
        REAL bottom=1.f+x*(6.54884991f+x*(1.02275381f+.00850642f*x));
        REAL hi=k+w*(top/bottom);
#ifndef VECTOR
        return hi;
    }
    {
#endif
        REAL a=1.f-x*(.64240725f+.03543642f*x);
        REAL b=1.f-x*(.77179368f-x*(.05700644f-.02236945f*x));
        REAL z=a/b;
        z*=z;
        // Suppress the one-sided reverse-current approximation at zero.
        REAL lo=v-w*z*z*SEL(v-.1f,v*10.f,1.f);
#ifdef VECTOR
        return SEL(x,lo,hi);
#else
        return lo;
#endif
    }
}
#define DT2 5.208333333f
#define HZ .000065449847f
TINLINE void configure(Coef *c, REAL rg,REAL rb,REAL tau,REAL vol,int clip,int fb)
{
    c->xhp=HPIN*HZ; c->yhp=(HPOUT+VPOLE*(1.f-vol))*HZ;
    c->dc=BETA*HZ; c->leak=POLE*HZ;
    c->leg_g=1.f/(rb+DT2/C4);
    c->leg_inv=1.f/(1.f/3.3f+C3/DT2+c->leg_g);
    c->bass_k=2.f*DT2/C4*c->leg_g;
    c->fast_k=C3/DT2;
    c->tone_k=DT2/(tau+DT2);
    c->outer_g=fb ? 1.f/(RF+DT2/CF) : ZERO;
    c->outer_k=2.f*DT2/CF*c->outer_g;
    c->share=c->outer_g*A2;
    c->rc=C2/DT2;
    REAL g=1.f/rg+c->rc+c->share*c->tone_k;
    c->zin=1.f/g;
    c->drive=ZERO+1.f/3.3f;
    c->level=vol*LEVEL;
    c->forward=DELAY_US/(2.f*DT2);
    c->coupling=1.f-c->tone_k;
    // At the knee the diode's incremental conductance equals the
    // total linear companion conductance (including both feedback paths).
    REAL log_g=LOG_G(g/.028f);
    c->pos.w=clip==2 ? CWPLUS : WIDTH;
    c->neg.w=clip==2 ? CWMINUS : WIDTH;
    c->pos.inv=1.f/c->pos.w; c->neg.inv=1.f/c->neg.w;
    REAL k=KNEE+(clip==1 ? BSHIFT : ZERO);
    c->pos.k=(clip==2 ? CKPLUS : k+SKEW)+c->pos.w*log_g;
    c->neg.k=(clip==2 ? CKMINUS : k-SKEW)+c->neg.w*log_g;
}

TINLINE REAL step(Memory *m,const Coef *c, REAL source)
{
    REAL a=source-m->input;
    REAL excursion=a-LIMIT(a,-CLNEG,CLPOS);
    m->input+=c->xhp*a+CHARGE*excursion;
    REAL x=LIMIT(a-m->ref-FAST*excursion,-INRAIL,INRAIL);
    // R4 in series with C3 || (Bass + C4).
    REAL node=(x*c->drive+c->fast_k*m->mid+c->leg_g*m->slow)*c->leg_inv;
    m->mid+=2.f*(node-m->mid);
    m->slow+=c->bass_k*(node-m->slow);
    // Eliminate the instantaneous part of the Treble filter and the
    // series feedback impedance before solving the local clipping port.
    REAL past=c->coupling*m->tone;
    REAL current=(x-node)*c->drive + c->rc*m->cap +
        c->outer_g*(x+m->fb)-c->share*(past+c->tone_k*x);
    REAL u=current*c->zin;
#ifdef VECTOR
    REAL v=junction(ABS(u),SEL(u,c->neg.k,c->pos.k),SEL(u,c->neg.w,c->pos.w),SEL(u,c->neg.inv,c->pos.inv));
#else
    const Junction *j=u<0.f ? &c->neg : &c->pos;
    REAL v=junction(ABS(u),j->k,j->w,j->inv);
#endif
    v=SEL(u,-v,v);
    m->cap+=2.f*(v-m->cap);
    REAL first=x+v;

    REAL tone=past+c->tone_k*first;
    m->tone+=2.f*(tone-m->tone);
    REAL y=LIMIT(tone*A2,-NEG,POS);
    m->ref+=c->dc*first+RETURN*HZ*(y-A2*tone)-c->leak*m->ref;
    m->fb+=c->outer_k*(y-x-m->fb);
    REAL out=y-m->output;
    m->output+=c->yhp*out;
    REAL result=out+c->forward*(m->prev-out);
    m->prev=out;
    return result*c->level;
}
