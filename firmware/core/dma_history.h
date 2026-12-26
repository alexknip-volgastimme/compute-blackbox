// SPDX-License-Identifier: GPL-3.0-only
// CPU0 foreground owns the log and services op 58 between transactions.
// Rows are immutable once the transaction that appended them returns.
#pragma once
#include <stdint.h>
typedef struct {
    uint32_t estimate;
    uint16_t peak, window;
    uint8_t reason, flags, limit, faults;
} DmaCandidate;
typedef struct {
    uint32_t serial, key;
    uint16_t slots, services, mhz;
    uint8_t trigger, previous, requested, chosen, actual, declared, floor, effective;
    uint8_t override, radio, eq, compatible, trial, promoted;
    DmaCandidate row[5];
} DmaEvent;
enum { DMA_LOG_SIZE=8, DMA_LOG_PAGE=36 };
typedef struct {
    DmaEvent event;
    uint32_t ms, prior_key, misses, underruns;
    uint16_t peak, gap, usb_underruns, faults;
    uint8_t qualified, failed, budget, fault_mask, worker, recovery;
    uint8_t from, to, status, stage, rollback, retry;
} DmaEntry;
_Static_assert(sizeof(DmaEntry)==124,"DMA history layout");
static DmaEntry dma_log[DMA_LOG_SIZE];
static uint32_t dma_serial;
_Static_assert((DMA_LOG_SIZE & (DMA_LOG_SIZE-1))==0,"ring mask");

// USB reads oldest first. Pin just the oldest entry so one simultaneous
// graph change cannot invalidate a report, even when the ring was full.
typedef struct {
    uint32_t serial;
    DmaEntry oldest;
} DmaHistoryView;

static void dma_history_begin(DmaHistoryView *view)
{
    view->serial=dma_serial;
    view->oldest=dma_log[dma_serial & (DMA_LOG_SIZE-1)];
}

static const DmaEntry *dma_history_page(const DmaHistoryView *view,unsigned row)
{
    if (!row) return &view->oldest;
    // Unsigned elapsed events, also across UINT32_MAX. Never splice in
    // a newer decision. The host can restart the entire transaction.
    if (dma_serial-view->serial>row) return 0;
    return &dma_log[(view->serial+row) & (DMA_LOG_SIZE-1)];
}
