// SPDX-License-Identifier: GPL-3.0-only
// JVM AMP, CPU0 only. Based on drive-profiler/jvm/package.py.
#include "jvm-core.h"
#define OUTPUT_LEVEL 0.69984200f // -3.10 dB library level trim
#define FIT_HP4 ((Real)50)
#define FIT_OUT ((Real)0.56959975675)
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
// Resistance kOhm, capacitance uF, grid voltages in V. Gain and phase
// of the recording taps are kept separate from the graph output trim.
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
    x-=low(x,&s->ac1,pole(PW_HP1));
    x-=low(x,&s->ac2,pole(PW_HP2));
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
    y=low(y,&s->transformer,pole(PW_LP));
    s->last+= (1-PW_K)*(y-s->last);
    Real speaker=s->last+PW_EXTRA*(s->edge-s->last);
    s->edge=s->last;
    return -speaker;
}

enum { GAIN,BASS,MIDDLE,TREBLE,PRESENCE,RESONANCE,MASTER,VOLUME,BOOST,KNOBS };
typedef struct {
    Pre pre;
    Real stack[3], pre_dc;
    Power power;
    Stack tone;
    Gain gain;
    float boost;
    PowerKnobs pa;
    uint8_t knob[KNOBS];
    uint8_t ready;
    float level;
} JVM;
_Static_assert(sizeof(JVM)==228,"manifest state");

static __attribute__((noinline)) void controls(JVM *s,const uint8_t *p)
{
    unsigned dirty=s->ready ? 0 : (1u<<KNOBS)-1;
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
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
    if(dirty&1) gain_setup(&s->gain,gain_taper(v[GAIN]));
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
        if (!s->ready || !unchanged(s->knob,p,KNOBS)) controls(s,p);
        unsigned n=frames>8?8:frames;
        frames-=n;
        for(;n;n--,pcm+=2){
            __asm__ volatile("" ::: "memory");
            Real volts=llfx_pcm_to_volts(llfx_mono(pcm))*s->boost;
            Real pre=pre_run(&s->pre,&s->gain,volts);
            pre=stack_run(&s->tone,s->stack,pre);
            pre-=low(pre,&s->pre_dc,pole(P(HP4)));
            pre*=P(OUT);
            Real y=power_run(&s->power,&s->pa,pre);
            pcm[0]=pcm[1]=llfx_volts_to_pcm(s->level*y);
        }
    }
}
