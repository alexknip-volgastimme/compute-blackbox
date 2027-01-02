// SPDX-License-Identifier: GPL-3.0-only
// PLATFORM v1. Mono 48 kHz, calibrated in equivalent input volts.
#ifndef LLFX_DYNAMIC_LATENCY
#define LLFX_DYNAMIC_LATENCY 1 // standalone host builds
#endif
#include "calibration.h"
#define INLINE static inline __attribute__((always_inline))
#include "ritmik-amp/tone.h"
_Static_assert(LLFX_SAMPLE_RATE==48000, "48 kHz required");

enum { GAIN, VOLUME, BASS, MIDDLE, TREBLE, TONESTACK, PRESENCE, DEPTH, PA, JAZZ, OVERSAMPLE, COUNT };
enum { FENDER, MARSHALL, BAXANDALL };

typedef struct {
    ToneMemory tone;
    float input, miller, coupling, bright, high, low, dc;
    float charge, sag;
    float recovery, body, block;
    float up[5], down[5], delay[2];
} Lane;

typedef struct {
    Stack stack;
    Lane lane;
    float drive, level, middle, presence, depth, fade, push, mix;
    uint8_t knob[COUNT], ready;
} Platform;
_Static_assert(sizeof(Platform)==208, "manifest state");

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
    // RV4 audio taper (10% at noon). Keep a clean floor at Gain 0.
    // Static makeup follows the pot, independent of the input envelope.
    float g=.01f*p[GAIN], d, level=.60f+g;
    if (p[JAZZ]) {
        d=.13f+1.44f*g*g;
    } else {
        float tap=g/(9.f-8.f*g);
        // Keep the clean range and the first recovery stage unchanged.
        float upper=g>.4f ? g-.4f : 0.f;
        float boost=84.f*upper*upper;
        d=.13f+9.5f*tap+boost;
        // Drive the second triode independently above 60. Bring its
        // soft knee in gradually so sustained notes survive knob edits.
        float knee=g>.60f ? g-.60f : 0.f;
        if (knee==0.f) s->lane.body=s->lane.block=0.f;
        s->push=90.f*knee*knee;
        s->mix=knee>.10f ? 1.f : 10.f*knee;
        level*=1.f+.55f*tap*tap+.12f*boost;
        // Match the driven PA level at neutral feedback controls. Apply
        // the trim after the amp so pick dynamics and clipping stay intact.
        if (!p[PA]) {
            float cut=.57f*g*g+1.2f*upper;
            level*=1.f-(cut<.317f ? cut : .317f);
        }
    }
    float trim=p[TONESTACK]==FENDER ? 12.f : p[TONESTACK]==MARSHALL ? 2.24f : 1.f;
    s->drive=trim*d;
    s->level=level*(.02f*p[VOLUME])/d;
    if (p[PA]) {
        s->presence=.52f*shelf(p[PRESENCE]);
        s->depth=.45f*shelf(p[DEPTH]);
    }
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
    else if (x< -1.f) x=-1.f;
    float q=x*x;
    return x*(1.f+q*(-2.f/3.f+.2f*q))-skew*q*(1.f-.5f*q);
}

INLINE float front(Platform *s, float x, unsigned jazz, unsigned bax)
{
    Lane *l=&s->lane;
    x-=lp(x,&l->input,.00314f);
    x=lp(x,&l->miller,.817f);
    if (!jazz) x=3.f*plate(x*(1.f/3.f),-.09f);
    if (bax)
        x=stomp_sample(&s->stack.bax,&l->tone,x,s->middle);
    else {
        // Fixed three-pole network. Unroll to keep the three differences live.
        const Passive *k=&s->stack.passive;
        float *z=l->tone.pole;
        float a=x-z[0], b=x-z[1], c=x-z[2];
        z[0]+=k->update[0][0]*a+k->update[0][1]*b+k->update[0][2]*c;
        z[1]+=k->update[1][0]*a+k->update[1][1]*b+k->update[1][2]*c;
        z[2]+=k->update[2][0]*a+k->update[2][1]*b+k->update[2][2]*c;
        x=k->output[0]*a+k->output[1]*b+k->output[2]*c;
    }
    // Reduced C7 / R12 || C10 divider with the recovery grid loaded.
    x-=lp(x,&l->coupling,.00157f);
    x+=.65f*(x-lp(x,&l->bright,.46f));
    // Recovery grid Miller pole. Trapezoidal one-pole near 7.4 kHz.
    float v=.346f*(x-l->recovery);
    x=l->recovery+v;
    l->recovery=x+v;
    return x*s->drive;
}

INLINE float stages(Platform *s, float x, unsigned power, float dt, float high, float low)
{
    Lane *l=&s->lane;
    // Grid charge shifts the bias after a hard attack. Limit the
    // stored offset so an external boost cannot mute the next note.
    float e=x-.48f;
    e=e<0.f ? 0.f : e>.8f ? .8f : e;
    float bias=lp(e,&l->charge,dt*(e>l->charge?.012f:.00052f));
    // VL1.2. Integrate (1-x²)(1-0.9x) for a monotone,
    // asymmetric knee with a stronger second harmonic and flat endpoints.
    x-=.22f*bias;
    if (x>1.f) x=1.f;
    else if (x< -1.f) x=-1.f;
    float q=x*x;
    x=x+q*(-.45f+x*(-1.f/3.f+.225f*x));
    // AC-coupled drive into VL3.1. Limit the added gain to the guitar
    // band and remove the first plate's rectified DC before boosting.
    if (s->push>0.f) {
        float body=lp(x,&l->body,.12f*dt);
        body-=lp(body,&l->block,.011f*dt);
        x+=s->push*body;
        if (x>1.2f) x=1.2f;
        else if (x< -1.2f) x=-1.2f;
        x*=1.f-(1.f/(3.f*1.2f*1.2f))*s->mix*x*x;
    }
    if (power) {
        // Keep both feedback corners fixed when the stage runs at 96 kHz.
        float hi=x-lp(x,&l->high,high);
        float lo=lp(x,&l->low,low);
        x+=s->presence*hi+s->depth*lo;
        // Matched push/pull halves reduce to an odd transfer. Sag follows
        // squared current demand, with distinct supply attack and recharge.
        float demand=x*x;
        float sag=lp(demand,&l->sag,dt*(demand>l->sag?.0026f:.00026f));
        x*=1.f-.32f*sag;
        if (x>.95f) x=.95f;
        else if (x< -.95f) x=-.95f;
        x*=1.f-.37f*x*x;
    }
    return x;
}

// Native input triode and tone stack. 11-tap halfband,
// even branch is a pure delay.
INLINE float halfway(float *z, float x)
{
    float y=.601f*(z[1]+z[2])-.122f*(z[0]+z[3])+.021f*(x+z[4]);
    z[4]=z[3]; z[3]=z[2]; z[2]=z[1]; z[1]=z[0]; z[0]=x;
    return y;
}

INLINE float overdrive(Platform *s, float x, unsigned power, unsigned twice,
                       float dt, float high, float low)
{
    Lane *l=&s->lane;
    float v=twice?l->up[2]:x;
    float y=0.f;
    // One pass at 48 kHz, two phases (integer then fractional) at 96 kHz.
    for (unsigned phase=0; ;phase++) {
        float z=stages(s,v,power,dt,high,low);
        if (!twice) return z;
        // At high drive filter the entire clipped signal. Passing the
        // linear reference around the FIR can leak large treble peaks.
        v-=s->mix*v;
        if (phase) {
            float out=l->delay[1]+.5f*halfway(l->down,z-v);
            l->delay[1]=l->delay[0];
            l->delay[0]=y;
            return out;
        }
        y=.5f*(z+v);
        v=halfway(l->up,x);
    }
}

uint32_t llfx_process(void *memory, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Platform *s=memory;
    uint8_t *k=s->knob;
    uint32_t report=LLFX_LATENCY_UNCHANGED;
    while (frames>=8) {
        const unsigned n=8;
        // Discrete edits fade to silence before clearing the nonlinear and
        // FIR histories. JAZZ ignores PA and rate changes until it exits.
        unsigned switching=k[TONESTACK]!=p[TONESTACK] || k[JAZZ]!=p[JAZZ]
            || (!p[JAZZ] && (k[PA]!=p[PA] || k[OVERSAMPLE]!=p[OVERSAMPLE]));
        unsigned change=!s->ready, tone=change;
        if (change || (switching && s->fade==0.f)) {
            // Publish only when the new signal path takes over.
            // The 11-tap up/down pair adds five 48 kHz frames together.
            unsigned old=s->ready && !k[JAZZ] && k[OVERSAMPLE];
            unsigned next=!p[JAZZ] && p[OVERSAMPLE];
            if (old!=next) report=next ? 5 : 0;
            if (s->ready) {
                volatile uint8_t *bytes=(volatile uint8_t *)&s->lane;
                for (unsigned i=0;i<sizeof s->lane;i++) bytes[i]=0;
            } else {
                s->ready=1;
                s->fade=1.f;
            }
            for (unsigned i=0;i<COUNT;i++) k[i]=p[i];
            switching=0;
            tone=change=1;
        }
        unsigned jazz=k[JAZZ], power=!jazz && k[PA], twice=!jazz && k[OVERSAMPLE];
        unsigned bax=k[TONESTACK]==BAXANDALL;
        // Ignore the feedback controls while the power stage is bypassed.
        // They are picked up with the snapshot at the next mode change.
        // Skip the smoothing loop when all eight control bytes match.
        uint64_t a,b;
        __builtin_memcpy(&a,k,8);
        __builtin_memcpy(&b,p,8);
        if (a!=b) {
            unsigned end=power?PA:TONESTACK;
            for (unsigned i=0;i<end;i++) {
                int delta=(int)p[i]-k[i];
                if (delta && i!=TONESTACK) {
                    k[i]+=delta>2?2:delta< -2?-2:delta;
                    change=1;
                    if (i>=BASS && i<=TREBLE) tone=1;
                }
            }
        }
        if (change) configure(s,tone);
        float fade=s->fade;
        float step=switching ? -1.f/64.f : 1.f/64.f;
        // LLFX calls contain 8 or 16 frames. The 64-frame ramp lands
        // exactly on an 8-frame boundary, even after a reversal.
        unsigned fading=switching || fade<1.f;
        frames-=n;
        // Split at the native front end so JAZZ skips the complete
        // nonlinear loop. This scratch buffer never spans callbacks.
        float buf[8];
        for (unsigned i=0;i<n;i++)
            buf[i]=front(s,llfx_pcm_to_volts(llfx_mono(pcm+2*i)),jazz,bax);
        if (!jazz) {
            float dt=twice?.5f:1.f;
            float high=twice?.17537888f:.32f, low=twice?.00717575f:.0143f;
            for (unsigned i=0;i<n;i++)
                buf[i]=overdrive(s,buf[i],power,twice,dt,high,low);
        }
        for (unsigned i=0;i<n;i++,pcm+=2) {
            float x=buf[i];
            x-=lp(x,&s->lane.dc,.00131f);
            if (fading) {
                fade+=step;
                x*=fade;
            }
            pcm[0]=pcm[1]=llfx_volts_to_pcm(x*s->level);
        }
        s->fade=fade;
    }
    return report;
}
