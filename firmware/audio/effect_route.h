// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stddef.h>
#include <stdint.h>

// Internal CPU0 block interface. Each instance owns its parameters and history.
// Process interleaved signed stereo in place. Unity is 2^23 counts per full scale.
typedef struct {
    void (*process)(void *state, int32_t *stereo, unsigned frames);
    void *state;
} EffectInstance;

typedef struct {
    EffectInstance instance;
    unsigned enabled;
} EffectSlot;

enum { EFFECT_UNITY = 256, EFFECT_FRAMES = 16 };

typedef struct {
    const EffectSlot *slots;
    unsigned count;
    unsigned gain; // 0 = muted, 256 = unity. An empty audible branch passes dry.
} EffectBranch;

typedef struct {
    const EffectInstance *active;
    int32_t *scratch;
#if COMPUTE_M7
    // Up to 16 active slots. Keep the route descriptor at 40 bytes on pi32.
    uint8_t count, split, pre, post;
    uint16_t gain[2], attack_listeners;
    uint8_t raw_input:1, delay_b:1;
    uint8_t align_suspended;
    void *aux[2];
    int32_t *align8; // Previous eight stereo frames of the faster branch
    int position, target; // B gain, Q16
#else
    size_t count, split;
    unsigned gain[2];
#endif
} EffectRoute;

// Foreground only. Two branches share one post-gate input. A serial route
// mutes branch B. Fully bypassed routes need zero bytes and use RAW THRU
// when the gate and Master are at unity.
int effect_route_bytes(const EffectBranch branches[2], size_t *bytes);

// Storage must be aligned for EffectInstance and remain valid along with the
// instance states. Stop audio before reusing live storage, or prepare separate
// storage and publish with the CPU0 audio IRQ excluded. Failure preserves both
// the previous route and its storage. Slot descriptions may then be discarded.
int effect_route_prepare(EffectRoute *route, const EffectBranch branches[2],
                         void *storage, size_t bytes);

// For one in-place DSP slice of at most EFFECT_FRAMES stereo frames. Input may already occupy tx.
void effect_route_process(EffectRoute *route, const int32_t *input,
                          int32_t *tx, unsigned frames);

#if COMPUTE_M7
void effect_chain_process(EffectRoute *route, const int32_t *input,
                          int32_t *tx, unsigned frames);
#endif
