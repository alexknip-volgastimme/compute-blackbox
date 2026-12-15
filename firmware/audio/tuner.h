// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

enum { TUNE_A4_DEFAULT=440, TUNE_A4_MIN=415, TUNE_A4_MAX=466 };
enum { TUNE_COMPARE = 384, TUNE_LAGS = 320, TUNE_WINDOW = TUNE_COMPARE + TUNE_LAGS,
       TUNE_BASS_LAGS = 640, TUNE_BASS_WINDOW = TUNE_COMPARE + TUNE_BASS_LAGS };
typedef struct {
    int16_t window[TUNE_BASS_WINDOW];
    volatile unsigned count; // audio publishes an immutable prefix until foreground resets it
    unsigned lag, multiple, center;
    float period, candidate_score;
    float sum, before, previous;
    int note, cents, reference_offset; // Hz relative to concert A
} Tuner;
void tuner_tap(Tuner *t, const int32_t *rx, unsigned frames);
int tuner_service(Tuner *t);

int tuner_ready(const Tuner *t);
