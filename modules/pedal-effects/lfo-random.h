// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef COMPUTE_LFO_RANDOM_H
#define COMPUTE_LFO_RANDOM_H

// Deterministic random targets indexed by LFO cycle. Offset taps can look
// ahead without changing the others' sequence or keeping separate RNG state.
INLINE float lfo_random_target(uint32_t cycle)
{
    cycle ^= cycle >> 16;
    cycle *= 0x7feb352du;
    cycle ^= cycle >> 15;
    cycle *= 0x846ca68bu;
    cycle ^= cycle >> 16;
    return (float)(cycle & 65535u)*(1.f/65535.f);
}

INLINE float lfo_smooth_random(uint32_t cycle,float phase)
{
    // Phase offsets may place a tap one or two cycles ahead.
    unsigned ahead=(unsigned)phase;
    cycle+=ahead;
    phase-=ahead;
    float start=lfo_random_target(cycle), end=lfo_random_target(cycle+1u);
    // Match the zero-slope interpolation used in NIETZSCHE DLY.
    return start+(end-start)*phase*phase*(3.f-2.f*phase);
}
#endif
