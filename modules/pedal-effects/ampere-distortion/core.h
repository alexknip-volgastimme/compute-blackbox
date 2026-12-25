// SPDX-License-Identifier: GPL-3.0-only
// AMPERE DIGITAL. kOhm, mA, nF, volts relative to quiescence. 96 kHz.
// Based on the v4 schematic and the circuit partition in COMPUTE Ampere v3.
#define INLINE static inline __attribute__((always_inline))
typedef struct {
    REAL k,k2,cut,adm,sharp,g,iknee,shape,t,tail,slope;
} Port;
typedef struct {
    Port d2,sat;
    REAL hp, rbase, fg, share, branch, s13, ratio, rs, source_g, cap;
    REAL div, shunt, tg, ht, out, lp, vol, drive_weight;
} Coef;
typedef struct { REAL c3, last_u, c2, c13, c8, base, c1, c5, post, c12, last_v, last_y, blep; } Memory;

#define RC(nf) (5.208333333f/(nf))
INLINE void port(Port *p, REAL k, REAL load, REAL r, REAL rd, REAL sharp,
                 REAL g, REAL knee, REAL shape, REAL t, REAL tail, REAL slope)
{
    p->k=k;
    p->k2=k*k;
    p->adm=1.f/(r+rd);
    p->cut=p->adm*k*k*load/(r+load);
    p->sharp=sharp;
    p->g=g;
    p->iknee=1.f/knee;
    p->shape=shape;
    p->t=t*(r+rd);
    p->tail=tail;
    p->slope=slope*p->adm;
}
INLINE void configure(Coef *c, REAL gain, REAL bass, REAL tone, REAL volume)
{
    REAL low=R11+GPOT*gain, upper=GPOT*(1.f-gain);
    // Effective fit places BASS across C13. The upper gain track remains
    // in the series path even at the clockwise end of BASS.
    REAL series=RC(C13), bridge=BPOT*(1.f-bass);
    c->hp=HP;

    c->share=bridge/(bridge+series);
    c->branch=c->share*series;
    c->s13=2.f*RC(C13)/series;
    c->fg=1.f/(R9+RC(C2)+c->branch+upper);
    c->rs=low/(1.f+c->fg*low);
    c->ratio=c->fg*c->rs;
    REAL r0=c->rs+RC(C8);
    c->source_g=1.f/r0;
    // Approximate T1 charge time (us) as a load-dependent Miller term
    // times the source resistance plus a finite intrinsic time TAU.
    REAL rc=RC(CP*(1.f+CGAIN*gain+CTONE*(tone-.5f))+TAU/r0);

    c->cap=rc/(rc+r0);
    REAL r=c->cap*r0; c->rbase=r;
    c->drive_weight=rc/(6.f*r0);
    port(&c->d2,DK+DI*r,RIN,r,RD,SD,DG/(1.f+GI*r),DA*(1.f+DH*(tone-.5f)),DQ,DT,DL,DF);
    port(&c->sat,SK+SI*r,RIP,r,RS,SS,SG/(1.f+GIN*r),SA*(1.f+SH*(tone-.5f)),SQ,ST,SL,SF);
    // C1, TONE, C5 and the input impedance at T3.
    REAL top=RO+RC(C1)+TPOT*(1.f-tone);
    c->div=LOAD/(LOAD+top);
    c->shunt=top*c->div;
    c->tg=1.f/(c->shunt+tone*TPOT*TLOW+RC(C5));
    c->ht=1.f/LOAD;
    // R10, 100k pot and UCX instrument input (470k), including cable pole.
    REAL v=100.f*volume, z=v*(110.f-v)/110.f;
    // Apply the -3 dB library trim after the circuit, at control rate.
    c->vol=(OUT*.70794578f)*(1.f+TG*(tone-.5f)+TCURVE*tone*tone*tone*tone)*v/(110.f*(1.f+z/470.f));
    c->lp=1.f/(1.f+z*CABLE/5.208333333f);
    c->out=OH;
}
INLINE REAL step(Memory *m, const Coef *c, REAL x)
{
    REAL a=x-m->c3;
    m->c3+=c->hp*a;

    // Approximate T2 headroom outside the measured input range.
    REAL pre=CLAMP(a);
    REAL t2=-1.37f*pre*(1.f+pre*(T2A+T2B*pre));
    REAL feed=t2-m->c2-c->share*m->c13;
    REAL open=c->ratio*feed;
    REAL u=open-m->c8;
    // Integrate the Thevenin drive with the quadratic 5,8,-1 rule / 12;
    // keep the stiff nonlinear sink and passive feedback trapezoidal.
    // The companion history below supplies the two past drive samples.
    REAL v=m->base+c->cap*((5.f/6.f)*u-m->base);
    REAL q=ABS(v);
    // MPSA14/D2 reduced base port. Opposite current and collector
    // knees, with a second bend at large diode/saturation current.
#ifdef SEL
#define SELQ(v,q) SEL(v,1.f,q*250.f)
#define P(member) SEL(v,c->d2.member,c->sat.member)
#else
#define SELQ(v,q) (v<0.f ? 1.f : q*250.f)
    const Port *p=v<0.f ? &c->d2 : &c->sat;
#define P(member) p->member
#endif
    REAL f=q*(P(k)+P(sharp)*q);
    REAL ib=v*(P(adm)-P(cut)/(P(k2)+f));
    REAL base=v-c->rbase*ib;
    REAL current=(u-base)*c->source_g;
    m->base+=2.f*(base-m->base)+c->drive_weight*(3.f*u-m->last_u);
    m->last_u=u;
    REAL w=P(g)*(1.f+P(shape)*q*P(g)*SELQ(v,q));
    REAL collector=-v*(w/(1.f+q*w*P(iknee))+P(tail)/(q+P(t))+P(slope));
#undef P
#undef SELQ
    // Trapezoidal companions for C8 and the loaded BASS/GAIN bridge.
    m->c8+=2.f*RC(C8)*current;
    REAL i2=c->fg*(feed-open+c->rs*current);
    m->c2+=2.f*RC(C2)*i2;
    m->c13+=c->s13*(c->branch*i2+(c->share-1.f)*m->c13);
    // One subframe lookahead for polynomial step correction at fast crossings.
    REAL corrected=m->last_y+m->blep;
    m->blep=(REAL){0};
    // Regularize the crossing time over a 14 mV soft knee.
#ifndef AMPERE_TEST_NO_FIR
#ifdef SEL
    {
#else
    if(v*m->last_v<0.f){
#endif
        REAL t=(ABS(m->last_v)+.014f)/(q+ABS(m->last_v)+2.f*.014f);
        REAL jump=.5f*(collector-m->last_y);
#ifdef SEL
        jump=SEL(v*m->last_v,jump,zero);
#endif
        // Opposite corrections keep the step area, including subframe timing.
        REAL pair=.4f*t*(1.f-t);
        corrected+=jump*((1.f-t)*(1.f-t)-pair);
        m->blep=-jump*(t*t-pair);
    }
#endif
    m->last_y=collector;
    m->last_v=v;

    REAL hi=(corrected-m->c1)*c->div;
    REAL i5=(hi-m->c5)*c->tg;
    REAL tone=hi-c->shunt*i5;
    m->c5+=2.f*RC(C5)*i5;
    m->c1+=2.f*RC(C1)*(i5+tone*c->ht);
    REAL ac=tone-m->c12;
    m->c12+=c->out*ac;
    REAL out=m->post+c->lp*(ac-m->post);
    m->post+=2.f*(out-m->post);
    return -out*c->vol;
}
