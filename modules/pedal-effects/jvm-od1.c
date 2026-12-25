// SPDX-License-Identifier: GPL-3.0-only
// JVM AMP, CPU0 only. Based on drive-profiler/jvm/package.py.
#include "calibration.h"
#include "input-boost.h"
_Static_assert(LLFX_SAMPLE_RATE==48000,"48 kHz required");
typedef float Real;
#define MODE 4
#define OS 2
#define STATE_BYTES 236
#define OUTPUT_LEVEL 0.69984200f // -3.10 dB library level trim
#define P(n) FIT_##n
#define FIT_F1 ((Real)168.48158495)
#define FIT_D1 ((Real)0.69497525112)
#define FIT_V1 ((Real)1.3760902615)
#define FIT_B1 ((Real)-0.29999991787)
#define FIT_A1 ((Real)76)
#define FIT_C204 ((Real)3.7999998506)
#define FIT_C205 ((Real)1.1992272247)
#define FIT_RS ((Real)50.905107716)
#define FIT_FM ((Real)6526.3407241)
#define FIT_F2 ((Real)456.24716823)
#define FIT_D2 ((Real)0.22059597395)
#define FIT_VG ((Real)1.95708213)
#define FIT_IG ((Real)0.0002422667085)
#define FIT_LEAK ((Real)0.0012246064965)
#define FIT_V2 ((Real)2.0572245767)
#define FIT_B2 ((Real)-0.54999969671)
#define FIT_A2 ((Real)30)
#define FIT_HP2 ((Real)14.673417001)
#define FIT_F3 ((Real)6042.8067979)
#define FIT_V3 ((Real)1.3542273739)
#define FIT_B3 ((Real)-0.46430915419)
#define FIT_HP3 ((Real)45)
#define FIT_F4 ((Real)4501.4478956)
#define FIT_A4 ((Real)2.0000028551)
#define FIT_B4 ((Real)0.010151026144)
#define FIT_HP4 ((Real)50)
#define FIT_OUT ((Real)0.56959975675)
#define FIT_SCALE ((Real)1.3912200922)
#define FIT_G0 ((Real)3.8269267519e-05)
#define FIT_G10 ((Real)0.0090686284567)
#define FIT_G20 ((Real)0.029271087015)
#define FIT_G40 ((Real)0.1199999995)
#define FIT_G50 ((Real)0.16736967638)
#define FIT_G60 ((Real)0.20628911706)
#define FIT_G80 ((Real)0.63534259972)
#define T_Q ((Real)5.9529617764)
#define T_DM ((Real)-0.2202596052)
#define T_DT ((Real)-0.18972549608)
#define T_RT ((Real)160.00000065)
#define T_RM ((Real)17.415801788)
#define T_SLOPE ((Real)32.67)
#define T_CT ((Real)492.63268308)
#define T_CB ((Real)19.8)
#define T_CM ((Real)24.2)
#define T_LOAD ((Real)834.6979507)
#define PW_GAIN ((Real)2.4423947631)
#define PW_HP1 ((Real)22.20778805)
#define PW_HP2 ((Real)22.202471752)
#define PW_RES ((Real)48.484046608)
#define PW_DAMP ((Real)4)
#define PW_R ((Real)1.6385985546)
#define PW_PRES ((Real)1067.0891196)
#define PW_H ((Real)1.2954977499)
#define PW_LP ((Real)54999.877989)
#define PW_K ((Real)0.21440029677)
#define PW_EXTRA ((Real)0.71162504207)
#define PW_RAIL ((Real)2.4)
// SPDX-License-Identifier: GPL-3.0-only
// Resistance kOhm, capacitance uF, grid voltages in V. Gain and phase
// of the recording taps are kept separate from the graph output trim.
#define INL static inline __attribute__((always_inline))
typedef struct {
    Real m[3][3], out[3];
} Stack;

// Loaded three-loop trapezoidal network, adapted from COMPUTE RITMIK AMP.
// C202 goes to the mid wiper, VR201 is at full, R201 precedes its load.
INL void stack_setup(Stack *k, Real b, Real m, Real t)
{
    Real rt=T_RT, rm=T_RM, slope=T_SLOPE, load=T_LOAD;
    // At B=0, M=100 two ideal capacitors coincide. A 10 ohm contact
    // keeps the redundant trapezoidal state off the Nyquist boundary.
    Real rb=b==0?.01f:1000*b/(1+T_Q*(1-b));
    Real r=rb+rm, w3=rm*(m+T_DM*m*(1-m)), w2=r, w1=r+rt*(t+T_DT*t*(1-t));
    Real inv=1/(load+39+w1);
    Real z1=1000000/(96*T_CT), z2=1000/(96*T_CB), z3=1000/(96*T_CM);
    Real d1=rt+r+z1-w1*w1*inv;
    Real m21=r-w2*w1*inv, m31=w3-w3*w1*inv, m32=w3+slope-w3*w2*inv;
    Real l21=m21/d1, l31=m31/d1;
    Real d2=z2+slope+r-w2*w2*inv-l21*m21;
    Real l32=(m32-l31*m21)/d2;
    Real d3=z3+slope+w3-w3*w3*inv-l31*m31-l32*l32*d2;
    Real u=l21*l32-l31, c33=1/d3, c23=-l32*c33, c13=u*c33;
    Real c22=1/d2-l32*c23, c12=-l21/d2-l32*c13;
    Real c11=1/d1+l21*l21/d2+u*c13;
    k->out[0]=load*inv*(w1*c11+w2*c12+w3*c13);
    k->out[1]=load*inv*(w1*c12+w2*c22+w3*c23);
    k->out[2]=load*inv*(w1*c13+w2*c23+w3*c33);
    k->m[0][0]=2*z1*c11; k->m[0][1]=2*z1*c12; k->m[0][2]=2*z1*c13;
    k->m[1][0]=2*z2*c12; k->m[1][1]=2*z2*c22; k->m[1][2]=2*z2*c23;
    k->m[2][0]=2*z3*c13; k->m[2][1]=2*z3*c23; k->m[2][2]=2*z3*c33;
}

INL Real stack_run(const Stack *k,Real *v,Real x)
{
    Real a=x-v[0], b=x-v[1], c=x-v[2];
    for(unsigned i=0;i<3;i++)
        v[i]+=k->m[i][0]*a+k->m[i][1]*b+k->m[i][2]*c;
    return k->out[0]*a+k->out[1]*b+k->out[2]*c;
}
INL Real pole(Real f)
{
    Real g=f*(Real)(3.14159265359/48000.);
    return g/(1+g);
}
INL Real lp(Real x,Real *s,Real k)
{
    Real d=k*(x-*s), y=*s+d;
    *s=y+d;
    return y;
}
INL Real soft(Real x)
{
    x=x>3?3:(x< -3?-3:x);
    Real q=x*x;
    return x*(27+q)/(27+9*q);
}
INL Real triode(Real x,Real asym)
{
    Real limit=x>0?1+asym:1-asym;
    return limit*soft(x/limit);
}
typedef struct {
    Real v1, v2, bypass, miller, cath, plate, coupling, bias;
    Real feed, cold, dc, cf, tone[3], pre_dc;
#if MODE==4
    Real full[5], half[2];
#endif
} Pre;
typedef struct {
    Real rd, inv, miller, g, charge, release;
} Gain;
INL void gain_setup(Gain *k, Real a)
{
    Real down=a*1000, upper=1470-down;
    Real rd=down*4700/(4700+down);
    Real za=1000/(96*P(C204)), zb=1000/(96*P(C205));
    k->rd=rd;
    k->g=upper/(upper+zb);
    k->charge=2*zb*k->g;
    k->release=2*zb/(upper+zb);
    k->inv=1/(P(RS)+rd+za+upper*zb/(upper+zb));
    k->miller=pole(P(FM)*270/(220+rd*upper/(rd+upper)));
}
INL Real gain_run(const Gain *k, Pre *v,Real x)
{
    Real i=(x-v->v1-k->g*v->v2)*k->inv;
    v->v1+=(2000/(96*P(C204)))*i;
    v->v2+=k->charge*i-k->release*v->v2;
    return lp(k->rd*i,&v->miller,k->miller);
}

// V7b (10k unbypassed), C44 and R73/74. Then C77 into V7a.
INL Real late(Pre *v,Real x)
{
    x=lp(x,&v->plate,pole(P(F3)/OS));
    x=triode(x/P(V3),P(B3));
    x-=lp(x,&v->dc,pole(P(HP3)/OS));
    x=lp(x,&v->cold,pole(P(F4)/OS));
    x=triode(x*P(A4),P(B4));
    return x;
}

#define EARLY (MODE==4 ? 2 : 1)
INL Real early(Pre *v,Real x)
{
#if MODE != 0
    // V6a, C83 and effective grid conduction at large positive drive.
    x-=P(D2)*lp(x,&v->cath,pole(P(F2)/EARLY));
    Real grid=x-v->bias;
    Real excess=grid>P(VG)?grid-P(VG):0;
    v->bias+=(P(IG)*excess-P(LEAK)*v->bias)/EARLY;
    x=-P(A2)*triode(grid/P(V2),P(B2));
    x-=lp(x,&v->coupling,pole(P(HP2)/EARLY));
#else
    x=-x;
#endif
    return x;
}

INL Real pre_run(Pre *v,const Gain *k,const Stack *tone,Real x,Real *stomp)
{
    // V6b, cathode bypass and plate shunt. Keep V6b ahead of VR205.
    x-=P(D1)*lp(x,&v->bypass,pole(P(F1)));
    x=-P(A1)*triode(x/P(V1),P(B1));
    x=gain_run(k,v,x);
#if MODE==4
    // Only the three high-drive stages run at twice the graph rate.
    // 11 tap symmetric half-band FIR at 96k, retain the even phase.
    Real mid=late(v,early(v,(x+v->feed)*.5f));
    v->feed=x;
    Real even=late(v,early(v,x));
    x=.01909395f*(even+v->full[4])-.07087065f*(v->full[0]+v->full[3])
      +.3017767f*(v->full[1]+v->full[2])+.5f*v->half[1];
    v->half[1]=v->half[0]; v->half[0]=mid;
    for(int i=4;i>0;i--) v->full[i]=v->full[i-1];
    v->full[0]=even;
#else
    x=early(v,x);
#if OS==2
    Real mid=late(v,(x+v->feed)*.5f);
    v->feed=x;
    Real even=late(v,x);
    x=(v->cf+2*mid+even)*.25f;
    v->cf=even;
#else
    x=late(v,x);
#endif
#endif
    // Direct-coupled V8b follower folded into final rail and bandwidth.
    *stomp=x;
    x=stack_run(tone,v->tone,x);
    x-=lp(x,&v->pre_dc,pole(P(HP4)));
    return P(OUT)*x;
}
// SPDX-License-Identifier: GPL-3.0-only
// Reduced OT return seen by V5. Eliminate the direct term of both
// feedback filters before applying the large-signal characteristic.
typedef struct {
    Real drive, r, h, inverse;
} PowerKnobs;
typedef struct {
    Real ac1, ac2, band, low, shelf, transformer, last, edge;
} Power;

#define PI_OVER_FS ((Real)(3.14159265359/48000.))
INL void power_setup(PowerKnobs *k,Real master, Real presence, Real resonance)
{
    // B200k master into the approximately 1M input, unity at noon.
    k->drive=PW_GAIN*master*2.1f/(1+.2f*master*(1-master));
    // C10k reverse-log approximation at the two rheostats. R321 and
    // R320 limit shunt conductance. Fit only the centre response.
    Real rp=10*(1-presence)/(1+8*presence);
    Real rr=10*(1-resonance)/(1+8*resonance);
    Real dh=1.5f*(1/(1.5f+rp)-1/2.5f);
    k->h=PW_H+dh;
    k->r=PW_R+.95f*(1/(.27f+rr+1)-1/2.27f);
    Real g=PW_RES*PI_OVER_FS;
    Real direct=PW_DAMP*g/(1+g*(g+PW_DAMP));
    k->inverse=1/(1.8f-dh+k->h*pole(PW_PRES)-k->r*direct);
}

INL Real power_run(Power *s,const PowerKnobs *k,Real input)
{
    Real x=input*k->drive;
    x-=lp(x,&s->ac1,pole(PW_HP1));
    x-=lp(x,&s->ac2,pole(PW_HP2));
    Real g=PW_RES*PI_OVER_FS, inv=1/(1+g*(g+PW_DAMP));
    Real memory=(s->band-g*s->low)*inv;
    Real f=pole(PW_PRES);
    Real error=x+k->r*PW_DAMP*memory-k->h*(1-f)*s->shelf;
    // Differential PI and odd push-pull transfer referred to the
    // measured output. No extra block in the feedback path.
    Real e=error*k->inverse;
    Real pi=5*soft(e*.2f);
    Real y=PW_RAIL*soft(pi/PW_RAIL);
    Real band=memory+g*inv*y;
    s->low+=2*g*band;
    s->band=2*band-s->band;
    s->shelf+=2*f*(y-s->shelf);
    y=lp(y,&s->transformer,pole(PW_LP));
    s->last+= (1-PW_K)*(y-s->last);
    Real speaker=s->last+PW_EXTRA*(s->edge-s->last);
    s->edge=s->last;
    return -speaker;
}

enum { GAIN,BASS,MIDDLE,TREBLE,PRESENCE,RESONANCE,MASTER,VOLUME,BOOST,KNOBS };
typedef struct {
    Pre pre;
    Power power;
    Stack tone;
    Gain gain;
    float boost;
    PowerKnobs pa;
    uint8_t knob[KNOBS];
    unsigned ready;
    float level;
} JVM;
_Static_assert(sizeof(JVM)==STATE_BYTES,"manifest state");

INL Real taper(unsigned g)
{
    if(g<=10) return P(G0)+g*.1f*(P(G10)-P(G0));
    if(g<=20) return P(G10)+(g-10)*.1f*(P(G20)-P(G10));
    if(g<=40) return P(G20)+(g-20)*.05f*(P(G40)-P(G20));
    if(g<=50) return P(G40)+(g-40)*.1f*(P(G50)-P(G40));
    if(g<=60) return P(G50)+(g-50)*.1f*(P(G60)-P(G50));
    if(g<=80) return P(G60)+(g-60)*.05f*(P(G80)-P(G60));
    return P(G80)+(g-80)*.05f*(1-P(G80));
}

INL void controls(JVM *s,const uint8_t *p)
{
    unsigned dirty=s->ready ? 0 : (1u<<KNOBS)-1;
    for(unsigned i=0;i<KNOBS;i++){
        int target=p[i]>100 ? 100 : p[i];
        int old=s->knob[i];
        if(old!=target){
            int d=target-old;
            if(s->ready) d=d>2?2:(d< -2?-2:d);
            s->knob[i]=old+d;
            dirty|=1u<<i;
        }
    }
    const uint8_t *v=s->knob;
    if(dirty&1) gain_setup(&s->gain,taper(v[GAIN]));
    if(dirty&14) stack_setup(&s->tone,v[BASS]*.01f,v[MIDDLE]*.01f,v[TREBLE]*.01f);
    if(dirty&112) power_setup(&s->pa,v[MASTER]*.01f,v[PRESENCE]*.01f,v[RESONANCE]*.01f);
    if(dirty&128) s->level=LLFX_BLACK_BOX_FS_VOLTS_PEAK*.015f*OUTPUT_LEVEL*v[VOLUME];
    if(dirty&(1u<<BOOST)) s->boost=input_boost(v[BOOST]);
    s->ready=1;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    JVM *s=state;
    while(frames){
        controls(s,p);
        unsigned n=frames>8?8:frames;
        frames-=n;
        for(;n;n--,pcm+=2){
            Real tap;
            Real volts=llfx_pcm_to_volts(llfx_mono(pcm))*s->boost;
            Real pre=pre_run(&s->pre,&s->gain,&s->tone,volts,&tap);
            Real y=power_run(&s->power,&s->pa,pre);
            pcm[0]=pcm[1]=llfx_volts_to_pcm(s->level*y);
        }
    }
}
