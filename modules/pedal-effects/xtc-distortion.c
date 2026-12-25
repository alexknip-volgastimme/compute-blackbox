// SPDX-License-Identifier: GPL-3.0-only
#define DISTORTION
#include "xtc-core.h"

#define pedal_gain xtc_gain

// Interpolate the actual Blue switch transfer (including its LF lift).
INL float blue_boost(unsigned pos) { return pos*.01f; }

INL float pedal_drive(Amp *s,int32_t pcm,float boost)
{
    return 2.f*blue(s,pcm*(1.f/LLFX_FS),boost);
}

#define pedal_boost blue_boost
#define KNOB_STEP 1
#define PEDAL_BYTES 232
#include "distortion.h"
