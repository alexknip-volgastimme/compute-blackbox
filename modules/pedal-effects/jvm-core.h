// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "drive-common.h"
// JVM OD1 mode 4. Only V6a through V7a run at twice the graph rate.
typedef float Real;
#define OS 2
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
#define FIT_G0 ((Real)3.8269267519e-05)
#define FIT_G10 ((Real)0.0090686284567)
#define FIT_G20 ((Real)0.029271087015)
#define FIT_G40 ((Real)0.1199999995)
#define FIT_G50 ((Real)0.16736967638)
#define FIT_G60 ((Real)0.20628911706)
#define FIT_G80 ((Real)0.63534259972)
INL Real pole(Real f)
{
    Real g=f*(Real)(3.14159265359/48000.);
    return g/(1+g);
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
    Real feed, cold, dc;
    Real full[5], half[2];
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
    return low(k->rd*i,&v->miller,k->miller);
}

// V7b (10k unbypassed), C44 and R73/74. Then C77 into V7a.
INL Real late(Pre *v,Real x)
{
    x=low(x,&v->plate,pole(P(F3)/OS));
    x=triode(x/P(V3),P(B3));
    x-=low(x,&v->dc,pole(P(HP3)/OS));
    x=low(x,&v->cold,pole(P(F4)/OS));
    x=triode(x*P(A4),P(B4));
    return x;
}

INL Real early(Pre *v,Real x)
{
    // V6a, C83 and effective grid conduction at large positive drive.
    x-=P(D2)*low(x,&v->cath,pole(P(F2)/OS));
    Real grid=x-v->bias;
    Real excess=grid>P(VG)?grid-P(VG):0;
    v->bias+=(P(IG)*excess-P(LEAK)*v->bias)/OS;
    x=-P(A2)*triode(grid/P(V2),P(B2));
    x-=low(x,&v->coupling,pole(P(HP2)/OS));
    return x;
}

INL Real gain_taper(unsigned g)
{
    if(g<=10) return P(G0)+g*.1f*(P(G10)-P(G0));
    if(g<=20) return P(G10)+(g-10)*.1f*(P(G20)-P(G10));
    if(g<=40) return P(G20)+(g-20)*.05f*(P(G40)-P(G20));
    if(g<=50) return P(G40)+(g-40)*.1f*(P(G50)-P(G40));
    if(g<=60) return P(G50)+(g-50)*.1f*(P(G60)-P(G50));
    if(g<=80) return P(G60)+(g-60)*.05f*(P(G80)-P(G60));
    return P(G80)+(g-80)*.05f*(1-P(G80));
}

// Shared 96 kHz pass to avoid emitting the three stages twice.
#ifdef DISTORTION
INL
#else
static __attribute__((noinline))
#endif
Real stages(Pre *v,Real x)
{
    return late(v,early(v,x));
}

INL float pre_run(Pre *v,const Gain *k, float x)
{
    x-=P(D1)*low(x,&v->bypass,pole(P(F1)));
    x=-P(A1)*triode(x/P(V1),P(B1));
    x=gain_run(k,v,x);
    float mid=stages(v,(x+v->feed)*.5f);
    v->feed=x;
    float even=stages(v,x);
    // Retain the even phase of the 11-tap half-band FIR.
    x=.01909395f*(even+v->full[4])-.07087065f*(v->full[0]+v->full[3])
      +.3017767f*(v->full[1]+v->full[2])+.5f*v->half[1];
    v->half[1]=v->half[0]; v->half[0]=mid;
    for(int i=4;i>0;i--) v->full[i]=v->full[i-1];
    v->full[0]=even;
    return x;
}
