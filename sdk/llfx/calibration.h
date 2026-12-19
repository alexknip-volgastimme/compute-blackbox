// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "llfx.h"

#define LLFX_BLACK_BOX_FS_VOLTS_PEAK 1.62f

// The input is a signed graph sample in codec PCM counts, including guard bits.
static inline float llfx_pcm_to_volts(int32_t sample)
{
    return (float)sample * (LLFX_BLACK_BOX_FS_VOLTS_PEAK / LLFX_FS);
}

// Quantize toward zero and saturate at the module's declared output range.
static inline int32_t llfx_volts_to_pcm(float volts)
{
    // NaN has no PCM representation. Avoid an undefined float-to-int cast.
    if (volts != volts) return 0;
    return llfx_audio_sample(volts * (LLFX_FS / LLFX_BLACK_BOX_FS_VOLTS_PEAK));
}
