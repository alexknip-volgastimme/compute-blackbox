// SPDX-License-Identifier: GPL-3.0-or-later
// DSP adapted from OpenPocket and EttoreBox, engine/px_dsp.c. See README.md.
#include "dsp.h"

typedef struct {
    px_bq oct_lp;
    px_bq oct_lp2;
    px_bq oct_sublp;
    px_bq oct_sublp2;
    px_bq oct_bp;
    px_bq oct_uphp;
    float oct_env;
    float oct_ff;
    float oct_ff2;
    float oct_prev;
    float oct_dry;
    float oct_s1;
    float oct_s2;
    float oct_up;
    uint8_t initialized, last[5];
} px_engine;

INLINE void configure(px_engine *e, const uint8_t *q)
{
    const float sr = 48000.f;
    bq_lowpass(&e->oct_lp, sr, 500.0f, 0.7f);
    bq_lowpass(&e->oct_lp2, sr, 500.0f, 0.7f);
    bq_lowpass(&e->oct_sublp, sr, 150.0f + f01(q[4]) * 650.0f, 0.7f);
    bq_lowpass(&e->oct_sublp2, sr, 100.0f + f01(q[4]) * 400.0f, 0.7f);
    bq_bandpass(&e->oct_bp, sr, 900.0f, 0.7f);
    bq_highpass(&e->oct_uphp, sr, 60.0f, 0.7f);
    e->oct_dry = f01(q[0]);
    e->oct_s1 = f01(q[1]) * 2.5f;
    e->oct_s2 = f01(q[2]) * 2.5f;
    e->oct_up = f01(q[3]) * 2.0f;
}

INLINE float process_sample(px_engine *e, float x, float *side)
{
    float b = bq_run(&e->oct_lp2, bq_run(&e->oct_lp, x));
    float a = px_abs(b);
    e->oct_env = a + (e->oct_env - a) * 0.995f;
    if (e->oct_prev <= 0.0f && b > 0.0f && e->oct_env > 0.002f) {
        e->oct_ff = -e->oct_ff;
        if (e->oct_ff > 0.0f) e->oct_ff2 = -e->oct_ff2;
    }
    e->oct_prev = b;
    float s1 = bq_run(&e->oct_sublp, e->oct_ff * e->oct_env);
    float s2 = bq_run(&e->oct_sublp2, e->oct_ff2 * e->oct_env);
    float u = px_abs(bq_run(&e->oct_bp, x));
    u = bq_run(&e->oct_uphp, u);
    x = x * e->oct_dry + s1 * e->oct_s1 + s2 * e->oct_s2 + u * e->oct_up;

    return x;
}

#define CONTROL_COUNT 5
#define OUTPUT_GAIN 1.0641430182f
INLINE void initialize(px_engine *e, const uint8_t *q) { e->oct_ff = e->oct_ff2 = 1.f; }
#define INITIALIZE initialize
#define DRY_SIDE_GAIN e->oct_dry
#include "process.h"
