// SPDX-License-Identifier: GPL-3.0-only
#define DISTORTION
#include "crunch88-core.h"

INL void pedal_gain(Amp *s,unsigned pos) { crunch_gain(s,pos,!s->ready); }

// After the slow detector and the last asymmetric polynomial.
INL float pedal_drive(Amp *s,int32_t pcm,float boost)
{
    return 6.93f*crunch(s,pcm*(1.f/LLFX_FS)*boost);
}

#define pedal_boost input_boost
#define KNOB_STEP 1
#define PEDAL_BYTES 240
#include "distortion.h"
