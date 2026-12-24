// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. Little-endian op 58, page 35. Keep temporary plans local:
// TIMER5 can query admission in the middle of a foreground transaction.
enum {
    EV_NO_WINDOW=8, EV_NAM_MISS, EV_NO_JOB, EV_HISTORY, EV_FLOOR,
    EV_MINIMUM, EV_PINNED, EV_WORKER_MAX, EV_USB, EV_ESTIMATE,
    EV_DIRECT, EV_COLD_FAULT, EV_WORKER_MISS
};
enum { EV_MEASURED=1, EV_VETO=2, EV_TESTED=4, EV_VALID=8, EV_BANK=16 };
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
static DmaEvent dma_event;
static struct {
    uint32_t key, peak;
    uint16_t count;
    uint8_t outcome, frames;
} dma_check;
_Static_assert(sizeof(DmaEvent)==88 && sizeof dma_check==12,"DMA evidence layout");
static unsigned dma_frames(int mode);
static void dma_attempt(unsigned result)
{
    if (dma_check.count<65535) ++dma_check.count;
    dma_check.key=observing ? observing->key.parameters : 0;
    dma_check.frames=dma_frames(active_mode);
    dma_check.peak=0;
    dma_check.outcome=result;
}

static unsigned dma_radio_mode(void);
static unsigned dma_frames(int mode) { return mode<0 ? 0 : modes[mode].frames; }

// A downshift, recheck, bypass or ordinary edit must not erase a promotion.
// Before the first rise, keep the last explicit trial (including a refusal).
static __attribute__((noinline,minsize)) void dma_record(DmaEvent *e,const GraphKey *key,
    unsigned transition,int previous,unsigned request,int chosen,unsigned floor,unsigned mask,
    unsigned trial,int startup)
{
    unsigned prior=dma_frames(previous), selected=dma_frames(chosen);
    int raised=selected && (startup || transition==DMA_PRESSURE || (prior && selected>prior));
    if (!raised && (!trial || dma_event.promoted)) return;
    e->serial=dma_event.serial+1;
    e->key=key->parameters;
    e->slots=key->enabled;
    e->services=key->services;
    e->mhz=key->mhz;
    e->trigger=transition;
    e->previous=prior;
    e->requested=request;
    e->chosen=selected;
    e->actual=dma_frames(active_mode);
    e->floor=floor;
    e->override=latency_override;
    e->radio=dma_radio_mode();
    e->eq=key->eq_reserved;
    e->compatible=mask;
    e->trial=trial;
    e->promoted=raised | (startup<<3);
    dma_event=*e;
    if (raised) dma_check=(__typeof__(dma_check)){0};
}
