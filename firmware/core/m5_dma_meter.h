// SPDX-License-Identifier: GPL-3.0-only
// TIMER4 at the first observed ALNK handler entry and after the vendor handler
// finishes the pair. The peripheral does not timestamp the hardware boundary.
typedef struct {
    uint32_t peak, gap, last_end, last_service, split_start, fault_base;
#if COMPUTE_ADAPTIVE
    uint32_t block_window, previous_service;
#endif
#if COMPUTE_M7 && COMPUTE_ADAPTIVE
    // Saturation is 32 pairs. Keep the epoch-local late-burst witness in
    // the space previously occupied by four full-width boolean/counter words.
    uint8_t have_peak, have_gap, consecutive, split_valid, late_count;
    uint32_t first_late,last_late;
#else
    unsigned have_peak, have_gap, consecutive, split_valid;
#endif
} DmaMeter;
static DmaMeter dma_meter;

// Called once per successfully paired block, including across a split IRQ.
// Cap the observed free interval at the nominal time left for its own block:
// a delayed next interrupt must not create extra apparent headroom.
static void dma_meter_block(uint32_t start, uint32_t end, uint32_t period)
{
    DmaMeter *m = &dma_meter;
    uint32_t service = end - start;
#if COMPUTE_ADAPTIVE
    m->block_window = period;
    m->previous_service = m->consecutive ? m->last_service : 0;
#endif
    if (m->consecutive) {
        uint32_t gap = start - m->last_end;
        uint32_t limit = m->last_service < period ? period - m->last_service : 0;
        if (gap > limit) gap = limit;
#if COMPUTE_ADAPTIVE
        uint32_t interval = start - (m->last_end - m->last_service);
        if (interval < period && interval) m->block_window = interval;
#endif
        if (!m->have_gap || gap < m->gap) m->gap = gap;
        m->have_gap = 1;
    }
    if (service > m->peak) m->peak = service;
    m->last_service = service;
    m->last_end = end;
    m->have_peak=1;
    if (m->consecutive<32) ++m->consecutive;
}
