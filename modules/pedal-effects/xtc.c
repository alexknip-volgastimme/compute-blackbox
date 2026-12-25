// SPDX-License-Identifier: GPL-3.0-only
// XTC AMP. Blue, normal mode. Empirical converter-FS model.
// Offline references and calibration procedure in XTC.md.
#include "amp-volume.h"
#include "eq_svf.h"
#define INL static inline __attribute__((always_inline))
#define OUTPUT_LEVEL 1.55955250f // +3.86 dB library level trim
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz required");

enum { GAIN, VOLUME, BASS, MIDDLE, TREBLE, PRESENCE, RESONANCE, BOOST, KNOBS };
typedef struct {
    float z[13], previous, half[7], whole[4];
    EqHistory fixed[3], middle, depth;
    float bass, treble, presence, mix[5];
    float drive, boost, boost_step, boost_low;
    LlfxVolume volume;
    uint8_t knob[KNOBS];
    unsigned ramp;
} Amp;
_Static_assert(sizeof(Amp) == 216, "XTC state");

INL float low(float x, float *s, float k)
{
    float d = k*(x-*s);
    float y = *s+d;
    *s = y+d;
    return y;
}

// PV52 round knee. Continuous first derivative and a finite overload slope.
INL float knee(float x)
{
    float q = x*x;
    if (q <= 1.f) return x*(1.f-.2f*q);
    return __builtin_copysignf(1.f-.2f/q,x);
}

// The three stages use separate operating points. Rectified interstage
// voltage moves the last operating point only on positive excursions.
INL float preamp(Amp *s, float x)
{
    float *z = s->z;
    float u = knee(x*5.629959114e+01f + (3.230322492e-01f)) - knee(3.230322492e-01f);
    u -= low(u,z+4,1.698932228e-03f);
    u += (-5.064405242e-01f)*low(u,z+5,8.459961369e-03f);
    u = low(u,z+6,5.860888084e-02f);
    u = knee(u*6.079988911e+00f + (-8.170694294e-02f)) - knee(-8.170694294e-02f);
    u -= low(u,z+7,3.476921953e-03f);
    u += (7.918116368e-02f)*low(u>0 ? u : 0.f,z+8,3.640094939e-02f);
    u = low(u,z+9,8.515820066e-02f);
    u = knee(u*9.916588770e+00f + (1.512220273e-01f)) - knee(1.512220273e-01f);
    return u + (2.930703198e-01f)*u*u;
}

// Midpoint interpolation, then a symmetric 15-tap halfband decimator.
// Midpoint is 1/2 frame behind, FIR adds 7/2 frames. No block latency.
INL float oversample(Amp *s, float x)
{
    float h = preamp(s,.5f*(x+s->previous));
    float w = preamp(s,x);
    s->previous = x;
    float *a = s->half, *b = s->whole;
    float y = .499758871f*b[3] - .000676006725f*(h+a[6])
            + .0127123804f*(a[0]+a[5]) - .0627099142f*(a[1]+a[4])
            + .300794105f*(a[2]+a[3]);
    for (int i=6; i>0; --i) a[i]=a[i-1];
    for (int i=3; i>0; --i) b[i]=b[i-1];
    a[0]=h;
    b[0]=w;
    return y;
}

// Relative controls: keep the fitted reference intact at noon / presence 7.
// Always clock the histories, even at the reference settings.
INL float tone(Amp *s, float x)
{
    const float *m = s->mix;
    float unused;
    x += m[0]*low(x,&s->bass,.010364f);
    x += m[1]*eq_integrate(&s->middle,x,.042569f,.93838f,.039945f,&unused)*1.5f;
    x += m[2]*(x-low(x,&s->treble,.10048f));
    return x;
}

INL float output(Amp *s, float x)
{
    x -= low(x,s->z+10,1.669367615e-02f);
    x = eq_section_tick(&(EqSection){6.751971876e-02f,8.248952418e-01f,5.569669474e-02f,1.f,-1.394647392e+00f,0.f},s->fixed+1,x);
    x += 1.056254575e+00f*low(x,s->z+11,1.451928230e-01f);
    x = tone(s,x);
    x = eq_section_tick(&(EqSection){4.687222519e-03f,9.933380726e-01f,4.655996582e-03f,1.f,8.736361814e+00f,0.f},s->fixed,x);
    x = eq_section_tick(&(EqSection){5.979128622e-01f,2.775360820e-01f,1.659423931e-01f,1.f,1.186470596e+01f,0.f},s->fixed+2,x);
    x = low(x,s->z+12,5.485334212e-01f);
    float unused;
    x += s->mix[3]*(x-low(x,&s->presence,.18454f));
    x += s->mix[4]*eq_integrate(&s->depth,x,.006218f,.9944f,.006183f,&unused)*.9f;
    return (-2.500197139e-02f)*x;
}

INL float amount(float x) { return x*(.8f+.24f*x); }

INL void controls(Amp *s, const uint8_t *p)
{
    unsigned cold = !s->volume.phase;
    uint8_t *v = s->knob;
    if (!cold && v[0]==p[0] && v[1]==p[1] && v[2]==p[2] && v[3]==p[3] &&
        v[4]==p[4] && v[5]==p[5] && v[6]==p[6] && v[7]==p[7]) return;

    unsigned dirty = cold ? 255 : 0;
    for (unsigned i=0; i<KNOBS; ++i) {
        int target = i==BOOST ? !!p[i] : (p[i]>100 ? 100 : p[i]);
        int d = target-v[i];
        if (!d) continue;
        if (!cold && i!=VOLUME) d = d>1 ? 1 : (d< -1 ? -1 : d);
        v[i] += d;
        dirty |= 1u<<i;
    }
    if (dirty & (1u<<VOLUME)) amp_volume_set(&s->volume,v[VOLUME],OUTPUT_LEVEL);
    if (dirty & (1u<<GAIN)) {
        // Log taper. Spread cleanup over the lower half, slow the change
        // through crunch, then approach +13 dB at full travel.
        float g = (v[GAIN]-50)*.02f;
        s->drive = eq_exp2(g*(g<0 ? 3.6f-4.4f*g : 3.6f-1.45f*g));
    }
    if (dirty & (1u<<BOOST)) {
        if (cold) s->boost = v[BOOST];
        else {
            s->boost_step = (v[BOOST]-s->boost)*(1.f/256.f);
            s->ramp = 256;
        }
    }
    if (dirty & 124u) {
        float b = (v[BASS]-50)*.02f, m = (v[MIDDLE]-50)*.02f;
        float t = (v[TREBLE]-50)*.02f;
        s->mix[0] = amount(b*(1-.18f*m)-.06f*m);
        s->mix[1] = amount(m*(1-.10f*t)-.09f*b-.07f*t);
        s->mix[2] = amount(t*(1-.12f*m)-.05f*b);
        s->mix[3] = amount((v[PRESENCE]-70)*.017f);
        s->mix[4] = amount((v[RESONANCE]-50)*.022f);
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
            __asm__ volatile("" ::: "memory");
            float x = llfx_mono(pcm)*(1.f/LLFX_FS);
            x -= low(x,s->z,2.701816743e-03f);
            x += (-9.479890283e-01f)*low(x,s->z+1,6.726743031e-02f);
            x += (-8.210338281e-01f)*low(x,s->z+2,3.118130913e-01f);
            x = low(x,s->z+3,4.281129324e-01f);
            if (s->ramp)
                s->boost = --s->ramp ? s->boost+s->boost_step : s->knob[BOOST];
            // Blue/Boost ratio: broad extra gain with less lift above 1 kHz.
            float bottom = low(x,&s->boost_low,.061512f);
            x += s->boost*(1.84f*x+.69f*bottom);
            float y = output(s,oversample(s,x*s->drive));
            pcm[0] = pcm[1] = llfx_audio_sample(y*llfx_volume_tick(&s->volume)*LLFX_FS);
        }
    }
}
