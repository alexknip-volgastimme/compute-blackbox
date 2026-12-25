// SPDX-License-Identifier: GPL-3.0-only
#define DISTORTION
#include "pv52-core.h"

#define pedal_gain gain

INL float pedal_drive(Amp *s,int32_t pcm,float boost)
{
    // Preserve the v1 smooth input limit before the foldback knee.
    float x=pcm*(1.f/LLFX_FS)*boost;
    float level=__builtin_fabsf(x);
    if (level>1.f) x=__builtin_copysignf(1.2f-.04f/(level-.8f),x);
    // Keep the v1 65 Hz tap coupling ahead of the common pedal circuit.
    float ac=1.612f*core(s,x)-s->coupling;
    s->coupling+=.008472f*ac;
    return ac;
}

#define pedal_boost input_boost
#define KNOB_STEP 1
#define PEDAL_BYTES 256
#include "distortion.h"
