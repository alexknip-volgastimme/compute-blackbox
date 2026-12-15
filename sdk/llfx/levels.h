// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "llfx.h"

enum { LLFX_UNIT_MS=1, LLFX_UNIT_DRY=2, LLFX_UNIT_WET=3, LLFX_UNIT_TAILS=4, LLFX_UNIT_PITCH_ST=5,
       LLFX_UNIT_SYNC=6, LLFX_UNIT_RETRIG=7, LLFX_UNIT_HOLD=8, LLFX_UNIT_HZ_TABLE=9, LLFX_UNIT_MS_TABLE=10,
       LLFX_UNIT_DUCK=11,
       LLFX_LEVEL_UNITY=61, LLFX_LEVEL_MAX=67, LLFX_LEVEL_RAMP=64 };

typedef struct {
    float dry, wet, target_dry, target_wet, step_dry, step_wet;
    unsigned key, remaining;
} LlfxLevels;

#define LLFX_LEVEL_INLINE static inline __attribute__((always_inline))
LLFX_LEVEL_INLINE float llfx_level_gain(unsigned v)
{
    if (!v) return 0.f;
    if (v > LLFX_LEVEL_MAX) v=LLFX_LEVEL_MAX;
    unsigned boost=v>=LLFX_LEVEL_UNITY;
    unsigned steps=boost ? v-LLFX_LEVEL_UNITY : LLFX_LEVEL_UNITY-v;
    float base=boost ? 1.1220184543f : .8912509381f, gain=1.f;
    while (steps) {
        if (steps & 1u) gain*=base;
        base*=base;
        steps>>=1;
    }
    return gain;
}

LLFX_LEVEL_INLINE void llfx_levels_set(LlfxLevels *s,unsigned dry,unsigned wet)
{
    unsigned key=1+dry+(wet<<8);
    if (key==s->key) return;
    s->target_dry=llfx_level_gain(dry);
    s->target_wet=llfx_level_gain(wet);
    if (!s->key) {
        s->dry=s->target_dry;
        s->wet=s->target_wet;
    } else {
        s->remaining=LLFX_LEVEL_RAMP;
        s->step_dry=(s->target_dry-s->dry)/LLFX_LEVEL_RAMP;
        s->step_wet=(s->target_wet-s->wet)/LLFX_LEVEL_RAMP;
    }
    s->key=key;
}

LLFX_LEVEL_INLINE void llfx_levels_tick(LlfxLevels *s)
{
    if (!s->remaining) return;
    if (--s->remaining) {
        s->dry+=s->step_dry;
        s->wet+=s->step_wet;
    } else {
        s->dry=s->target_dry;
        s->wet=s->target_wet;
    }
}

LLFX_LEVEL_INLINE int32_t llfx_level_clip(float sample)
{
    return llfx_audio_sample(sample);
}
#undef LLFX_LEVEL_INLINE
