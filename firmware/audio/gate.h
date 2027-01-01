// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

// Each control uses index zero for AUTO. Manual thresholds are stereo peak dBFS.
enum { GATE_CHOICES = 8, GATE_MIN_DB = -84, GATE_MAX_DB = -12, GATE_STEP_DB = 1,
       GATE_THRESHOLDS = 2 + (GATE_MAX_DB - GATE_MIN_DB) / GATE_STEP_DB };
typedef struct {
    unsigned enabled, threshold, attack, release;
    float gain, envelope, floor;
    unsigned hold, open, prime;
} SmartGate;

// UI positions are ordered by physical value. Preset codes are append-only.
extern const uint8_t gate_threshold_order[GATE_THRESHOLDS];
extern const uint8_t gate_attack_order[GATE_CHOICES], gate_release_order[GATE_CHOICES];
unsigned gate_position(const uint8_t *order, unsigned code);

typedef struct {
    volatile unsigned frames;
    unsigned window, valid, phase;
    float peak, first, second, third;
} GateLearn;
enum { GATE_LEARN_WINDOW = 9600, GATE_LEARN_FRAMES = 12 * GATE_LEARN_WINDOW };
void gate_listen(GateLearn *learn, const int32_t *raw, float envelope, unsigned frames);
unsigned gate_learn_result(const GateLearn *learn);

extern const char *const gate_attack_label[GATE_CHOICES];
extern const char *const gate_release_label[GATE_CHOICES];
void gate_process(SmartGate *g, const int32_t *detector, const int32_t *input,
                  int32_t *output, unsigned frames);
