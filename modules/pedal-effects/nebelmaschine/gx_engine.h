// SPDX-License-Identifier: GPL-3.0-only
// Adapted from isod89/pocket-nebula, firmware/apps/nebula/gx_engine.h.
// COMPUTE port, November 2026. History and DSP state belong to the slot.
#pragma once
#include "../dsp.h"

enum { GX_HISTORY = 32768, GX_MASK = GX_HISTORY - 1, GX_VOICES = 48, GX_RATE = 24000 };

typedef struct {
    uint32_t pos;                 // unsigned Q16, wrapping in the history
    float rate, multiplier;       // signed Q16 step, exponential glide/sample
    uint32_t phase, increment, last_phase; // envelope phase and final sample
    float left, right;
} Grain;

typedef struct {
    // Grains are stored in the order in which they are mixed.
    Grain grains[GX_VOICES];
    unsigned write, voices, random, resume_left, norm_clock;
    float resume_from;
    uint8_t saved[17], assignment, last_press, latch, frozen, cancel;
    float window[65];
    unsigned window_cursor, window_pending, gain_ramp;
    float size, variation, overlap, mean_length, launch_step, sync_hz, shape, pitch, spread, reverse, position, spray;
    float glide_ratio, rate_limit;
    unsigned scale;
    float scan, motion_rate, depth, glide, width, jitter, norm;
    float lowpass, highpass, feedback_target, dry_target, wet_target;
    float countdown, motion, scan_offset, fb_last, fb_dc, feedback, dry, wet;
    float lp[2], hp[2];
    Filter dec[2], up[2][2];
    int16_t history[GX_HISTORY];
} Nebel;
