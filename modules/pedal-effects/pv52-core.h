// SPDX-License-Identifier: GPL-3.0-only
// PV52 Lead drive shared by AMP v4 and DISTORTION v1. Mono, converter FS.
// Calibrated against the output of Peavey 5150 Blockletter Red by DoubleyouD
// https://www.tone3000.com/tones/peavey-5150-blockletter-87953 (742871).
#pragma once
#include "volume.h"
#include "eq_svf.h"
#define INL static inline __attribute__((always_inline))
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz required");

#ifdef PV52_DISTORTION
enum { GAIN, VOLUME, BASS, MIDDLE, TREBLE, BOOST, KNOBS };
#else
enum { GAIN, VOLUME, BASS, MIDDLE, TREBLE, PRESENCE, RESONANCE, KNOBS };
#endif
typedef struct { float power, low; } Shelf;
typedef struct {
    float charge[2];
    Shelf dynamic[2];
#ifdef PV52_DISTORTION
    float z[11], fir[3];
#else
    float z[14], fir[3];
#endif
    float dc, bright, rate, slow_rate, ref, slow, fast, onset;
    float prev[3];
#ifdef PV52_DISTORTION
    EqHistory fixed[1];
    uint8_t knob[KNOBS], ready;
#else
    EqHistory fixed[6], middle, depth;
    float bass, treble, presence, mix[5];
    LlfxVolume volume;
    uint8_t knob[KNOBS], eq;
#endif
} Amp;


INL float pole(float x, float *s, float b0, float b1, float a1)
{
    float y = b0*x + *s;
    *s = b1*x - a1*y;
    return y;
}

INL float cubic(float x)
{
    x = x>1.5f ? 1.5f : (x< -1.5f ? -1.5f : x);
    return x*(1.f-(4.f/27.f)*x*x);
}

// Exact integral of the C1 cubic. Linear extension past both knees.
INL float area(float x)
{
    float a = __builtin_fabsf(x);
    float q = x*x;
    return a>=1.5f ? a-.5625f : q*(.5f-q/27.f);
}

// The slope outside the cubic knee preserves a small response while
// recovering from overload. Average the linear part on the same interval.
INL float average(float *s, float x, float bias, float slope)
{
    float u = x+bias, v = *s+bias, d = x-*s;
    float sum = x+*s;
    *s = x;
    // Reject cancellation on nearly horizontal intervals.
    float y = __builtin_fabsf(d)<.01f ? cubic(.5f*(u+v)) : (area(u)-area(v))/d;
    return y-cubic(bias)+slope*sum;
}

// The third stage retains sensitivity through overload. Its outside
// transfer is sign(x)*(1-.2/x^2). Value and slope agree at +/-1.
INL float round_knee(float x)
{
    float q = x*x;
    if (q<=1.f) return x*(1.f-.2f*q);
    float v = 1.f-.2f/q;
    return __builtin_copysignf(v,x);
}

INL float round_area(float x)
{
    float q = x*x;
    if (q<=1.f) return q*(.5f-.05f*q);
    float a = __builtin_fabsf(x);
    return a+.2f/a-.75f;
}

INL float round_average(float *s, float x, float bias, float slope)
{
    float d = x-*s, sum = x+*s;
    float prev = *s;
    *s = x;
    float y = __builtin_fabsf(d)<.01f ? round_knee(.5f*sum+bias) :
              (round_area(x+bias)-round_area(prev+bias))/d;
    return y-round_knee(bias)+slope*sum;
}

// Single-polarity conduction shifts the following stage's bias.
// The coupling sign follows the polarity, so conduction increases damping.
INL float shift(float x, float *z, float leak, float coupling, float onset, float sign)
{
    float v = x-*z;
    float excess = sign*v-onset;
    *z += coupling*(excess>0 ? excess : 0)-leak*(*z);
    return v;
}

// Both states follow the input. The shelf mix stays between base and
// base+delta as power rises. knee is strictly positive.
INL float shelf(float x, Shelf *s, float base, float delta, float knee,
                float rate, float pole_rate)
{
    float g = base+delta*s->power/(s->power+knee);
    float hi = x-s->low;
    s->power += rate*(x*x-s->power);
    s->low += pole_rate*hi;
    return x+g*hi;
}

// Peavey 81501510 sheet 1, VR2 "Ultra Pre" (Lead), C19 in parallel
// with R40 and the top of the pot. Use MOhm, nF, ms. Drive at C6.
// Divide by the response at 80, already present in the calibration.
INL void gain(Amp *s, unsigned g)
{
    // Estimated 5% audio law. Keep a small live setting at the bottom.
    float p = g==100 ? 1.f : (eq_exp2((g ? g : .25f)*.08495855f)-1.f)/360.f;
    float q = 1.f-p, pq = p*q;
    // D(s)=(1+pq+pq*s)*(1.47+1.034*s)+.47*(1+q+q*s).
    float a = 1.47f*(1.f+pq)+.47f*(1.f+q);
    float b = 1.034f*(1.f+pq)+1.47f*pq+.47f*q;
    float c = 1.034f*pq;
    // sqrt(discriminant), positive on the whole taper.
    float d = b*b-4.f*a*c;
    float v = .5f*(b+d/b);
    v = .5f*(v+d/v);
    v = .5f*(v+d/v);
    v = .5f*(v+d/v);
    // Time constants in samples. Keep the pole at Nyquist damped at
    // both stops, including the cancelled pole/zero at full travel.
    float slow = 24.f*(b+v)/a;
    float fast = 96.f*c/(b+v);
    s->rate = 1.f/(.5f+(fast<.02f ? .02f : fast));
    s->slow_rate = 1.f/(.5f+slow);
    s->dc = g==80 ? 1.f : p*(1.f+q)*4.9734902367f/a;
    s->bright = s->dc*s->rate*(48.f*q/(1.f+q)-fast);
    // Refer the first bias detector to the LF drive reaching V1B.
    s->onset = 1.3497919034e-01f/s->dc;
}

INL float lead(Amp *s, float x)
{
    // Three first-order ratios. Track the states even at unity so
    // turning the pot through 80 never starts with empty capacitors.
    float h = x-s->ref;
    s->ref += (1.f/20.164018342f)*h;
    float a = x+((6.93806291f-19.664018342f)/20.164018342f)*h;
    h = a-s->slow;
    float delta = s->slow_rate*h;
    s->slow += delta;
    a += 28.78359069f*delta-h;
    h = a-s->fast;
    s->fast += s->rate*h;
    return s->knob[GAIN]==80 ? x : s->dc*a+s->bright*h;
}

// Empirical bias recovery for heavy overload above the reference.
// Saturate the rate change, never the audio or the charge itself.
INL float discharge(Amp *s)
{
    float q2 = s->charge[0]*s->charge[0];
    float amount = s->dc>1.f ? 40.f*(s->dc-1.f) : 0.f;
    return 9.8174770425e-04f*(1.f+amount*(q2>1.f ? 1.f : q2));
}

// BEGIN CALIBRATION
// Drive tap. Three half-frame integral averages and a symmetric
// four-tap interpolation filter give three frames of latency.
INL float core(Amp *s, float x)
{
    x = pole(x,&s->z[0],9.9903441990e-01f,-9.9903441990e-01f,-9.9806883979e-01f);
    x = pole(x,&s->z[1],3.7919360064e-01f,3.7919360064e-01f,-2.4161279872e-01f);
    x = shift(x,&s->charge[0],discharge(s),5.9921869680e-03f,s->onset,1.0000000000e+00f);
    x = cubic(x*9.9387677005e+00f+(-2.1325789092e-02f))-cubic(-2.1325789092e-02f)+(-3.8218480568e-01f)*x;
    x = pole(x,&s->z[2],9.9895934941e-01f,-9.9789058837e-01f,-9.9684993778e-01f);
    x = pole(x,&s->z[3],9.3804113947e-01f,-9.3040232713e-01f,-8.6844346660e-01f);
    x = pole(x,&s->z[4],2.1233861431e-01f,2.1233861431e-01f,-5.7532277138e-01f);
    x = lead(s,x);
    x = shelf(x,&s->dynamic[0],-8.2948296306e-01f,1.3840083536e+00f,1.1542236215e-02f,4.7651374005e-01f,7.7388179073e-01f);
    x = average(&s->prev[0],x*2.2718480473e+01f,-1.0293873916e+00f,-7.8885049049e-04f);
    x = pole(x,&s->z[5],9.9915840697e-01f,-9.9913651589e-01f,-9.9829492287e-01f);
    x = pole(x,&s->z[6],1.0465290039e-01f,1.0465290039e-01f,-7.9069419921e-01f);
    x = shift(x,&s->charge[1],1.5140351241e-03f,-2.1846688270e-03f,2.5457218487e-02f,-1.0000000000e+00f);
    x = shelf(x,&s->dynamic[1],-5.8497711711e-01f,7.0834563324e-01f,6.4014213364e-04f,2.4373657281e-01f,2.5996276408e-01f);
    x = round_average(&s->prev[1],x*5.7100504962e+01f,-6.8798806031e-02f,-1.3883650494e-03f);
    x = pole(x,&s->z[7],9.9833784283e-01f,-9.9822359249e-01f,-9.9656143532e-01f);
    x = pole(x,&s->z[8],3.7434453656e-01f,3.7434453656e-01f,-2.5131092688e-01f);
    x = pole(x,&s->z[9],9.8754604549e-01f,-9.6629229804e-01f,-9.5383834353e-01f);
    x = pole(x,&s->z[10],3.7434453656e-01f,3.7434453656e-01f,-2.5131092688e-01f);
    x = eq_section_tick(&(EqSection){1.2528369223e-01f,5.9816952118e-01f,7.4940886194e-02f,1.0000000000e+00f,-2.2389666903e+00f,0.0000000000e+00f},
                        &s->fixed[0],x);
    x = average(&s->prev[2],x*7.6362727745e+00f,1.7052285745e-01f,4.9533763325e-03f);
    float *h = s->fir;
    float y = .5625f*(h[0]+h[1])-.0625f*(x+h[2]);
    h[2]=h[1]; h[1]=h[0]; h[0]=x;
    return y;
}
