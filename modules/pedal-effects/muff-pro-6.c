// SPDX-License-Identifier: GPL-3.0-only
// Alex Knip's MUFF PRO, capture 01. Effective stage variables in volts.
// The two silicon feedback loops run at 96 kHz. See MUFF-PRO.md.
#include "calibration.h"
#include "dsp.h"

typedef struct {
    float drive, coupling, loading, tone, volume, stock, dry;
} Controls;
typedef struct {
    float node, charge;
} Stage;
typedef struct {
    float in_dc, pre, bias, sustain_dc, inter_dc;
    Stage first, second;
    float shelf, out_dc, recovery_dc, recovery;
    float bass, treble, low, high;
    float in[7], mid[7], delay[3];
    int32_t dry[14];
    unsigned index, key, remaining;
    Controls current, target;
} Muff;
_Static_assert(sizeof(Muff)==260, "manifest state size");

INLINE float positive(float x) { return x > 0.f ? x : 0.f; }

// Trapezoidal one-pole, k = tan(pi*f/fs)/(1+tan(pi*f/fs)).
INLINE float pole(float x, float *s, float k)
{
    float delta = k*(x-*s);
    float v = *s+delta;
    *s = v+delta;
    return v;
}

// Closed-loop voltage estimate with a polarity-dependent knee. The part
// removed by the diode pair charges its series capacitor with the same sign.
INLINE float clip(Stage *s, float x, float k, float pos, float neg,
                  float curve, float amount, float charge)
{
    float open = s->node+k*(x-s->node);
    float d = open-s->charge;
    float excess = positive(__builtin_fabsf(d)-(d>0.f ? pos : neg));
    float loss = (d>0.f ? excess : -excess)*amount*(1.f-1.f/(1.f+curve*excess));
    s->charge += charge*loss;
    s->node = open-loss;
    return s->node;
}

INLINE float circuit(Muff *s, float x)
{
    const Controls *c = &s->current;
    float v = x-pole(x,&s->in_dc,.002530237f);
    float m = pole(v-s->bias,&s->pre,.5163683f);
    float z = m/(1.f+positive(m)*.664875f+positive(-m)*1.416211f);
    z = z>.451211f ? .451211f : z<-.184284f ? -.184284f : z;
    s->bias += .002528776f*(1.213471f*positive(v-.145949f)-s->bias);
    s->in_dc += .002225295f*(z-m);

    float r = z-pole(z,&s->sustain_dc,c->coupling);
    float a = clip(&s->first,r*c->drive,.66256064f,.024f,.056f,
                   .1514412f,.8916727f,.001030661f);
    s->sustain_dc += c->loading*(a-r*c->drive);
    float u = a-pole(a,&s->inter_dc,.004367527f);
    float b = clip(&s->second,u*2.367402f,.079600985f,.197533f,.239949f,
                   3.626661f,.9999f,.002379503f);
    s->inter_dc -= .001367527f*(b*(1.f/2.367402f)-u);
    b += .24498165f*pole(b,&s->shelf,.03555938f);
    b -= pole(b,&s->out_dc,.001016436f);
    b -= pole(b,&s->recovery_dc,.001022758f);
    return pole(b,&s->recovery,.70710678f);
}

// Civil War / Red Army. Solve both loaded nodes with the 100k pot between
// them. The second state is the voltage across the 3.9 nF input capacitor.
INLINE float sovtek(Muff *s, float x, float t)
{
    const float l=1.f/20000, h=1.f/22000, p=1.f/100000;
    const float a=1.f/(2*LLFX_SAMPLE_RATE*10e-9f);
    const float b=1.f/(2*LLFX_SAMPLE_RATE*3.9e-9f);
    const float al=a*(l+p), ap=a*p, bh=b*(h+p), bp=b*p;
    const float inv=1.f/((1.f+al)*(1.f+bh)-ap*bp);
    float lo=s->low+al*x, hi=s->high+bh*x;
    float low=((1.f+bh)*lo-ap*hi)*inv;
    float cap=((1.f+al)*hi-bp*lo)*inv;
    s->low=2.f*low-s->low;
    s->high=2.f*cap-s->high;
    return low+t*(x-cap-low);
}

INLINE float tone_stack(Muff *s, float x)
{
    // Relative to fully open Tone. The measured pot introduces a high
    // shelf as it opens. Keep both paths warm for switching under signal.
    float t=s->current.tone;
    float d=t*(.42f+.58f*t), d2=d*d;
    float level=.592f+.12f*d+.288f*d2;
    float bass=pole(x,&s->bass,.000885f+.00086f*d2);
    float u=level*x+(.98f-.04f*d+.06f*d2-level)*bass;
    float low=pole(u,&s->treble,.0337f-.0249f*d+.0124f*d2);
    float pro=low+d*(u-low);
    return pro+s->current.stock*(sovtek(s,x,t)-pro);
}

// Tommy OD's 15-tap half-band pair. The integer branch meets the
// interpolated branch seven input frames later, including decimation.
INLINE float halfway(float *h, float x)
{
    float y=.62403951f*(h[2]+h[3])-.16664168f*(h[1]+h[4])
           +.06176405f*(h[0]+h[5])-.01916188f*(x+h[6]);
    h[6]=h[5]; h[5]=h[4]; h[4]=h[3]; h[3]=h[2];
    h[2]=h[1]; h[1]=h[0]; h[0]=x;
    return y;
}

INLINE void configure(Muff *s, const uint8_t *p)
{
    unsigned key=1u+p[0]+(p[1]<<7)+(p[2]<<14)+(p[3]<<21)+(p[4]<<22)+((unsigned)p[5]<<23);
    if (s->key==key) return;
    float u=p[0]*.01f, v=p[2]*.01f;
    float u3=u*u*u;
    float drive=14.175f*exp2_control(5.809f*u);
    // Fitted effective series pole. Scale both currents with C4.
    float scale=p[4] ? .1f : 1.f;
    float hz=164.f-105.f*u+241.f*u3*u3;
    float g=hz*(3.14159265f/96000.f)*scale;
    float load=-40.f+u*(52.f+u*(42.f-46.f*u));
    s->target.drive=drive;
    s->target.coupling=g/(1.f+g);
    s->target.loading=scale*load*(6.28318531f/96000.f)/drive;
    s->target.tone=p[1]*.01f;
    s->target.volume=1.10f*v*(.5f+.5f*v);
    s->target.stock=p[3];
    s->target.dry=p[5]*.01f;
    s->remaining=s->key ? 256 : 1;
    s->key=key;
}

INLINE void advance(Muff *s)
{
    float f=1.f/s->remaining;
#define MOVE(field) s->current.field += f*(s->target.field-s->current.field)
    MOVE(drive); MOVE(coupling); MOVE(loading); MOVE(tone);
    MOVE(volume); MOVE(stock); MOVE(dry);
#undef MOVE
    --s->remaining;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Muff *s=state;
    configure(s,p);
    for (unsigned i=0;i<frames;++i,pcm+=2) {
        if (s->remaining) advance(s);
        float x=llfx_pcm_to_volts(llfx_mono(pcm));
        float full=s->in[3], mid=halfway(s->in,x);
        float even=circuit(s,full);
        __asm__ volatile("" ::: "memory");
        float odd=circuit(s,mid);
        float y=.5f*(s->delay[2]+halfway(s->mid,odd));
        s->delay[2]=s->delay[1]; s->delay[1]=s->delay[0]; s->delay[0]=even;
        int32_t wet=llfx_volts_to_pcm(tone_stack(s,y)*s->current.volume);
        unsigned j=s->index;
        int32_t l=s->dry[j], r=s->dry[j+1];
        s->dry[j]=pcm[0]; s->dry[j+1]=pcm[1]; s->index=j==12?0:j+2;
        pcm[0]=llfx_audio_sample(wet+s->current.dry*l);
        pcm[1]=llfx_audio_sample(wet+s->current.dry*r);
    }
}
