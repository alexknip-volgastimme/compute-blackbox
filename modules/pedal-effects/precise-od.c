// SPDX-License-Identifier: GPL-3.0-only
// Dwarven Hammer, AC excursions in volts, kOhm, mA and nF.
// Feedback-port approximation and halfband adapted from Tommy OD v3.
#include "calibration.h"
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz only");
#define INLINE static inline __attribute__((always_inline))

typedef struct {
    float port, knee, attack, load, tone, boost;
} Coef;

typedef struct {
    float up[7], down[7], exact[3];
    int32_t dry[14];
    unsigned index;
    float c2, c3, leg, feedback, c7, c5, c1, c4, c6;
    float drive, bright, attack, volume, mix;
    Coef c;
    unsigned ready;
} Precise;
_Static_assert(sizeof(Precise)==212, "state_bytes");

INLINE float log_positive(float x)
{
    union {float f; unsigned u;} a={x};
    int e=(int)(a.u>>23)-127;
    a.u=(a.u&0x7fffff)|0x3f800000;
    float t=(a.f-1.f)/(a.f+1.f);
    return .69314718f*e+2.f*t*(1.f+t*t*(1.f/3.f+.2f*t*t));
}

// v + Is/G * exp(v/Vt) = u for the conducting 1N4148.
// Solve around v=knee=Vt*ln(G*Vt/Is), using the odd reflection.
INLINE float junction(float u,float knee)
{
    const float vt=.0453f;
    float v=__builtin_fabsf(u);
    float x=(v-knee)/vt-1.f;
    float y;
    if (x<0.f) {
        float a=1.f-x*(.64240725f+.03543642f*x);
        float b=1.f-x*(.77179368f-x*(.05700644f-.02236945f*x));
        float r=a/b;
        r*=r;
        y=v-vt*r*r*(v<.1f ? v*10.f : 1.f);
    } else if (x<48.f) {
        float a=x*(.49452366f+x*(3.25047065f+.05647869f*x));
        float b=1.f+x*(6.54884991f+x*(1.02275381f+.00850642f*x));
        y=knee+vt*(a/b);
    } else {
        float t=1.f+x;
        y=knee+vt*log_positive(t-log_positive(t));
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
    if (s->ready && drive==s->drive && bright==s->bright && attack==s->attack) return;
    if (s->ready) {
        drive=glide(s->drive,drive);
        bright=glide(s->bright,bright);
        attack=glide(s->attack,attack);
    }
    s->drive=drive;
    s->bright=bright;
    s->attack=attack;
    Coef *c=&s->c;
    float r=10.f+500.f*3.f*drive/(17.f-14.f*drive);
    float g=1.f/r+.192f*.047f;
    c->port=1.f/g;
    c->knee=.0453f*log_positive(g*(.0453f/2.52e-6f));
    c->attack=attack;
    // Both ends of B5K sit at the same AC voltage. C5 current splits
    // between the R7 node (loading C7) and the inverting input (R8).
    c->tone=1.f/(.220f+5.f*bright*(1.f-bright)+1.f/(.192f*220.f));
    c->load=(1.f-bright)*c->tone;
    c->boost=3.9f*bright*c->tone;
}

INLINE float rail(float v)
{
    return v>3.f ? 3.f : v< -3.f ? -3.f : v;
}

INLINE float step(Precise *s,float x,float inverse)
{
    Coef *c=&s->c;
    float d=(x-s->leg)*c->attack;
    float i=x-s->leg-d;
    s->leg+=2.f*d;
    float u=c->port*(i+.009024f*s->feedback);
    float v=junction(u,c->knee);
    s->feedback=2.f*v-s->feedback;
    float a=(rail(x+v)+42.24f*s->c7+c->load*s->c5)*inverse;
    float diff=a-s->c5;
    s->c7=2.f*a-s->c7;
    s->c5+=2.f*(1.f/42.24f)*c->tone*diff;
    return rail(a+c->boost*diff);
}

INLINE float halfway(float *h,float x)
{
    float y=.62403951f*(h[2]+h[3])-.16664168f*(h[1]+h[4])
           +.06176405f*(h[0]+h[5])-.01916188f*(x+h[6]);
    h[6]=h[5]; h[5]=h[4]; h[4]=h[3]; h[3]=h[2];
    h[2]=h[1]; h[1]=h[0]; h[0]=x;
    return y;
}

INLINE float hp(float x,float *z,float k)
{
    float d=k*(x-*z);
    *z+=2.f*d;
    return x-(*z-d);
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Precise *s=state;
    configure(s,p);
    float inverse=1.f/(43.34f+s->c.load);
    float vol=.01f*p[1], mix=.01f*p[4];
    if (!s->ready) {
        s->volume=vol; s->mix=mix; s->ready=1;
    }
    float volume=glide(s->volume,vol), dry=glide(s->mix,mix);
    float dv=(volume-s->volume)/(float)frames, dm=(dry-s->mix)/(float)frames;
    unsigned parallel=dry>0.f || s->mix>0.f;
    for (unsigned i=0;i<frames;i++,pcm+=2) {
        float x=llfx_pcm_to_volts(llfx_mono(pcm));
        x=hp(hp(x,&s->c2,.00126f),&s->c3,.001033f)*.98f;
        float full=s->up[3], mid=halfway(s->up,x);
        float even=step(s,full,inverse);
        float odd=step(s,mid,inverse);
        float y=.5f*(s->exact[2]+halfway(s->down,odd));
        s->exact[2]=s->exact[1]; s->exact[1]=s->exact[0]; s->exact[0]=even;
        y=hp(hp(hp(y,&s->c1,.000103f),&s->c4,.00032f),&s->c6,.000103f);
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
