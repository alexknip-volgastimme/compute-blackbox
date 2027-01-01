// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mode.h"

static inline int32_t pcm24(int32_t word)
{
    uint32_t bits = (uint32_t)word & 0xffffff;
    return (int32_t)(bits ^ 0x800000) - 0x800000;
}

static inline int32_t audio_clip24(int32_t v)
{
    return v > 8388607 ? 8388607 : v < -8388608 ? -8388608 : v;
}

enum { GAIN_ONE = 1 << 24, RAMP_FRAMES = 128 };

typedef struct {
    unsigned position;
    int32_t target, gain, increment;
    unsigned remaining, clipped;
    unsigned maintenance;
} Master;

enum { MASTER_RANGE_UNITY=2, MASTER_RANGE_COUNT=5 };
extern unsigned master_range;

// Single writer domain: CPU0 audio IRQ, or foreground with IRQs excluded.
void master_set(Master *m, unsigned position);
void master_ramp(Master *m, unsigned position);
int master_db_tenths(unsigned position);
void graph_transfer(Master *m, int32_t *pcm, unsigned words);
void raw_transfer(Master *m, const int32_t *rx, int32_t *tx, unsigned words);

#if COMPUTE_M3
#if COMPUTE_BLE
void dma_input_rejected(unsigned dir, int32_t *half, int bytes);
void dma_pair_rejected(const int32_t *rx, const int32_t *tx, unsigned words);
int m3_dma_transfer(Master *m, const int32_t *rx, int32_t *tx, unsigned words);
#else
void m3_transfer(Master *m, const int32_t *rx, int32_t *tx, unsigned words);
#endif
#endif

typedef enum { RX, TX } Direction;
typedef struct {
    uint32_t transfers, faults, events[2], repeated[2], long_interval[2];
    uint32_t missing[2], first[2], expired, bad_address, active_reject, reclaimed;
    uint32_t underruns, max_pair_ticks, max_irq_ticks, overruns;
    uint32_t max_service_ticks, service_overruns;
    uint32_t starts, start_failures, drain_timeouts, stalls;
} AudioStats;

enum { AF_INTERVAL_RX, AF_INTERVAL_TX, AF_REPEAT_RX, AF_REPEAT_TX, AF_UNPAIRED, AF_EXPIRED,
       AF_ADDRESS, AF_ACTIVE, AF_SLICE, AF_RECLAIM, AF_SERVICE, AF_IRQ, AF_COUNT };
#if COMPUTE_BLE
void audio_fault(AudioStats *s,unsigned cause);
#else
static inline void audio_fault(AudioStats *s,unsigned cause) { (void)cause; ++s->faults; }
#endif

typedef struct {
    const AudioMode *mode;
    AudioStats *stats;
    int32_t *base[2], *pending[2], *previous[2];
    uint32_t at[2], since;
    unsigned silent_banks;
} DmaPair;

// banks uses bit 0 for the active RX half and bit 1 for the active TX half.
// Return the TX half written (including silence) for a completion ownership check.
int32_t *dma_callback(DmaPair *p, Master *m, Direction dir, int32_t *half,
                      int bytes, uint32_t ticks, unsigned banks);
