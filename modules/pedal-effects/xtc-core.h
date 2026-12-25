// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "drive-common.h"
// Ecstasy Blue, empirical converter-FS model.
#ifndef DISTORTION
enum { GAIN, VOLUME, BASS, MIDDLE, TREBLE, PRESENCE, RESONANCE, BOOST, KNOBS };
#endif
typedef struct {
#ifdef DISTORTION
    float z[12], previous, half[7], whole[4];
    EqHistory fixed[1];
    float drive, boost_low;
    uint8_t knob[KNOBS], ready;
#else
    float z[13], previous, half[7], whole[4];
    EqHistory fixed[3], middle, depth;
    float bass, treble, presence, mix[5];
    float drive, boost, boost_step, boost_low;
    LlfxVolume volume;
    uint8_t knob[KNOBS];
    unsigned ramp;
#endif
} Amp;

// The three stages use separate operating points. Rectified interstage
// voltage moves the last operating point only on positive excursions.
INL float preamp(Amp *s, float x)
{
    float *z = s->z;
    float u = round_knee(x*5.629959114e+01f + (3.230322492e-01f)) - round_knee(3.230322492e-01f);
    u -= low(u,z+4,1.698932228e-03f);
    u += (-5.064405242e-01f)*low(u,z+5,8.459961369e-03f);
    u = low(u,z+6,5.860888084e-02f);
    u = round_knee(u*6.079988911e+00f + (-8.170694294e-02f)) - round_knee(-8.170694294e-02f);
    u -= low(u,z+7,3.476921953e-03f);
    u += (7.918116368e-02f)*low(u>0 ? u : 0.f,z+8,3.640094939e-02f);
    u = low(u,z+9,8.515820066e-02f);
    u = round_knee(u*9.916588770e+00f + (1.512220273e-01f)) - round_knee(1.512220273e-01f);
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

INL void xtc_gain(Amp *s,int pos)
{
    // Log taper. Spread cleanup over the lower half, slow the change
    // through crunch, then approach +13 dB at full travel.
    float g = (pos-50)*.02f;
    s->drive = eq_exp2(g*(g<0 ? 3.6f-4.4f*g : 3.6f-1.45f*g));
}

INL float blue(Amp *s,float x,float boost)
{
    x -= low(x,s->z,2.701816743e-03f);
    x += (-9.479890283e-01f)*low(x,s->z+1,6.726743031e-02f);
    x += (-8.210338281e-01f)*low(x,s->z+2,3.118130913e-01f);
    x = low(x,s->z+3,4.281129324e-01f);
    // Blue/Boost ratio: broad extra gain with less lift above 1 kHz.
    float bottom = low(x,&s->boost_low,.061512f);
    x += boost*(1.84f*x+.69f*bottom);
    x=oversample(s,x*s->drive);
    // Keep fitted coupling, mid cut and recovery before the relative stack.
    x -= low(x,s->z+10,1.669367615e-02f);
    x = drive_bell(s->fixed,x,6.751971876e-02f,8.248952418e-01f,5.569669474e-02f,-1.394647392e+00f);
    x += 1.056254575e+00f*low(x,s->z+11,1.451928230e-01f);
    return x;
}
