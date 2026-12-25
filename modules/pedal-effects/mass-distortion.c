// SPDX-License-Identifier: GPL-3.0-only
#define DISTORTION
#include "jvm-core.h"

typedef struct {
    Pre pre;
    Gain gain;
    uint8_t knob[KNOBS], ready;
} Amp;

INL void pedal_gain(Amp *s,unsigned pos)
{
    gain_setup(&s->gain,gain_taper(pos));
}

// V7a/V8b follower before the stack and PA. Same volts per tap as v3.
INL float pedal_drive(Amp *s,int32_t pcm,float boost)
{
    return 1.827f*pre_run(&s->pre,&s->gain,llfx_pcm_to_volts(pcm)*boost);
}

#define pedal_boost input_boost
#define KNOB_STEP 2
#define PEDAL_BYTES 216
#include "distortion.h"
