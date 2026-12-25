// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "calibration.h"
#include "volume.h"
#include "input-boost.h"
#define INL static inline __attribute__((always_inline))
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz required");

#ifdef DISTORTION
// Physical snapshot order is frozen. The UI sidecars put VOLUME first.
enum { GAIN, VOLUME, BASS, MIDDLE, TREBLE, BOOST, KNOBS };
#endif

INL float low(float x, float *s, float k)
{
    float d=k*(x-*s), y=*s+d;
    *s=y+d;
    return y;
}

INL float round_knee(float x)
{
    float q=x*x;
    if (q<=1.f) return x*(1.f-.2f*q);
    return __builtin_copysignf(1.f-.2f/q,x);
}

// The snapshots need only byte alignment on PI32.
INL int unchanged(const uint8_t *k, const uint8_t *p, unsigned count)
{
#ifdef __clang__
#pragma unroll
#endif
    for (unsigned i=0;i<count;++i)
        if (k[i]!=p[i]) return 0;
    return 1;
}

// Fitted bells with unit dry gain and no low output.
INL float drive_bell(EqHistory *z,float x,float g,float a1,float a2,float mix)
{
    float unused;
    return x+mix*eq_integrate(z,x,g,a1,a2,&unused);
}
