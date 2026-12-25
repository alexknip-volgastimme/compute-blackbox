// SPDX-License-Identifier: GPL-3.0-only
#define DISTORTION
#include "blackmesa-core.h"

INL void pedal_gain(Amp *s,unsigned pos)
{
    recto_gain(s,pos);
    s->glide=s->ready ? 160 : 1;
    if (!s->ready) initial(&s->history);
}

// Retain post coupling, FIR and power-dependent phase, omit head EQ.
INL float pedal_drive(Amp *s,int32_t pcm,float boost)
{
    if (s->glide) pot_step(s,--s->glide ? .08f : 1.f);
    return 2.46f*thick(s,llfx_pcm_to_volts(pcm)*boost);
}

#define pedal_boost input_boost
#define KNOB_STEP 1
#define PEDAL_BYTES 264
#include "distortion.h"
