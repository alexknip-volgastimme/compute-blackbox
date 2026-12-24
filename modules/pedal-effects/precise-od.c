// SPDX-License-Identifier: GPL-3.0-only
// Dwarven Hammer, AC excursions in volts, kOhm, mA and nF.
// Feedback-port approximation and halfband adapted from Tommy OD v3.
#include "calibration.h"
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz only");
#define INLINE static inline __attribute__((always_inline))

typedef struct {
    float port, knee, load, tone, boost;
} Coef;

typedef struct {
    float up[7], down[7], exact[3];
    int32_t dry[14];
    unsigned index;
    float c2, c3, leg, feedback, c7, c5, c1, c4, c6;
    float drive, bright, attack, volume, mix;
    Coef c;
    float half;     // previous 192 kHz midpoint
    float inverse;  // strictly positive after first configure
} Precise;
_Static_assert(sizeof(Precise)==212, "state_bytes");

INLINE float log_positive(float x)
{
    union {float f; unsigned u;} a={x};
    int e=(int)(a.u>>23)-127;
    a.u=(a.u&0x7fffff)|0x3f800000;
    float z=a.f-1.f;
    return .69314718f*e+z*(.99679642f+z*(-.46771261f+z*(.21972816f-.05566478f*z)));
}

// v + Is/G * exp(v/Vt) = u for the conducting 1N4148.
// Solve around v=knee=Vt*ln(G*Vt/Is), using the odd reflection.
INLINE float junction(float u,const Coef *c)
{
    const float vt=.0453f;
    float v=__builtin_fabsf(u);
    // Small-signal correction for both branches, odd approximation to sinh.
    if (v<.10f) {
        float z=u*(1.f/vt), z2=z*z;
        return u-5.04e-6f*c->port*z*(1.f+z2*(.1639f+.0096f*z2));
    }
    float knee=c->knee;
    float x=(v-knee)*(1.f/vt)-1.f;
    float y;
    if (x<0.f) {
        // Fit omega(1+x)^(1/8) on the reachable interval [-8.67,0].
        float r=1.f+x*(.062378904f+x*(-.006001095f+x*(.0003368664f
                +x*(.00027826338f+.000020722836f*x))));
        r*=r; r*=r;
        y=v-vt*r*r;
    } else if (x<48.f) {
        float a=x*(.49452366f+x*(3.25047065f+.05647869f*x));
        float b=1.f+x*(6.54884991f+x*(1.02275381f+.00850642f*x));
        y=knee+vt*(a/b);
    } else {
        float t=1.f+x;
        float l=log_positive(t);
        y=knee+vt*(l-l/(t-.5f*l+1.f));
    }
    return u<0.f ? -y : y;
}

INLINE float glide(float value,float target)
{
    float d=target-value;
    return __builtin_fabsf(d)<.00001f ? target : value+.08f*d;
}

INLINE void configure(Precise *s,const uint8_t *p)
{
    float drive=.01f*p[0], bright=.01f*p[2];
    unsigned n=p[3];
    // C17, C15, C14, C12, C11, C10 plus the unswitched 120 pF.
    float cap=n<=3 ? (n<2 ? 470.f : n<3 ? 220.f : 100.f) : (n<5 ? 68.f : n<6 ? 47.f : 33.f);
    float attack=1.f/(1.f+.192f*(cap+.12f));
    if (s->inverse && drive==s->drive && bright==s->bright && attack==s->attack) return;
    if (s->inverse) {
        drive=glide(s->drive,drive);
        bright=glide(s->bright,bright);
        attack=glide(s->attack,attack);
    }
    s->drive=drive;
    s->bright=bright;
    s->attack=attack;
    Coef *c=&s->c;
    float r=10.f+500.f*3.f*drive/(17.f-14.f*drive);
    float g=1.f/r+.384f*.047f;
    c->port=1.f/g;
    c->knee=.0453f*log_positive(g*(.0453f/2.52e-6f));

    // Both ends of B5K sit at the same AC voltage. C5 current splits
    // between the R7 node (loading C7) and the inverting input (R8).
    c->tone=1.f/(.220f+5.f*bright*(1.f-bright)+1.f/(.192f*220.f));
    c->load=(1.f-bright)*c->tone;
    c->boost=3.9f*bright*c->tone;
    s->inverse=1.f/(43.34f+c->load);
}

INLINE float rail(float v)
{
    return v>3.f ? 3.f : v< -3.f ? -3.f : v;
}

INLINE float step(Precise *s,float x,float next,float inverse)
{
    Coef *c=&s->c;
    float d=(x-s->leg)*s->attack;
    float i=x-s->leg-d;
    s->leg+=2.f*d;
    // R16 current at 96 kHz. The interpolator already holds the following
    // point, so midpoint interpolation needs no extra input or delay.
    float inext=(next-s->leg)*(1.f-s->attack);
    // C8 and the diodes alone run at 192 kHz. Two trapezoidal updates
    // of the companion voltage followed by symmetric 1:2:1 decimation.
    float v=junction(c->port*(i+.018048f*s->feedback),c);
    float h=junction(c->port*(.5f*(i+inext)+.018048f*(2.f*v-s->feedback)),c);
    s->feedback+=2.f*(h-v);
    float y=.5f*v+.25f*(s->half+h);
    s->half=h;
    float a=(rail(x+y)+42.24f*s->c7+c->load*s->c5)*inverse;
    float diff=a-s->c5;
    s->c7=2.f*a-s->c7;
    s->c5+=2.f*(1.f/42.24f)*c->tone*diff;
    return rail(a+c->boost*diff);
}

// Odd phase of each 15-tap FIR. Interpolation is flat to 15 kHz.
// Decimation compensates the top-end droop of IC1.2 and midpoint averaging.
INLINE float halfway(float *h,float x,float a,float b,float c,float d)
{
    float y=a*(h[2]+h[3])-b*(h[1]+h[4])+c*(h[0]+h[5])-d*(x+h[6]);
    h[6]=h[5]; h[5]=h[4]; h[4]=h[3]; h[3]=h[2];
    h[2]=h[1]; h[1]=h[0]; h[0]=x;
    return y;
}

INLINE float hp(float x,float *z,float k)
{
    float v=x-*z;
    float d=k*v;
    *z+=2.f*d;
    return v-d;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Precise *s=state;

    float vol=.01f*p[1], mix=.01f*p[4];
    if (!s->inverse) {
        s->volume=vol; s->mix=mix;
    }
    configure(s,p);
    float inverse=s->inverse;
    float volume=glide(s->volume,vol), dry=glide(s->mix,mix);
    float scale=1.f/(float)frames;
    float dv=(volume-s->volume)*scale, dm=(dry-s->mix)*scale;
    unsigned parallel=dry>0.f || s->mix>0.f;
    for (unsigned i=0;i<frames;i++,pcm+=2) {
        float x=llfx_pcm_to_volts(llfx_mono(pcm));
        x=hp(hp(x,&s->c2,.00125921f),&s->c3,.00103337f)*.98f;
        float full=s->up[3];
        float mid=halfway(s->up,x,.61593418f,.15561161f,.05123395f,.01155652f);
        float next=s->up[3];
        float even=0.f,odd=0.f;
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
        for (unsigned j=0;j<2;j++) {
            even=odd;
            odd=step(s,full,mid,inverse);
            full=mid; mid=next;
        }
        float interp=halfway(s->down,odd,.661078778f,.215159645f,.068108969f,.014028102f);
        float y=.5f*(s->exact[2]+interp);
        s->exact[2]=s->exact[1]; s->exact[1]=s->exact[0]; s->exact[0]=even;
        y=hp(hp(hp(y,&s->c1,.0001031257f),&s->c4,.000320410f),&s->c6,.0001031257f);
        s->volume+=dv;
        int32_t wet=llfx_volts_to_pcm(.96f*y*s->volume);
        // Keep L/R history primed for automation even at zero mix.
        unsigned j=s->index;
        int32_t l=pcm[0],r=pcm[1];
        if (parallel) {
            s->mix+=dm;
            pcm[0]=llfx_audio_sample(wet+s->mix*s->dry[j]);
            pcm[1]=llfx_audio_sample(wet+s->mix*s->dry[j+1]);
        } else {
            pcm[0]=pcm[1]=wet;
        }
        s->dry[j]=l; s->dry[j+1]=r;
        s->index=j==12?0:j+2;
    }
    s->volume=volume; s->mix=dry;
}
