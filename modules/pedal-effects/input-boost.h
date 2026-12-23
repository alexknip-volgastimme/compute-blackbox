// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "eq_svf.h"

// Each step adds 0.2 dB before the first nonlinear stage.
EQ_INLINE float input_boost(unsigned position)
{
    return eq_exp2(position * (.2f / 6.020599913f));
}
