// SPDX-License-Identifier: GPL-3.0-only
// PLATFORM v1. Mono 48 kHz, calibrated in equivalent input volts.
#include "calibration.h"
#define INLINE static inline __attribute__((always_inline))
#include "ritmik-amp/tone.h"
_Static_assert(LLFX_SAMPLE_RATE==48000, "48 kHz required");

enum { GAIN, VOLUME, BASS, MIDDLE, TREBLE, TONESTACK, PRESENCE, DEPTH, PA, JAZZ, COUNT };
enum { FENDER, MARSHALL, BAXANDALL };

typedef struct {
    ToneMemory tone;
    float input, miller, coupling, bright, high, low, dc;
    float charge, sag;
    float recovery;
    float up[5], down[5], delay[2];
} Lane;

typedef struct {
    Stack stack;
    Lane lane;
    float drive, level, middle, presence, depth, fade;
    uint8_t knob[COUNT], ready;
} Platform;
_Static_assert(sizeof(Platform)==192, "manifest state");

// RITMIK / JVM OD1 three-loop trapezoidal network with Boiko RV1..RV4
// or a cathode-follower Marshall. kOhm, uF, BLT constant 2*Fs.
// Small contact resistance keeps parallel capacitors independent at B=0.
INLINE void passive(Passive *k, unsigned british, float bass, float mid, float treble)
{
    float rb=.01f+(british?1000.f:250.f)*bass/(9.f-8.f*bass);
    float rm=(british?25.f:10.f)*mid;
    if (british) rb+=25.f-rm;
    float slope=british?33.f:100.f, source=british?1.3f:38.f;
    float z1=1.f/(96.f*(british?.000470f:.000220f));
    float z2=1.f/(96.f*(british?.022f:.1f));
    float z3=1.f/(96.f*(british?.022f:.047f));
    const float rt=250.f, load=1000.f;
    // Eliminate the resistive load current at the wiper (Schur complement),
    // then factor the symmetric loop resistance matrix once per knob edit.
    float w1=rm+rb+treble*rt, w2=rm+rb, w3=rm, inv_load=1.f/(load+w1);
    float common=rm+source;
    float d1=rt+z1+rb+common-w1*w1*inv_load;
    float m21=rb+common-w2*w1*inv_load, m31=common-w3*w1*inv_load;
    float m32=slope+common-w3*w2*inv_load;
    float l21=m21/d1, l31=m31/d1;
    float d2=z2+slope+rb+common-w2*w2*inv_load-l21*m21;
    float l32=(m32-l31*m21)/d2;
    float d3=z3+slope+common-w3*w3*inv_load-l31*m31-l32*l32*d2;
    float u = l21*l32-l31;
    float c33 = 1.f/d3, c23 = -l32*c33, c13 = u*c33;
    float c22 = 1.f/d2-l32*c23, c12 = -l21/d2-l32*c13;
    float c11 = 1.f/d1+l21*l21/d2+u*c13;
    float divider=load*inv_load;
    k->output[0] = divider*(w1*c11+w2*c12+w3*c13);
    k->output[1] = divider*(w1*c12+w2*c22+w3*c23);
    k->output[2] = divider*(w1*c13+w2*c23+w3*c33);
    k->update[0][0]=2*z1*c11; k->update[0][1]=2*z1*c12; k->update[0][2]=2*z1*c13;
    k->update[1][0]=2*z2*c12; k->update[1][1]=2*z2*c22; k->update[1][2]=2*z2*c23;
    k->update[2][0]=2*z3*c13; k->update[2][1]=2*z3*c23; k->update[2][2]=2*z3*c33;
}

INLINE float shelf(float v)
{
    return (50.f+v)/(150.f-v)-1.f;
}

INLINE void configure(Platform *s, unsigned tone_changed)
{
    const uint8_t *p=s->knob;
    if (tone_changed) {
        float b=.01f*p[BASS], m=.01f*p[MIDDLE], t=.01f*p[TREBLE];
        if (p[TONESTACK]==BAXANDALL) {
            configure_bax(&s->stack.bax,b,t);
            s->middle=1.25f*shelf(p[MIDDLE]);
        } else {
            passive(&s->stack.passive,p[TONESTACK]==MARSHALL,b,m,t);
        }
    }
    // Static insertion and drive trims. Volume is strictly downstream.
    float g=.01f*p[GAIN], d=.13f+1.44f*g*g;
    float trim=p[TONESTACK]==FENDER ? 12.f : p[TONESTACK]==MARSHALL ? 2.24f : 1.f;
    s->drive=trim*d;
    s->level=(.60f+g)*(.02f*p[VOLUME])/d;
    s->presence=.52f*shelf(p[PRESENCE]);
    s->depth=.45f*shelf(p[DEPTH]);
}

INLINE float lp(float x, float *z, float k)
{
    *z+=k*(x-*z);
    return *z;
}

// A bounded asymmetric plate curve with unit tangent at rest and
// zero slope at both rails. Positive grid excursion runs out of swing first.
INLINE float plate(float x, float skew)
{
    if (x>1.f) x=1.f;
    if (x< -1.f) x=-1.f;
    float q=x*x;
    return x*(1.f+q*(-2.f/3.f+.2f*q))-skew*q*(1.f-.5f*q);
}

INLINE float front(Platform *s, float x)
{
    Lane *l=&s->lane;
    x-=lp(x,&l->input,.00314f);
    x=lp(x,&l->miller,.817f);
    if (!s->knob[JAZZ]) x=3.f*plate(x*(1.f/3.f),-.09f);
    if (s->knob[TONESTACK]==BAXANDALL)
        x=stomp_sample(&s->stack.bax,&l->tone,x,s->middle);
    else x=passive_sample(&s->stack.passive,&l->tone,x);
    // Reduced C7 / R12 || C10 divider with the recovery grid loaded.
    x-=lp(x,&l->coupling,.00157f);
    x+=.65f*(x-lp(x,&l->bright,.46f));
    // Recovery grid Miller pole. Trapezoidal one-pole near 7.4 kHz.
    float v=.346f*(x-l->recovery);
    x=l->recovery+v;
    l->recovery=x+v;
    return x*s->drive;
}

INLINE float stages(Lane *l, float x, float presence, float depth,
                    unsigned jazz, unsigned power, float dt)
{
    if (!jazz) {
        // Grid charge shifts the bias after a hard attack. Limit the
        // stored offset so an external boost cannot mute the next note.
        float e=x-.48f;
        e=e<0.f ? 0.f : e>.8f ? .8f : e;
        float bias=lp(e,&l->charge,dt*(e>l->charge?.012f:.00052f));
        x=plate(x-.22f*bias,.115f);
    }
    // Feedback voicing precedes the push-pull knee, also works standalone.
    float hi=x-lp(x,&l->high,jazz?.32f:.17537888f);
    float lo=lp(x,&l->low,jazz?.0143f:.00717575f);
    x+=presence*hi+depth*lo;
    if (power) {
        // Matched push/pull halves reduce to an odd transfer. Sag follows
        // squared current demand, with distinct supply attack and recharge.
        float demand=x*x;
        float sag=lp(demand,&l->sag,dt*(demand>l->sag?.0026f:.00026f));
        x*=1.f-.32f*sag;
        if (x>.95f) x=.95f;
        if (x< -.95f) x=-.95f;
        x*=1.f-.37f*x*x;
    }
    return x;
}

// Native input triode and tone stack. 11-tap halfband,
// even branch is a pure delay. Filter only the nonlinear residual.
INLINE float halfway(float *z, float x)
{
    float y=.601f*(z[1]+z[2])-.122f*(z[0]+z[3])+.021f*(x+z[4]);
    z[4]=z[3]; z[3]=z[2]; z[2]=z[1]; z[1]=z[0]; z[0]=x;
    return y;
}

INLINE float process(Platform *s, float x)
{
    Lane *l=&s->lane;
    x=front(s,x);
    if (s->knob[JAZZ]) {
        // Pure integer delay for alignment in parallel chains. No resampling.
        float y=stages(l,x,s->presence,s->depth,1,0,1.f);
        x=l->up[4];
        for (int j=4;j>0;j--) l->up[j]=l->up[j-1];
        l->up[0]=y;
    } else {
        float a=l->up[2], b=halfway(l->up,x);
        float y=stages(l,a,s->presence,s->depth,0,s->knob[PA],.5f);
        float z=stages(l,b,s->presence,s->depth,0,s->knob[PA],.5f);
        x=l->delay[1]+.5f*halfway(l->down,z-b);
        l->delay[1]=l->delay[0];
        l->delay[0]=.5f*(y+a);
    }
    return x-lp(x,&l->dc,.00131f);
}
void llfx_process(void *memory, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Platform *s=memory;
    while (frames) {
        unsigned n=frames<8?frames:8;
        unsigned change=!s->ready, tone=change;
        if (change) {
            for (unsigned i=0;i<COUNT;i++) s->knob[i]=p[i];
            s->ready=1;
            s->fade=1.f;
        }
        // Keep the user's PA setting while JAZZ owns the signal path.
        unsigned switching=s->knob[TONESTACK]!=p[TONESTACK] || s->knob[JAZZ]!=p[JAZZ]
                           || (!p[JAZZ] && s->knob[PA]!=p[PA]);
        if (switching && s->fade==0.f) {
            volatile uint8_t *bytes=(volatile uint8_t *)&s->lane;
            for (unsigned i=0;i<sizeof s->lane;i++) bytes[i]=0;
            s->knob[TONESTACK]=p[TONESTACK];
            s->knob[JAZZ]=p[JAZZ];
            s->knob[PA]=p[PA];
            switching=0;
            tone=change=1;
        }
        for (unsigned i=0;i<PA;i++) {
            if (i==TONESTACK) continue;
            int delta=(int)p[i]-s->knob[i];
            if (delta) {
                s->knob[i]+=delta>2?2:delta< -2?-2:delta;
                change=1;
                if (i>=BASS && i<=TREBLE) tone=1;
            }
        }
        if (change) configure(s,tone);
        float step=switching ? -1.f/64.f : 1.f/64.f;
        if (!switching && s->fade==1.f) step=0.f;
        frames-=n;
        for (;n;n--,pcm+=2) {
            s->fade+=step;
            if (s->fade<0.f) s->fade=0.f;
            if (s->fade>1.f) s->fade=1.f;
            float y=process(s,llfx_pcm_to_volts(llfx_mono(pcm)));
            pcm[0]=pcm[1]=llfx_volts_to_pcm(y*s->fade*s->level);
        }
    }
}
