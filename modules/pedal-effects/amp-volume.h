// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "volume.h"

// Match the LLFX linear volume ramp with the model's output trim folded
// into the per-position target. The audio loop uses the regular volume tick.
static inline __attribute__((always_inline)) void amp_volume_set(LlfxVolume *s, unsigned value, float trim)
{
    float target=value*(.02f*trim);
    if (!s->phase) {
        s->gain=s->target=target;
        s->phase=1;
    } else if (target!=s->target) {
        s->target=target;
        s->step=(target-s->gain)*(1.f/64.f);
        s->phase=65;
    }
}
