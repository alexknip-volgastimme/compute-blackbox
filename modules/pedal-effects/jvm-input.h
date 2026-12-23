// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "eq_svf.h"

// JVM AMP and MASS DISTORTION share the OD1 input stage. Keep the
// original pot taper and add 0.9 dB per step before the first triode.
static inline float jvm_input_gain(unsigned gain)
{
    if (gain <= 80) return 1.f;
    return eq_exp2((gain - 80) * (.9f / 6.020599913f));
}
