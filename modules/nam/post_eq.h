// SPDX-License-Identifier: GPL-3.0-or-later
// Mono RBJ shelves and bell using the trapezoidal integrators in COMPUTE EQ.
#include "../pedal-effects/dsp.h"

enum { EQ_NEUTRAL=12, EQ_FADE=128 };
typedef struct {
    float a1, a2, g, dry, band, low;
    Filter history;
} NamEqSection;

typedef struct {
    NamEqSection section[3], previous;
    unsigned gain[3], remaining, fading, active;
} NamEq;

static void nam_eq_configure(NamEqSection *s, unsigned index, unsigned gain)
{
    s->a1=0.f;
    s->history.z1=0.f; s->history.z2=0.f;
    if (gain==EQ_NEUTRAL) return;
    // tan(pi*f/48000) for 120, 800 and 4000 Hz.
    float g=index==0 ? .007854143f : index==1 ? .052407779f : .267949192f;
    float root=exp2_control(((int)gain-EQ_NEUTRAL)*.0415241012f);
    float a=root*root, k=1.41421356f;
    s->dry=1.f;
    if (index==0) {
        g/=root;
        s->band=k*(a-1.f);
        s->low=a*a-1.f;
    } else if (index==1) {
        k=1.f/(.7f*a);
        s->band=k*(a*a-1.f);
    } else {
        g*=root;
        s->dry=a*a;
        s->band=k*a*(1.f-a);
        s->low=1.f-a*a;
    }
    s->g=g;
    s->a1=1.f/(1.f+g*(g+k));
    s->a2=g*s->a1;
}

static inline float nam_eq_tick(NamEqSection *s,float x)
{
    Filter *z=&s->history;
    float band=s->a1*z->z1+s->a2*(x-z->z2);
    float low=z->z2+s->g*band;
    z->z1=(band+band)-z->z1;
    z->z2=(low+low)-z->z2;
    return s->dry*x+s->band*band+s->low*low;
}

// Process the unclipped mono head result. Serialize fades to bound the
// transient work of three simultaneous control changes to one extra section.
static __attribute__((noinline)) void nam_eq(NamEq *eq,const uint8_t *p,int32_t *head,unsigned reset)
{
    if (reset) {
        for (unsigned i=0;i<3;++i) {
            eq->section[i].history.z1=0.f;
            eq->section[i].history.z2=0.f;
        }
        eq->previous.history.z1=0.f;
        eq->previous.history.z2=0.f;
    }
    if (!eq->remaining) {
        for (unsigned i=0;i<3;++i) {
            unsigned gain=p[i]<=24 ? p[i] : EQ_NEUTRAL;
            if (eq->gain[i]==gain+1 || (!eq->gain[i] && gain==EQ_NEUTRAL)) continue;
            // The LLFX object cannot import memcpy.
            volatile NamEqSection *z=&eq->previous;
            NamEqSection *old=&eq->section[i];
            z->a1=old->a1; z->a2=old->a2; z->g=old->g;
            z->dry=old->dry; z->band=old->band; z->low=old->low;
            z->history.z1=old->history.z1; z->history.z2=old->history.z2;
            nam_eq_configure(&eq->section[i],i,gain);
            eq->gain[i]=gain+1;
            eq->fading=i;
            eq->remaining=EQ_FADE;
            break;
        }
    }
    for (unsigned i=0;i<3;++i) {
        NamEqSection *s=&eq->section[i];
        if (eq->remaining && eq->fading==i) {
            for (unsigned f=0;f<8;++f) {
                float x;
                __builtin_memcpy(&x,head+3*f,4);
                float y=s->a1 ? nam_eq_tick(s,x) : x;
                float z=eq->previous.a1 ? nam_eq_tick(&eq->previous,x) : x;
                y+=(z-y)*(eq->remaining--*(1.f/EQ_FADE));
                __builtin_memcpy(head+3*f,&y,4);
            }
        } else if (s->a1) {
            for (unsigned f=0;f<8;++f) {
                float y;
                __builtin_memcpy(&y,head+3*f,4);
                y=nam_eq_tick(s,y);
                __builtin_memcpy(head+3*f,&y,4);
            }
        }
    }
    eq->active=eq->remaining || eq->section[0].a1 || eq->section[1].a1 || eq->section[2].a1;
}
