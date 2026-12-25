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
static unsigned dma_current_key(void);
static void dma_attempt(unsigned result)
{
    if (dma_check.count<65535) ++dma_check.count;
    dma_check.key=dma_current_key();
    dma_check.frames=dma_frames(active_mode);
    dma_check.peak=0;
    dma_check.outcome=result;
}

// Single writer in the foreground. Each page contains the complete decision,
// including unsuccessful candidates. Page 1 freezes a second copy for USB.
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
static uint32_t dma_serial, dma_load_failures;
static volatile uint32_t usb_ms;
static unsigned dma_fingerprint(const GraphKey *k)
{
    // parameters already incorporates the ordered image CRCs and snapshots.
    return ((k->parameters^k->enabled^((unsigned)k->services<<16))*16777619u)
        ^k->mhz^(k->radio<<12)^(k->eq_reserved<<20)^(k->split<<21);
}
static unsigned dma_current_key(void) {return observing ? dma_fingerprint(&observing->key) : 0;}
typedef struct {
    unsigned key;
    uint16_t peak,gap,service,window;
} DmaSource;
static uint16_t dma_sat(unsigned x) { return x>65535 ? 65535 : x; }
static DmaSource dma_source(void)
{
    DmaSource s={.key=dma_current_key(),.peak=dma_sat(dma_meter.peak),.gap=dma_meter.gap};
    if (observing && active_mode>=0) {
        s.service=dma_sat(observing->demand[active_mode]);
        s.window=observing->window[active_mode];
    }
    return s;
}
static DmaEntry *dma_last(void) {return &dma_log[(dma_serial-1)&(DMA_LOG_SIZE-1)];}
static __attribute__((noinline,minsize,section(".xip_cold"))) void dma_log_event(
    const DmaEvent *event,DmaSource source,const GraphTiming *history)
{
    ++dma_serial;
    DmaEntry *r=dma_last();
    r->event=*event;
    r->event.serial=dma_serial;
    // A pressure floor excludes the old size. Use this otherwise empty
    // row for its worst *paired* observation, not two independent extrema.
    if (event->trigger==DMA_PRESSURE && source.window)
        for (unsigned j=1;j<=5;++j)
            if (modes[latency_modes[j]].frames==event->previous) {
                DmaCandidate *c=r->event.row+j-1;
                c->peak=source.service;
                c->window=source.window;
                c->flags|=EV_MEASURED;
            }
    r->ms=usb_ms;
    r->prior_key=source.key;
    r->peak=source.peak;
    r->gap=source.gap;
    r->misses=runtime_deadline_misses;
    unsigned underruns=0,faults=0;
    for (unsigned i=0;i<MODE_COUNT;++i) {
        underruns+=stats[i].underruns;
        faults+=stats[i].faults;
    }
    r->underruns=underruns;
    r->faults=dma_sat(faults);
    r->usb_underruns=dma_sat(usb_audio.capture.underruns+usb_audio.playback.underruns);
    r->qualified=history ? history->qualified : 0;
    r->failed=history ? history->probe_failed : 0;
    r->budget=history ? history->budget : 0;
    r->fault_mask=history ? history->faults : 0;
    r->worker=worker_online() | (worker_busy()<<1) | (!!wet.inflight<<2) |
        (!!spl.pending<<3) | (!!nam_lane.owner<<4) | (!!sync_tails.ringing<<5);
    r->recovery=dma_recovery.pending | (topology_check_pending<<1) | (dma_recovery.backoff<<2);
    r->from=r->to=r->status=r->stage=r->rollback=r->retry=0;
}
static unsigned dma_frames(int mode) { return mode<0 ? 0 : modes[mode].frames; }

// A downshift, recheck, bypass or ordinary edit must not erase a promotion.
// Before the first rise, keep the last explicit trial (including a refusal).
static __attribute__((noinline,minsize)) void dma_record(DmaEvent *e,const GraphKey *key,
    unsigned transition,int previous,unsigned request,int chosen,unsigned floor,unsigned mask,
    unsigned trial,int startup,DmaSource source)
{
    unsigned prior=dma_frames(previous), selected=dma_frames(chosen);
    int raised=selected && (startup || transition==DMA_PRESSURE || (prior && selected>prior));

    e->serial=dma_event.serial+1;
    e->key=dma_fingerprint(key);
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
    dma_log_event(e,source,find_timing(key));
    if (!raised && (!trial || dma_event.promoted)) return;
    dma_event=*e;
    if (raised) dma_check=(__typeof__(dma_check)){0};
}
