// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "dsp.h"

typedef struct {
    float value, target, step;
    unsigned left;
} Ramp;

INLINE void ramp_to(Ramp *r,float target,unsigned samples)
{
    if (r->target==target && (samples || !r->left)) return;
    r->target=target;
    r->left=samples;
    if (samples) r->step=(target-r->value)/samples;
    else r->value=target;
}

INLINE float tick(Ramp *r)
{
    if (r->left) {
        if (--r->left) r->value+=r->step;
        else r->value=r->target;
    }
    return r->value;
}
