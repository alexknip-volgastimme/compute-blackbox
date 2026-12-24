// SPDX-License-Identifier: GPL-3.0-only
// PV51 AMP. Full-scale units, mono CPU0, two nonlinear stages at 96 kHz.
#include "volume.h"
#define INL static inline __attribute__((always_inline))
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz required");

typedef struct { float drive, link, b0, b1, level; } Setting;
typedef struct { float b0, b1, a1; } Pole;
typedef struct { float b0, b1, b2, a1, a2; } Filter;
typedef struct { float a, b; } Pair;

// BEGIN FIT
// 48 kHz. First and second drive stored as fourth roots for interpolation.
static __attribute__((noinline)) Setting knot(volatile unsigned i)
{
    if (i == 0) return (Setting){7.2880230722e-01f, 2.7795835241e+00f, 9.1523269036e-01f, -8.8870976862e-01f, -3.9360899105e-02f};
    if (i == 1) return (Setting){9.3064739241e-01f, 2.8908463161e+00f, 9.1419012024e-01f, -8.8975233874e-01f, -3.8540989900e-02f};
    if (i == 2) return (Setting){1.1853881673e+00f, 3.0193628485e+00f, 9.1417851797e-01f, -8.8976394101e-01f, -3.9121709692e-02f};
    if (i == 3) return (Setting){1.4943783067e+00f, 3.1458169803e+00f, 9.1549040137e-01f, -8.8845205761e-01f, -3.9546599615e-02f};
    if (i == 4) return (Setting){1.9251531935e+00f, 3.3592514615e+00f, 9.1490727664e-01f, -8.8903518235e-01f, -3.9029517358e-02f};
    if (i == 5) return (Setting){2.3563964248e+00f, 3.4545217157e+00f, 9.1517635451e-01f, -8.8876610447e-01f, -3.8860624787e-02f};
    if (i == 6) return (Setting){2.5455107405e+00f, 3.5195096933e+00f, 9.1579418105e-01f, -8.8814827794e-01f, -3.8889407424e-02f};
    if (i == 7) return (Setting){2.5964844522e+00f, 3.6565063084e+00f, 9.1616671845e-01f, -8.8777574054e-01f, -3.8914684382e-02f};
    if (i == 8) return (Setting){2.6764890806e+00f, 3.7451747138e+00f, 9.1674978302e-01f, -8.8719267596e-01f, -3.8421086410e-02f};
    if (i == 9) return (Setting){2.8002708223e+00f, 3.7691009470e+00f, 9.1781910509e-01f, -8.8612335390e-01f, -3.7827532596e-02f};
    return (Setting){2.8940703896e+00f, 3.7816665659e+00f, 9.1848558938e-01f, -8.8545686960e-01f, -3.7561448385e-02f};
}

static const Pole inputHP = {9.9867457356e-01f, -9.9867457356e-01f, -9.9734914713e-01f};
static const Pole inputLP = {6.6972712943e-01f, 6.6972712943e-01f, 3.3945425886e-01f};
static const Pole linkHP = {9.9308600385e-01f, -9.9308600385e-01f, -9.8617200769e-01f};
static const Pole linkLP = {4.0344590365e-02f, 4.0344590365e-02f, -9.1931081927e-01f};
static const Pole outputHP = {9.9027765945e-01f, -9.9027765945e-01f, -9.8055531891e-01f};
static const float shelfA = -8.0394245899e-01f;
static const float firstBias = -2.8899526472e-01f;
static const float secondBias = 1.7228440077e-01f;
static const float recoveryG = 9.7209849275e-04f;
static const float recoveryNorm = 9.9980475327e-01f;
static const float recoveryScale = 1.9241068735e-01f;
static const Filter pre = {1.0367091396e+00f, -1.5893706708e+00f, 6.4923618264e-01f, -1.5893706708e+00f, 6.8594532222e-01f};
static const Filter post[] = {
    {1.0042833585e+00f, -1.9967804836e+00f, 9.9255233337e-01f, -1.9967804836e+00f, 9.9683569184e-01f},
    {1.0352484057e+00f, -1.9903821184e+00f, 9.5533629015e-01f, -1.9903821184e+00f, 9.9058469588e-01f},
    {9.9380051802e-01f, -1.9077110168e+00f, 9.2013506262e-01f, -1.9077110168e+00f, 9.1393558064e-01f},
    {3.7205319049e+00f, -1.4146406743e+00f, -2.0869598633e+00f, -1.4146406743e+00f, 6.3357204159e-01f},
    {7.2429853401e-01f, 1.4485970680e+00f, 7.2429853401e-01f, 1.0963092542e+00f, 8.0088488188e-01f},
    {7.6061111921e-01f, -1.0826505287e+00f, 4.8653013222e-01f, -1.0826505287e+00f, 2.4714125143e-01f},
};
// END FIT

enum { GAIN, VOLUME, BASS, MIDDLE, TREBLE, PRESENCE, RESONANCE, KNOBS };
typedef struct {
    float hp, tilt, lp, linkHP, linkLP, dc;
    Pair input, output[sizeof post / sizeof *post];
    float up[3], hist[8];
    Pair first, second, recovery;
    Setting k;
    float bass, treble, presence;
    Pair mid, resonance;
    float mix[5];
    LlfxVolume volume;
    uint8_t knob[KNOBS], eq;
} Amp;
_Static_assert(sizeof(Amp) == 240, "manifest state");

INL float pole(float x, float *s, Pole k)
{
    float y = k.b0*x + *s;
    *s = k.b1*x - k.a1*y;
    return y;
}

INL float filter(float x, Pair *s, Filter k)
{
    float y = k.b0*x + s->a;
    s->a = k.b1*x + s->b - k.a1*y;
    s->b = k.b2*x - k.a2*y;
    return y;
}

INL float saturate(float x)
{
    if (x >= 3) return 1;
    if (x <= -3) return -1;
    float q = x*x;
    return x*(27+q)/(27+9*q);
}

// Approximate integral of the rational saturator. Outside the knees the
// primitive continues linearly. Cache the previous argument and area.
INL float area(float x)
{
    float a = x<0 ? -x : x;
    if (a>=3) return a-.651598619f;
    float q = x*x;
    return q*(.5f+q*(.084752757f+.00135829f*q))/(1+q*(.317220598f+q*.017359398f));
}

INL float adaa(float x, Pair *prev)
{
    float p = prev->a, a = prev->b;
    float b = area(x);
    *prev = (Pair){x,b};
    float d = x-p;
    // Use the midpoint where subtracting nearby areas loses precision.
    if (d<.01f && d>-.01f) return saturate(.5f*(x+p));
    return (b-a)/d;
}

INL float nonlinear(Amp *s, float x)
{
    x = adaa(s->k.drive*x + firstBias, &s->first) - saturate(firstBias);
    x = pole(x, &s->linkHP, linkHP);
    x = pole(x, &s->linkLP, linkLP);
    // Trapezoidal state-variable bell for the low-frequency interstage
    // response. Avoid nearly cancelling biquad coefficients at 96 kHz.
    float band = recoveryNorm*(s->recovery.a + recoveryG*(x-s->recovery.b));
    s->recovery.a = 2*band - s->recovery.a;
    s->recovery.b += 2*recoveryG*band;
    x += recoveryScale*band;
    return adaa(s->k.link*x + secondBias, &s->second) - saturate(secondBias);
}

INL float core(Amp *s, float x)
{
    x = pole(x, &s->hp, inputHP);
    x = pole(x, &s->tilt, (Pole){s->k.b0,s->k.b1,shelfA});
    x = pole(x, &s->lp, inputLP);
    x = filter(x, &s->input, pre);

    // At 96 kHz: 3 interpolation + 0.5 per ADAA + 4 decimation = 4 host frames.
    float *u=s->up, *h=s->hist;
    float first=nonlinear(s,.5625f*(u[1]+u[0]) - .0625f*(u[2]+x));
    float next=nonlinear(s,u[0]);
    u[2]=u[1]; u[1]=u[0]; u[0]=x;
    float y=-0.02740294700f*(first+h[7]) - 0.05146435700f*(h[0]+h[6])
            + 0.05718975000f*(h[1]+h[5]) + 0.30179893300f*(h[2]+h[4]) + 0.43975724200f*h[3];
    h[7]=h[5];
    h[6]=h[4];
    h[5]=h[3];
    h[4]=h[2];
    h[3]=h[1];
    h[2]=h[0];
    h[1]=first; h[0]=next;
    return y;
}

// Fixed response of the complete reference, separate from the drive tap.
INL float voicing(Amp *s, float x)
{
    x = pole(x, &s->dc, outputHP);
    for (unsigned i=0; i<sizeof post / sizeof *post; ++i)
        x = filter(x, &s->output[i], post[i]);
    return x*s->k.level;
}

INL float low(float x, float *z, float k)
{
    float d = k*(x - *z);
    float y = *z + d;
    *z = y + d;
    return y;
}

// Relative correction. Fixed poles keep automation stable. Wide mid bell,
// low/high shelves, then resonance and presence independent of drive.
INL float tone(Amp *s, float x)
{
    const float *m = s->mix;
    x += m[0]*low(x, &s->bass, .01164433f);
    x += m[1]*filter(x, &s->mid, (Filter){.05838695f,0,-.05838695f,-1.87651782f,.88322610f});
    x += m[2]*(x-low(x, &s->treble, .11373030f));
    x += m[3]*(x-low(x, &s->presence, .23063701f));
    x += m[4]*filter(x, &s->resonance, (Filter){.00537751f,0,-.00537751f,-1.98909117f,.98924497f});
    return x;
}

INL float fourth(float x) { x *= x; return x*x; }
INL float lerp(float a, float b, float t) { return a + t*(b-a); }
INL float amount(float x) { return x*(.8f+.24f*x); }

INL void controls(Amp *s, const uint8_t *p)
{
    unsigned cold = !s->volume.phase;
    if (cold) {
        s->first = (Pair){firstBias,area(firstBias)};
        s->second = (Pair){secondBias,area(secondBias)};
    }
    unsigned dirty = cold ? 127 : 0;
    for (unsigned i=0; i<KNOBS; ++i) {
        int target = p[i]>100 ? 100 : p[i];
        int delta = target - s->knob[i];
        if (!delta) continue;
        if (!cold && i!=VOLUME) delta = delta>1 ? 1 : (delta< -1 ? -1 : delta);
        s->knob[i] += delta;
        dirty |= 1u<<i;
    }
    const uint8_t *v = s->knob;
    if (dirty & 1) {
        unsigned i = v[GAIN]/10;
        float t = .1f*(v[GAIN]-10*i);
        Setting a = knot(i), b = knot(i+1);
        s->k.drive = fourth(lerp(a.drive,b.drive,t));
        s->k.link = fourth(lerp(a.link,b.link,t));
        s->k.b0 = lerp(a.b0,b.b0,t);
        s->k.b1 = lerp(a.b1,b.b1,t);
        s->k.level = lerp(a.level,b.level,t);
    }
    if (dirty & 2) llfx_volume_set(&s->volume,v[VOLUME]);
    if (dirty & 124) {
        float b = (v[BASS]-50)*.02f, m = (v[MIDDLE]-50)*.02f;
        float t = (v[TREBLE]-50)*.02f;
        s->mix[0] = amount(b*(1-.12f*m));
        s->mix[1] = amount(m*(1-.14f*t));
        s->mix[2] = amount(t*(1-.10f*m));
        s->mix[3] = amount((v[PRESENCE]-50)*.017f);
        s->mix[4] = amount((v[RESONANCE]-50)*.022f);
        s->eq = b!=0 || m!=0 || t!=0 || v[PRESENCE]!=50 || v[RESONANCE]!=50;
        if (!s->eq) {
            s->bass = s->treble = s->presence = 0;
            s->mid = s->resonance = (Pair){0,0};
        }
    }
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Amp *s = state;
    while (frames) {
        controls(s,p);
        unsigned n = frames>8 ? 8 : frames;
        frames -= n;
        for (; n; --n, pcm+=2) {
            float x = llfx_mono(pcm)*(1.f/LLFX_FS);
            float y = voicing(s,core(s,x));
            if (s->eq) y = tone(s,y);
            pcm[0] = pcm[1] = llfx_audio_sample(y*llfx_volume_tick(&s->volume)*LLFX_FS);
        }
    }
}
