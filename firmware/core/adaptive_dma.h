// SPDX-License-Identifier: GPL-3.0-only
// Included by the LLFX runtime. TIMER5 may query admission, but only the
// foreground can replace a graph, drain the serializer or open a DMA epoch.
typedef struct {
    uint32_t parameters;
    uint32_t image[FX_SLOTS]; // validated file CRC of each active slot
#if COMPUTE_M7
    uint16_t enabled, mhz;
    uint8_t split:1, radio:7, eq_reserved:1, spill:1;
    uint16_t services;
#else
    unsigned enabled, split, services;
#endif
} GraphKey;

typedef struct {
    GraphKey key;
#if COMPUTE_WET
    uint8_t paired[MODE_COUNT];
#endif
    uint8_t clean[MODE_COUNT], used; // 0 hidden, 1 current, 2..4 aging
#if COMPUTE_M7
    uint8_t last_good; // mode bit, only after a clean live window on this key
    uint8_t provisional; // short trial awaiting live confirmation
    uint8_t entry_late; // missed period on return, in the padding before retry
    uint32_t retry; // throttle repeat user requests after a failed measurement
    uint8_t retry_ram; // lack of scratch depends on resident, even bypassed, instances
    uint8_t qualified; // mask of sizes qualified on this exact graph
    uint8_t rechecked; // old over-period peak followed by a full trial and real startup
    uint8_t probe_failed; // measured failure, distinct from transient live pressure
#endif
    unsigned demand[MODE_COUNT], window[MODE_COUNT], faults;
#if COMPUTE_M7
    uint8_t budget, warmed; // per-mode masks, never persisted to the LLFX hint log
    _Static_assert(MODE_COUNT<=8,"timing masks");
#else
    unsigned budget;
#endif
} GraphTiming;

static GraphTiming timings[12]
#if COMPUTE_M7
    __attribute__((section(".fx_states")))
#endif
    ;
static GraphTiming *observing;
#if COMPUTE_M7
static int recall_probing;
static unsigned recall_optional;
#endif
#if COMPUTE_WET
// Measured subset retained between opening the two duplex interfaces.
static GraphTiming *usb_baseline;
#endif
static unsigned next_timing;
static uint8_t strikes, clean_blocks;
#if COMPUTE_M7
static uint8_t hard_strike;
#endif
static uint32_t topology_edited_at;
static uint8_t topology_check_pending;
enum { TOPOLOGY_SETTLE_TICKS = 2000000u * FM1_TICKS_PER_US };
// Recovery also revisits forecast-only starts. Wall-clock backoff survives a
// failed downshift. Retry unchanged, repeatedly failing graphs only when
// the measured cost drops or the actual workload changes.
static struct {
    uint32_t since, peak, fingerprint;
    uint16_t failed_load;
    uint8_t pending, backoff, retry_from, stable, requested, llfx_minimum;
    const char *blocked, *transition;
} dma_recovery;
static unsigned runtime_deadline_misses;

static const FxSetup *staged_graph;
// Budget excursions may settle while the foreground is busy. A repeated
// hardware fault must survive that interval until this epoch is serviced.
enum { DMA_BUDGET_PENDING=1, DMA_FAULT_PENDING=2 };
static volatile unsigned adaptive_pending;
static const char peak_warning[]="Peak exceeds limit";
static uint8_t retry_shift;
static uint16_t retry_services; // mask + 1, zero when no failed attempt
static uint32_t retry_since;
static const uint32_t SERVICE_RETRY_TICKS = 250000u * FM1_TICKS_PER_US;
static const char *adaptive_reason = "Minimum";
static volatile unsigned adaptive_revision, adaptive_warning;
static unsigned adaptive_headroom;
static int fixed_mode = -1, last_stream_mode = -1;
// Without a USB stream, trial small buffers against the complete running graph.
enum { MINIMAL_DSP_LIMIT = 90, SHORT_TRIAL_PERCENT = 120, SHORT_RUNNING_PERCENT = 98,
       SHORT_PROVEN_BLOCKS = 32 };
static int trial_size(int mode)
{
    return mode == DMA48_8 || mode == DMA48_16;
}

static unsigned dsp_limit = 80;
static const int latency_modes[] = {-1, DMA48_8, DMA48_16, DMA48_32, DMA48_64, DMA48_128};

#if COMPUTE_M7
enum { LATENCY_PRESET, LATENCY_SAFE, LATENCY_FIXED32, LATENCY_FIXED64, LATENCY_FIXED128, LATENCY_OVERRIDE_COUNT };
static unsigned latency_override;
static int preset_fixed_mode=-1;

static int effective_fixed(int preset)
{
    return latency_override==LATENCY_PRESET ? preset : latency_modes[latency_override==LATENCY_SAFE ? 0 : latency_override+1];
}

// Admission can skip an untried short block solely on a cold estimate.
// Give it the same settled window as a release, including a key change
// after publication (radio, tail retirement, or parameter edits).
static int revisit_short(const GraphTiming *r,int mode,int fixed)
{
    unsigned bit=1u<<DMA48_8;
    return mode==DMA48_16 && fixed<0 && latency_override==LATENCY_PRESET &&
        !(r->key.services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) && !r->key.split &&
        !((r->budget|r->faults|r->probe_failed)&bit) &&
        (!r->window[DMA48_8] || r->clean[DMA48_8]==SHORT_PROVEN_BLOCKS);
}

static int minimal_floor_mode(void)
{
    return latency_override==LATENCY_SAFE ? DMA48_16 : DMA48_8;
}

// Foreground only. A silent interval between echoes is not the end of
// a detached return. Start counting fresh input/mix after it retires.
static int dma_wait_for_pause(void)
{
    if (sync_tails.ringing || (wet.owner && !wet.active && !wet.cut)) {
        dma_quiet_frames=-1;
        return 1;
    }
    if (amp_state==AMP_OFF) {
        dma_quiet_frames=-1;
        return 0; // already hardware muted
    }
    if (dma_quiet_frames<0) dma_quiet_frames=0;
    return dma_quiet_frames<DMA_QUIET_FRAMES;
}
#endif


static __attribute__((noinline,minsize)) void adaptive_notice(const char *reason)
{
    if (adaptive_warning && adaptive_reason == reason) return;
    adaptive_reason = reason;
    adaptive_warning = 1;
    ++adaptive_revision;
}

static __attribute__((noinline,minsize)) unsigned requested_services(void)
{
    unsigned load=m3_load();
#if COMPUTE_M7
    // The tuner is an input/output overlay at the current DMA size.
    load &= ~LOAD_TUNER;
#endif
    return usb_services((load & (LOAD_GATE | LOAD_TUNER | LOAD_REAMP)) | adaptive_usb_request);
}

#if COMPUTE_M7
static unsigned split_ir_revision(void);
#if COMPUTE_UNIFIED && COMPUTE_BLE
static unsigned dma_radio_mode(void);
#endif
#endif

static __attribute__((noinline,minsize)) GraphKey graph_key(const FxSetup *graph, unsigned services)
{
    GraphKey key = {.services = services};
#if COMPUTE_M7
    key.mhz=clock_domain;
#if COMPUTE_UNIFIED && COMPUTE_BLE
    key.radio=dma_radio_mode();
#endif
    key.parameters=auto_tap.mode & AUTO_LISTEN;
    key.eq_reserved=master_eq_reserved();
#endif
    if (services & LOAD_REAMP) return key;
    for (unsigned i = 0; i < FX_SLOTS; ++i) {
        const FxInstance *inst = graph->slot[i];
        if (inst && (graph->enabled & (1u << i))) {
            key.enabled |= 1u << i;
            key.image[i] = inst->crc;
            key.parameters=(key.parameters^inst->crc^fx_budget_key(inst))*16777619u;
#if COMPUTE_M7
            if (split_effect(inst) && !fx_exchange(inst->image))
                key.parameters=(key.parameters^split_ir_revision())*16777619u;
#endif
        }
    }
#if COMPUTE_WET
    for (uint32_t bits=sync_tail_plan(graph);bits;bits&=bits-1) {
#if COMPUTE_M7
        key.spill=1;
#endif
        const FxInstance *tail=fx_instances+__builtin_ctz(bits);
        key.parameters=(key.parameters^tail->crc^fx_budget_key(tail))*16777619u;
    }
    FxInstance *tail=wet_retained(graph);
    if (tail && !wet_requested(graph)) {
#if COMPUTE_M7
        key.spill=1;
#endif
        key.parameters=(key.parameters^tail->crc^fx_budget_key(tail))*16777619u;
    }
#endif
    if (graph->parallel) {
        unsigned end=route_end(graph);
        key.split=1;
        unsigned route=graph->pre | (route_mid(graph)<<5) | (end<<10);
        key.parameters=(key.parameters^route^0x80000000u)*16777619u;
    }
    return key;
}

static __attribute__((noinline,minsize)) GraphTiming *find_timing(const GraphKey *key)
{
    for (unsigned i = 0; i < sizeof timings / sizeof timings[0]; ++i)
        if (timings[i].used && !memcmp(&timings[i].key, key, sizeof *key)) return timings+i;
    return 0;
}

// Only foreground allocates. The ISR writes only observing (never evicted).
// TIMER5 can look up a key, so hide a victim until its new key is complete.
static __attribute__((noinline,minsize)) GraphTiming *timing_for(const GraphKey *key)
{
    GraphTiming *record = find_timing(key);
    if (!record) {
        unsigned capacity = sizeof timings / sizeof timings[0];
#if COMPUTE_M7 && COMPUTE_WET
        unsigned remaining=capacity;
#endif
        for (;;) {
            record=&timings[next_timing];
            next_timing=(next_timing+1)%capacity;
            if (record==observing) continue;
#if COMPUTE_M7 && COMPUTE_WET
            // Browsing or rapid edits create many short-lived keys. Give
            // the last clean, warmed 16+ up to three extra turns. Limit
            // a single allocation to one lap even if every key is warm.
            unsigned good=record->last_good & record->warmed &
                ~(record->budget|record->faults|record->probe_failed|record->provisional|(1u<<DMA48_8));
            if (!--remaining || !good || !record->used || record->used>=4 || record->retry ||
                (record->key.services&(LOAD_IN|LOAD_OUT|LOAD_REAMP))) break;
            unsigned i=__builtin_ctz(good);
            if (record->clean[i]!=SHORT_PROVEN_BLOCKS || record->paired[i]!=SHORT_PROVEN_BLOCKS ||
                !record->demand[i] || record->demand[i]>=record->window[i]) break;
            ++record->used;
#else
            break;
#endif
        }
#if COMPUTE_WET
        if (record == usb_baseline) usb_baseline = 0;
#endif
        record->used=0;
        __asm__ volatile("" ::: "memory");
        memset(record,0,sizeof *record);
        record->key=*key;
        __asm__ volatile("" ::: "memory");
    }
    record->used=1;
    return record;
}

#if COMPUTE_UNIFIED && COMPUTE_BLE
#define DMA_EVIDENCE 1
#else
#define DMA_EVIDENCE 0
#endif
#if DMA_EVIDENCE
#include "dma_evidence.h"
#endif

typedef struct {
#if DMA_EVIDENCE
    DmaEvent event;
#endif
    GraphKey key;
    int mode;
    unsigned probe_modes, estimate;
    unsigned headroom, warning, hard_refusal;
#if COMPUTE_M7
    unsigned over_period, preferred, quick_recall, deferred;
    unsigned quick_edit, full_live, input_modes;
#if DMA_EVIDENCE
    unsigned rollback;
#endif
#endif
    const char *reason;
} DmaDecision;

#if COMPUTE_WET
static unsigned usb_copy_cost(unsigned io, unsigned frames)
{
    unsigned us = ((io & LOAD_IN) ? 6 : 0) + ((io & LOAD_OUT) ? 4 : 0);
    if (io & (LOAD_INPUT_MIX|LOAD_OUTPUT_MIX)) us+=10;
    if (io & LOAD_SEND_OUTPUT) us+=4;
    return us * FM1_TICKS_PER_US * frames / EFFECT_FRAMES;
}

static __attribute__((noinline,minsize)) int usb_observed_budget(const GraphTiming *sample, const GraphKey *target, int mode,
                               unsigned *peak, unsigned *window)
{
    if (!sample) return 0;
    unsigned changed = target->services ^ sample->key.services;
    if (changed & ~(LOAD_IN | LOAD_OUT | LOAD_USB_ROUTES)) return 0;
    if ((changed&LOAD_USB_ROUTES) && !(changed&(LOAD_IN|LOAD_OUT))) return 0;
    unsigned added = changed & target->services;
    unsigned removed = changed & sample->key.services;
    // A running duplex peak also bounds the remaining simplex direction.
    if (removed && (added || sample != observing)) return 0;
    if (memcmp(target, &sample->key, __builtin_offsetof(GraphKey, services))) return 0;
    if ((sample->faults | sample->budget) & (1u << mode)) return removed ? 0 : -1;

    unsigned ticks = sample->demand[mode] + usb_copy_cost(added, modes[mode].frames);
    unsigned span=sample->window[mode] ? sample->window[mode] : modes[mode].period_ticks;
    if (ticks>65535 || ticks*(*window)>(*peak)*span) {
        *peak=ticks;
        *window=span;
    }
    return sample->paired[mode] >= SHORT_PROVEN_BLOCKS;
}
#endif

#if COMPUTE_M7
typedef struct { unsigned frames; const FxInstance *owner; } DmaMinimum;
static void dma_min_add(DmaMinimum *min,const FxInstance *inst,const uint8_t *port)
{
    if (!inst) return;
    unsigned frames=fx_dma_count(inst->image,port);
    if (frames>min->frames) *min=(DmaMinimum){frames,inst};
}

static void dma_min_worker(DmaMinimum *min)
{
    // A worker can retire between foreground admission and publication.
    if (wet.inflight) {
        const WetBank *job=&wet_banks[wet.work];
        dma_min_add(min,job->instance,job->params);
    }
    if (wet.playable) {
        const WetBank *job=&wet_banks[wet.play];
        dma_min_add(min,job->instance,job->params);
    }
    if (spl.pending) dma_min_add(min,spl.job_owner,spl.params);
    if (!nam_lane.done) dma_min_add(min,nam_lane.job,nam_lane.params);
}

static __attribute__((noinline,minsize)) DmaMinimum dma_minimum(const FxSetup *graph,unsigned services)
{
    DmaMinimum min={8,NULL};
    if (!FX_SPL2) return min;
    for (unsigned bits=graph->enabled;bits;bits&=bits-1) {
        const FxInstance *inst=graph->slot[__builtin_ctz(bits)];
        // REAMP skips the instrument graph but the wet lane still feeds
        // silence through the worker and any detached tails.
        if (inst && (!(services&LOAD_REAMP) || wet_enabled(inst)))
            dma_min_add(&min,inst,inst->value);
    }
    for (unsigned bits=sync_tail_plan(graph)|(sync_tails.ringing & ~graph->retire);bits;bits&=bits-1) {
        const FxInstance *inst=fx_instances+__builtin_ctz(bits);
        dma_min_add(&min,inst,inst->value);
    }
    const FxInstance *tail=wet_retained(graph);
    if (tail) dma_min_add(&min,tail,wet.active ? tail->value : wet.tail_params);
    dma_min_worker(&min);
    return min;
}
#endif

#if COMPUTE_WET
static unsigned wet_dma_max(const FxSetup *graph,const FxInstance *async)
{
    return async ? async->image[60] : wet_retained(graph) ? wet.frames : 0;
}
#if COMPUTE_M7
static int self_contained_slots(const FxSetup *graph,unsigned enabled)
{
    for (unsigned i=0;i<FX_SLOTS;++i)
        if ((enabled&(1u<<i)) && (split_effect(graph->slot[i]) || fx_resources(graph->slot[i]->image)))
            return 0;
    return 1;
}
#endif
#endif
// Price the complete target, irrespective of how many switches changed
// or whether the request came from a scene, the editor or a MIDI mapping.
// HOLD can also be the retirement step of a replacement.
static __attribute__((noinline,section(".xip_cold"))) int resident_enable(const FxSetup *graph,int transition)
{
#if COMPUTE_M7
    return (transition==DMA_HOLD || transition==DMA_TOGGLE || transition==DMA_USER_ENABLE) &&
        (graph->enabled & ~fx_live.enabled) && !graph->retire &&
        graph->parallel==fx_live.parallel && !memcmp(graph->slot,fx_live.slot,sizeof fx_live.slot);
#else
    (void)graph;
    return transition==DMA_USER_ENABLE;
#endif
}

static __attribute__((minsize)) DmaDecision plan_graph_for(const FxSetup *graph, unsigned services, int fixed, unsigned limit, unsigned minimum_frames, int transition)
{
    DmaDecision d = {.key = graph_key(graph, services), .reason = "Minimum"};
#if COMPUTE_M7
    int mapped=transition==DMA_TOGGLE;
    int user_enable=resident_enable(graph,transition);
#endif
    if (transition==DMA_USER_ENABLE) transition=DMA_TOGGLE;
#if COMPUTE_M7
    if (latency_override==LATENCY_SAFE && minimum_frames<16) minimum_frames=16;
    unsigned declared=dma_minimum(graph,services).frames;
    const char *minimum_error="LLFX minimum DMA";
    if (declared>minimum_frames) minimum_frames=declared;
#if DMA_EVIDENCE
    d.event.declared=declared;
    d.event.effective=minimum_frames;
    // A hard refusal can return before the per-size loop.
    for (unsigned j=0;j<5;++j) d.event.row[j].reason=EV_RESOURCE;
#endif
    int locked=fixed>=0 ? fixed : services&(LOAD_IN|LOAD_OUT) ?
        (active_mode>=0 ? active_mode : last_stream_mode) : -1;
    if (locked>=0 && modes[locked].frames<declared) {
        d.mode=-1;
        d.hard_refusal=1;
        d.reason=minimum_error;
        return d;
    }
    FxInstance *nam=nam_requested(graph);
    if (nam) {
        unsigned count=0;
        int long_cab=0;
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *other=graph->slot[i];
            if (!(graph->enabled & (1u<<i))) continue;
            count+=nam_effect(other);
            if (split_effect(other) && !fx_exchange(other->image) && fx_get(other,split_desc(other)[13])) long_cab=1;
        }
        const char *reason=0;
        if (!worker_online()) reason=worker_unavailable_reason();
        else if (nam_lane.owner==nam && nam_lane.failed) reason=nam_lane.failed;
        else if (count>1) reason="Second NAM active";
        else if (long_cab || (spl.long_on && (!spl.owner || !fx_exchange(spl.owner->image))) ||
                 (spl.running && !fx_exchange(spl.job_owner->image))) reason="CPU1: Long CAB";
        else if (wet_requested(graph)) reason="CPU1: wet effect";
        else if (wet_retained(graph) || wet.inflight) reason="CPU1: wet tail";
        else if (services & (LOAD_IN|LOAD_OUT)) reason="CPU1: USB audio";
        if (reason) {
            d.mode=-1;
            d.hard_refusal=1;
            d.reason=reason;
            return d;
        }
    }
#endif
    // Engineering allowances in TIMER4 ticks. The M5 DMA16 empty peak was
    // 70 us. Reserve 20 us once per IRQ and 50 us per internal slice.
    unsigned service_ticks = 50 * FM1_TICKS_PER_US;
#if COMPUTE_WET
    uint32_t ringing=sync_tail_plan(graph);
    FxInstance *async = wet_requested(graph);
    unsigned wet_frames = wet_dma_max(graph,async);
#if COMPUTE_M7
    // Keep the older allowance for active services and
    // worker/tail paths. The audited dry path fits a 40 us slice allowance
    // in addition to the unchanged 20 us interrupt allowance.
    if (!services && !async && !wet.owner && !wet_frames && !ringing)
        service_ticks=40*FM1_TICKS_PER_US;
#endif
    if (wet_frames && (!async || (services & LOAD_REAMP))) service_ticks += 10 * FM1_TICKS_PER_US;
#endif
    if (d.key.split) service_ticks += 5 * FM1_TICKS_PER_US;
    if (services & LOAD_GATE) service_ticks += 20 * FM1_TICKS_PER_US;
    if (services & LOAD_TUNER) service_ticks += 15 * FM1_TICKS_PER_US;
#if !COMPUTE_WET
    if (services & LOAD_IN) service_ticks += 25 * FM1_TICKS_PER_US;
    if (services & LOAD_OUT) service_ticks += 60 * FM1_TICKS_PER_US;
#endif
    if (services & LOAD_REAMP) service_ticks += 8 * FM1_TICKS_PER_US;

    if (fixed < 0) limit = MINIMAL_DSP_LIMIT;
    // Include a prospective SET_INTERFACE in the lock before acknowledging it.
    int pinned = fixed;
    if (pinned < 0 && (services & (LOAD_IN | LOAD_OUT)))
        pinned = active_mode >= 0 ? active_mode : last_stream_mode;
#if COMPUTE_M7
    if (latency_override==LATENCY_SAFE && pinned>=0 && modes[pinned].frames<16) {
        d.mode=-1;
        d.hard_refusal=1;
        d.reason="USB DMA below SAFE";
        return d;
    }
#endif
    unsigned measured_slots=0;
    for (unsigned slot=0;slot<FX_SLOTS;++slot) {
        const FxInstance *inst=graph->slot[slot];
        if ((d.key.enabled&(1u<<slot)) && inst->budget_key==fx_budget_key(inst))
            measured_slots|=1u<<slot;
    }
#if COMPUTE_WET && COMPUTE_M7
    // A toggle or an edit on an established USB stream has an actual baseline.
    // Charge the entire proven old callback (including the removed effect)
    // plus the isolated costs of all new instances. This avoids charging
    // the same USB/service reservations again on top of a measured peak.
    unsigned added_slots=0;
    int enabling=transition==DMA_TOGGLE || transition==DMA_HOLD;
    int warmed_epoch=enabling && dma_meter.consecutive==SHORT_PROVEN_BLOCKS && !budget_changed;
    int live_trial=0;
    // An unchanged NAM worker and bound short IR are already timed in
    // the old callback. Only price new synchronous slots on this path.
    int same_lane=nam && nam==nam_lane.owner && !nam_lane.failed &&
        !tuning && !spl.long_on && !spl.running && !budget_changed && !strikes && !adaptive_pending &&
        graph!=&fx_live && !(fx_live.enabled & ~graph->enabled) &&
        !memcmp(graph->slot,fx_live.slot,sizeof fx_live.slot);
    int bounded_edit=(fixed<0 || (same_lane && fixed==active_mode)) && active_mode>=0 && observing &&
        (enabling || (pinned==active_mode && (services&(LOAD_IN|LOAD_OUT)))) &&
        graph!=&fx_live && !async && !wet.owner && !ringing &&
        (same_lane || (!nam && !spl.bound)) &&
        services==observing->key.services &&
        !d.key.split && !observing->key.split && d.key.mhz==observing->key.mhz &&
        !((observing->faults|observing->budget)&(1u<<active_mode));
    if (bounded_edit) {
        GraphKey current=graph_key(&fx_live,services);
        int exact=!memcmp(&current,&observing->key,sizeof current);
        // CC and bypass can arrive in one foreground pass. The timing key
        // then lags the actual audio. A warmed, uninterrupted dry epoch is
        // still usable for a short live trial, never for qualification.
        live_trial=!same_lane && enabling && pinned<0 && !(services&LOAD_REAMP) &&
            trial_size(active_mode) && !tuning && !adaptive_pending && !strikes &&
            dma_meter.consecutive==SHORT_PROVEN_BLOCKS && dma_meter.have_peak &&
            dma_meter.have_gap && dma_meter.gap && !sync_tails.ringing &&
            !current.split && current.enabled==observing->key.enabled &&
            !(current.enabled & ~d.key.enabled) && !(current.enabled & ~measured_slots) &&
            !memcmp(graph->slot,fx_live.slot,sizeof fx_live.slot);
        bounded_edit=exact && (observing->paired[active_mode]>=SHORT_PROVEN_BLOCKS ||
            (warmed_epoch && observing->paired[active_mode]));
        for (unsigned i=0;i<FX_SLOTS && (bounded_edit || live_trial);++i) {
            if (!(d.key.enabled&(1u<<i))) continue;
            const FxInstance *inst=graph->slot[i];
            if (same_lane && (current.enabled&(1u<<i))) {
                if (split_effect(inst) && (inst!=spl.owner || !spl.bound))
                    bounded_edit=0;
                continue;
            }
            if (split_effect(inst) || fx_resources(inst->image)) bounded_edit=live_trial=0;
            if (!(current.enabled&(1u<<i)) || inst!=fx_live.slot[i]) {
                added_slots|=1u<<i;
                if (!(measured_slots&(1u<<i)) || inst->budget_block!=modes[active_mode].frames ||
                    inst->budget_frames<SHORT_PROVEN_BLOCKS*inst->budget_block)
                    live_trial=0;
            }
        }
    }
#endif
    GraphTiming *record = find_timing(&d.key);
    unsigned vetoed=0;
    Workload work = {0};
    int trial_mode = -1, larger_trial = -1;
#if COMPUTE_M7
    int measure_nam=0, budget_trial=-1;
    int minimal=pinned<0 && latency_override==LATENCY_PRESET && !(services&LOAD_REAMP);
    unsigned proven=0;
    // A real, settled run can exist without a synthetic qualification
    // (notably after the radio comes up). Only a matching synchronous
    // graph may use this evidence. A failed trial always needs a re-test.
    // find_timing matched the complete target key. After intervening
    // bypass edits observing belongs to the source, even at the same
    // period. A parked recall still validates the new muted banks.
    int parked_return=transition==DMA_EDIT && recall_probing && active_mode<0 && parked_mode>=0;
    // Once parked there is no running floor. A different resident
    // bypass combination can return to its own shorter played period.
    // A speculative increase still needs independent qualification.
    int resident_return=parked_return && record!=observing &&
        !memcmp(graph->slot,fx_live.slot,sizeof fx_live.slot);
    // Leaving FIXED for MINIMAL need not interrupt a settled stream to
    // test the same route at the same size. Never override a timing veto.
    int unpin=transition==DMA_EDIT && graph==&fx_live && record && record==observing &&
        active_mode>=0 && fixed_mode==active_mode && !adaptive_pending && !budget_changed;
    int returning=minimal && ((user_enable && active_mode>=0) || parked_return || unpin) && record &&
        !d.key.split && !async && !(parked_return ? wet_retained(graph) : wet.owner) && !wet_frames && !ringing &&
        !nam && !nam_lane.owner && !tuning && !spl.running && !spl.long_on &&
        !record->retry && self_contained_slots(graph,d.key.enabled);
    int played=-1, warm_return=-1;
#endif
    for (unsigned j = 1; j < sizeof latency_modes / sizeof latency_modes[0]; ++j) {
        int i = latency_modes[j];
#if DMA_EVIDENCE
        DmaCandidate *ev=d.event.row+j-1;
        ev->reason=EV_PINNED;
#endif
        if (pinned >= 0 && i != pinned) continue;
        unsigned frames = modes[i].frames;
#if DMA_EVIDENCE
        ev->reason=frames<declared ? EV_MINIMUM : frames<minimum_frames ? EV_FLOOR : EV_WORKER_MAX;
#endif
        if (frames<minimum_frames) continue;
#if COMPUTE_WET
        if (wet_frames && frames > wet_frames) continue;
#endif
        unsigned calls = frames <= EFFECT_FRAMES ? 1 : frames / EFFECT_FRAMES;
        unsigned demand = 20 * FM1_TICKS_PER_US + service_ticks * frames / EFFECT_FRAMES;
#if COMPUTE_WET
        if (!record || record->paired[i] < SHORT_PROVEN_BLOCKS)
            demand += usb_copy_cost(services, frames);
#endif
#if COMPUTE_WET && COMPUTE_M7
        unsigned replacement_cost=0;
#endif
        for (unsigned slot = 0; slot < FX_SLOTS; ++slot)
            if (d.key.enabled & (1u << slot)) {
                const FxInstance *inst = graph->slot[slot];
                unsigned live=(measured_slots&(1u<<slot)) ? fx_budget_cost(inst,frames) : 0;
                unsigned measured = frames > 16 ? inst->window_ticks[j-3] : 0;
                unsigned cost=live ? live : measured ? measured : calls * (frames == 8 ? inst->ticks8 : inst->ticks16);
#if DMA_EVIDENCE
                if (live) ev->flags|=EV_LIVE_COST;
                else if (inst->hint_hit) ev->flags|=EV_HINT;
                else if (wet_enabled(inst) || split_effect(inst)) ev->flags|=EV_WORKER_COST;
#endif
#if COMPUTE_M7
                if (clock_domain==396) cost=(cost*10+10)/11;
#endif
                demand+=cost;
#if COMPUTE_WET && COMPUTE_M7
                if (added_slots&(1u<<slot)) replacement_cost+=cost+3*FM1_TICKS_PER_US*calls;
#endif
            }
#if COMPUTE_WET
        for (uint32_t bits=ringing;bits;bits&=bits-1) {
            const FxInstance *tail=fx_instances+__builtin_ctz(bits);
            demand+=calls*(frames==8 ? tail->ticks8 : tail->ticks16);
        }
#endif
        unsigned window = modes[i].period_ticks;
#if COMPUTE_M7
        // Include the transition once in provisional costs. A measured
        // live callback already ran EQ. Muted probes add it when stored.
        if (d.key.eq_reserved) demand+=master_eq_budget(frames);
#endif
#if COMPUTE_WET
#if COMPUTE_M7
        // Re-adding a known synchronous graph on a pinned stream has
        // the same bound as opening USB on that measured dry graph.
        // Never start a probe here or override a target veto below.
        if (fixed<0 && i==active_mode && graph!=&fx_live &&
            (transition==DMA_EDIT || transition==DMA_TOPOLOGY) &&
            (services&(LOAD_IN|LOAD_OUT)) && !async && !wet.owner && !ringing &&
            !spl.bound && !nam && !d.key.split && !strikes && !adaptive_pending &&
            !adaptive_busy && !tuning && !(services&LOAD_INPUT_MIX) && demand>window*limit/100) {
            GraphKey dry=d.key;
            int simple=self_contained_slots(graph,dry.enabled);
            dry.services &= ~(LOAD_IN|LOAD_OUT|LOAD_USB_ROUTES);
            GraphTiming *sample=find_timing(&dry);
            unsigned peak=0, span=window;
            if (simple && sample && sample->window[i] && sample->clean[i]==SHORT_PROVEN_BLOCKS &&
                usb_observed_budget(sample,&d.key,i,&peak,&span)>0) {
#if DMA_EVIDENCE
                ev->flags|=EV_MEASURED;
#endif
                demand=peak;
                window=span;
            }
        }
        if (bounded_edit && added_slots && i==active_mode && observing->window[i]) {
            unsigned measured=observing->demand[i]+replacement_cost;
            unsigned span=observing->window[i];
            if (observing->paired[i]<SHORT_PROVEN_BLOCKS) {
                // A knob edit starts a new key inside a running DMA epoch.
                // Bound the old callbacks by their worst measured free time
                // since publication, including all intervening knob edits.
                measured=window-dma_meter.gap+replacement_cost;
                span=window;
            }
            if (measured<demand) {
#if DMA_EVIDENCE
                ev->flags|=EV_MEASURED;
#endif
                demand=measured;
                window=span;
            }
        }
#endif
        if (fixed < 0 && graph == &fx_live && !adaptive_busy && i == active_mode &&
            (services & (LOAD_IN | LOAD_OUT))) {
            unsigned peak = 0;
            int live = usb_observed_budget(observing, &d.key, i, &peak, &window);
            // A fully observed current stream already includes its own
            // copy cost. The previous subset only bridges endpoint startup.
            int prior = live ? 0 : usb_observed_budget(usb_baseline, &d.key, i, &peak, &window);
#if DMA_EVIDENCE
            ev->reason=EV_USB;
#endif
            if (live < 0 || prior < 0) continue;
            // Partial observations can increase the estimate. Only a warmed
            // route can supersede the pessimistic sum of isolated LLFX peaks.
            if (live || prior || peak > demand) {
#if DMA_EVIDENCE
                ev->flags|=EV_MEASURED;
#endif
                demand=peak;
            }
        }
#endif
        // An explicit edit may remeasure a previously rejected size if
        // no direct start is possible. Never offer it for promotion.
        int veto=record && ((record->faults | record->budget) & (1u << i));
#if DMA_EVIDENCE
        if (veto) {
            ev->reason=EV_HISTORY;
            ev->flags|=EV_VETO;
            ev->estimate=demand;
        }
#endif
        if (veto && fixed < 0 && transition==DMA_EDIT) {
            if (!d.probe_modes) d.estimate=demand;
            d.probe_modes |= 1u<<i;
        }
        if (veto && fixed < 0) {
            if (!vetoed && !d.probe_modes) d.estimate=demand;
            vetoed|=1u<<i;
#if COMPUTE_M7
            // A prior live budget warning alone must not strand an
            // overloaded epoch. Keep it behind every non-vetoed size.
            // Failed trials, driver faults and stream pins remain binding.
            if (transition==DMA_PRESSURE && budget_trial<0 && pinned<0 &&
                !(services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) &&
                !((record->faults|record->probe_failed)&(1u<<i))) {
                budget_trial=i;
                work.worst_ticks[i]=demand;
                work.shortest_ticks[i]=window;
            }
#endif
            if (transition!=DMA_RECOVER) continue;
#if COMPUTE_M7
            // Low load at a larger size cannot disprove a smaller block's
            // measured failure. A new graph key gets its own history.
            if (record->probe_failed & (1u<<i)) continue;
#endif
        }
        int use_peak=!veto;
#if COMPUTE_M7
        // After the ordinary settle, headroom and bounce checks, use the
        // current cost forecast for a proven short block with an isolated
        // on-time peak. A full trial veto still prevents this downshift.
        if (transition==DMA_RECOVER && record && trial_size(i) &&
            record->clean[i]==SHORT_PROVEN_BLOCKS &&
            record->demand[i]>record->window[i]*MINIMAL_DSP_LIMIT/100 &&
            record->demand[i]<record->window[i])
            use_peak=0;
        int measured_graph=use_peak && record && record->window[i] &&
            ((record->qualified&(1u<<i)) || record->paired[i]>=SHORT_PROVEN_BLOCKS);
        if (measured_graph) {
#if DMA_EVIDENCE
            ev->flags|=EV_MEASURED;
#endif
            demand=record->demand[i];
            window=record->window[i];
        } else if (live_trial && !bounded_edit && added_slots && i==active_mode) {
            // The old peak spans all control edits since bypass. Never
            // supersede measured target history or qualify a different DMA.
            unsigned measured=dma_meter.peak+replacement_cost;
            if (measured<demand) {
#if DMA_EVIDENCE
                ev->flags|=EV_MEASURED;
#endif
                demand=measured;
            }
        }
#endif
        if (!d.probe_modes) d.estimate=demand;
        d.probe_modes |= 1u<<i;
        if (record && use_peak && record->window[i] &&
            demand<=65535 && record->demand[i]*window > demand*record->window[i]) {
#if DMA_EVIDENCE
            ev->flags|=EV_MEASURED;
#endif
            demand=record->demand[i];
            window=record->window[i];
        }
        // A conservative NAM estimate selects measurement, never a larger
        // cold DMA by itself. Do not retry a vetoed size during promotion.
#if COMPUTE_M7
        unsigned check_limit=fixed>=0 && active_mode!=i ? limit :
                             trial_size(i) ? SHORT_RUNNING_PERCENT : MINIMAL_DSP_LIMIT;
        // An actual on-time run can exceed the cold forecast margin.
        // Never apply this to a veto, a pinned service or an automatic downshift.
        if (minimal && measured_graph && enabling && record->clean[i]==SHORT_PROVEN_BLOCKS &&
            demand<=window*SHORT_RUNNING_PERCENT/100)
            proven|=1u<<i;
        unsigned bit=1u<<i;
        if (returning && (!parked_return || i==parked_mode ||
            (resident_return && !trial_size(i) && frames<modes[parked_mode].frames)) &&
            (!unpin || i==active_mode) &&
            measured_graph && (record->last_good&bit) &&
            !((record->provisional|record->probe_failed)&bit) &&
            record->paired[i]==SHORT_PROVEN_BLOCKS && record->clean[i]==SHORT_PROVEN_BLOCKS &&
            demand && demand<window)
            played=i;
        // A fresh instance can be cheap for hundreds of milliseconds.
        // On parked recall, prefer the shortest genuinely played epoch
        // over speculative short slices, even when warm peaks exceeded
        // the forecast margin. Never replace a veto with a measurement.
        if (returning && parked_return && warm_return<0 && !veto &&
            (record->warmed&bit) && !(record->probe_failed&bit) &&
            !(record->provisional&bit) && record->clean[i]==SHORT_PROVEN_BLOCKS &&
            record->paired[i]==SHORT_PROVEN_BLOCKS && record->demand[i] &&
            record->demand[i]<record->window[i])
            warm_return=i;
        // A full callback already includes services and coincident peaks.
        // A prior short window is usable only if fully played and clean.
        if (minimal && (transition==DMA_RECHECK || transition==DMA_RECOVER) &&
            graph==&fx_live && record && record==observing && active_mode==DMA48_16 && i==DMA48_8 &&
            !veto && !(record->probe_failed&bit) &&
            record->paired[active_mode]==SHORT_PROVEN_BLOCKS &&
            record->clean[active_mode]==SHORT_PROVEN_BLOCKS && !d.key.split &&
            !tuning && !async && !wet.owner && !wet_frames && !ringing && !nam &&
            !nam_lane.owner && !spl.running && !spl.long_on && self_contained_slots(graph,d.key.enabled) &&
            record->demand[active_mode]) {
            unsigned estimate=record->demand[active_mode];
            if (transition==DMA_RECOVER && dma_recovery.peak) {
                // Only the sample work scales. Keep the 20 us IRQ allowance
                // intact and add the same 3 us/call guard as live edits.
                // This is a forecast for one guarded restart, never a pair
                // or qualification at the shorter period.
                unsigned projected=(dma_recovery.peak+20*FM1_TICKS_PER_US+1)/2 +
                    __builtin_popcount(d.key.enabled)*3*FM1_TICKS_PER_US;
                estimate=projected;
            }
            if (record->window[i]) {
                // A rare on-time peak can be above the forecast margin.
                // Keep its actual pair and require both a clean short run
                // and enough headroom in the new settled window.
                if (transition==DMA_RECOVER && dma_recovery.peak &&
                    estimate<=modes[i].period_ticks*limit/100 &&
                    record->paired[i]==SHORT_PROVEN_BLOCKS && record->clean[i]==SHORT_PROVEN_BLOCKS &&
                    !(record->provisional&bit) && record->demand[i] &&
                    record->demand[i]<=record->window[i]*SHORT_RUNNING_PERCENT/100) {
                    demand=record->demand[i];
                    window=record->window[i];
                    played=i;
#if DMA_EVIDENCE
                    ev->flags|=EV_MEASURED;
#endif
                }
            } else if (estimate<=window*limit/100 && estimate<demand) {
                demand=estimate;
#if DMA_EVIDENCE
                ev->flags|=EV_MEASURED;
#endif
            }
        }
        if (nam && !work.compatible && !measured_graph && transition<=DMA_TOPOLOGY &&
            !(services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) && !tuning &&
            (veto || demand>window*check_limit/100))
            measure_nam=1;
#endif
        if (trial_mode < 0 && pinned < 0 && !(services & (LOAD_IN | LOAD_OUT)) && trial_size(i) &&
            ((record && record->clean[i] == SHORT_PROVEN_BLOCKS) ||
             demand <= window * SHORT_TRIAL_PERCENT / 100))
            trial_mode = i;
#if DMA_EVIDENCE
        ev->estimate=demand;
        ev->window=window;
        ev->limit=limit;
        ev->reason=demand>window*limit/100 ? EV_ESTIMATE : 0;
#endif
        work.shortest_ticks[i] = window;
        work.worst_ticks[i] = demand;
        work.compatible |= 1u << i;
        if (transition==DMA_PRESSURE && larger_trial < 0)
            larger_trial = i;
    }
#if COMPUTE_M7
    if (larger_trial<0) larger_trial=budget_trial;
    if (measure_nam) {
        d.mode=-1;
        d.reason="Measure NAM route";
    } else
#endif
    if (fixed >= 0 && (work.compatible & (1u << fixed))) {
        d.mode = fixed;
        d.reason = "Fixed size";
        if (record && (record->faults & (1u << fixed))) {
            d.warning = 1;
            d.reason = "DMA faults";
        } else if (work.worst_ticks[fixed] > work.shortest_ticks[fixed] * limit / 100) {
            d.warning = 1;
            d.reason = "DSP LIMIT exceeded";
        }
    } else {
        d.mode = trial_mode >= 0 && transition!=DMA_RECHECK && transition!=DMA_RECOVER ? trial_mode : select_mode_limit(&work, limit);
        if (fixed >= 0) d.reason = "Wet block limit";
        else if (pinned >= 0) d.reason = d.mode < 0 ? "USB DMA: no budget" : "USB DMA locked";
        else if (d.mode < 0 && transition==DMA_PRESSURE && larger_trial >= 0) {
            // Repeated live pressure, but all larger sizes fail the estimate.
            // Try the next compatible size that has no veto from actual playback.
            d.mode = larger_trial;
            d.reason = "DMA load trial";
            d.warning = 1;
        } else if (d.mode < 0) d.reason = d.probe_modes ? "Estimated DSP budget" : "No compatible DMA";
        else if (d.mode != DMA48_8)
            d.reason = record && record->faults ? "Smaller DMA faults" : "Smaller DMA budget";
    }
#if COMPUTE_M7
    if ((transition==DMA_TOGGLE || transition==DMA_HOLD) && fixed<0 && active_mode>=0 &&
        (work.compatible&(1u<<active_mode)) && record && record->clean[active_mode]==SHORT_PROVEN_BLOCKS &&
        record->demand[active_mode]<=
        record->window[active_mode]*MINIMAL_DSP_LIMIT/100) {
        d.mode=active_mode;
        d.reason="Measured route";
    }
#endif
#if COMPUTE_WET && COMPUTE_M7
    // A parked recall has no live period to hold. An over-period trial
    // is not a direct choice. Reuse the last qualified and played size
    // for this exact key. The retained worst pair must still fit MINIMAL's
    // live margin. start_banks will validate the new epoch as usual.
    if ((d.mode<0 || (trial_size(d.mode) && work.worst_ticks[d.mode]>=work.shortest_ticks[d.mode])) &&
        minimal && transition==DMA_EDIT && recall_probing && active_mode<0 &&
        record && !d.key.split && !tuning && !nam && !nam_lane.owner && !wet_frames &&
        !wet_retained(graph) && !ringing && !spl.running && !spl.long_on) {
        unsigned eligible=work.compatible & record->last_good & record->qualified & ~record->probe_failed;
        if (eligible && self_contained_slots(graph,d.key.enabled)) {
            unsigned i=__builtin_ctz(eligible);
            if (record->clean[i]==SHORT_PROVEN_BLOCKS && record->window[i] &&
                record->demand[i]<=record->window[i]*SHORT_RUNNING_PERCENT/100)
                proven|=eligible;
        }
    }
    if (proven && !measure_nam && (d.mode<0 ||
        work.worst_ticks[d.mode]>=work.shortest_ticks[d.mode])) {
        work.compatible=proven;
        d.mode=select_mode_limit(&work,SHORT_RUNNING_PERCENT);
        d.reason="Measured route";
    }
    // Do not turn one on-time excursion above 98% into an all-size
    // refusal. The ordinary clean window and strike logic remain binding.
    if (played>=0 && (d.mode<0 || modes[d.mode].frames>modes[played].frames ||
        work.worst_ticks[d.mode]>=work.shortest_ticks[d.mode] ||
        (trial_size(d.mode) && !record->window[d.mode] &&
         work.worst_ticks[d.mode]>work.shortest_ticks[d.mode]*MINIMAL_DSP_LIMIT/100))) {
        d.mode=played;
        d.reason="Live return";
    }
    // At 32 the same synchronous graph runs two 16-frame DSP slices.
    // On a repeat recall the 16-frame driver may still be open. Keep it
    // only if both the cold 16 estimate fits a period and the worst warm
    // pair would fit with a second full IRQ allowance. This is a forecast,
    // not qualification. Never transfer a success across sizes or ignore
    // a previous failed or partial epoch at 16.
    int keep16=warm_return==DMA48_32 && parked_mode==DMA48_16 && d.mode==DMA48_16 &&
        !record->window[DMA48_16] && !(record->probe_failed&(1u<<DMA48_16)) &&
        work.worst_ticks[DMA48_16]<work.shortest_ticks[DMA48_16] &&
        record->demand[DMA48_32]+20*FM1_TICKS_PER_US<=
            record->window[DMA48_32]*SHORT_RUNNING_PERCENT/100;
    if (!keep16 && warm_return>=0 && !measure_nam && (d.mode<0 ||
        modes[warm_return].frames<=modes[d.mode].frames ||
        (!record->window[d.mode] && work.worst_ticks[d.mode]>
            work.shortest_ticks[d.mode]*MINIMAL_DSP_LIMIT/100) ||
        work.worst_ticks[d.mode]>=work.shortest_ticks[d.mode])) {
        d.mode=warm_return;
        d.reason="Warm live route";
    }
    // A veto still blocks a direct start. On a user edit keep the *whole*
    // structural set for muted qualification, even with partial history.
    // A previously working period outranks a speculative short block.
    int provisional=d.mode>=0 && trial_size(d.mode) &&
        work.worst_ticks[d.mode]>=work.shortest_ticks[d.mode];
    if ((d.mode<0 || provisional) && vetoed && d.key.enabled && pinned<0 &&
        (transition==DMA_TOPOLOGY || enabling) && !(services&LOAD_REAMP) && !tuning) {
        d.probe_modes|=vetoed;
        unsigned trusted=d.probe_modes & ~record->faults & ~record->probe_failed;
        d.preferred=trusted & (record->last_good|record->qualified);
        if (!d.preferred && minimal) d.preferred=trusted & record->budget;
        if (d.mode<0) d.reason="DMA history";
    }
    // A cold 8 forecast between 100 and 120 percent would otherwise
    // force a muted probe. A startup fault before its first timed pair
    // can then veto 8 indefinitely, unlike a still higher forecast.
    // Prefer a compatible direct 16 here and let the settled graph
    // decide. Never bypass a measured veto or defer a proven return.
    if (minimal && transition==DMA_EDIT && recall_probing && active_mode<0 &&
        d.mode==DMA48_8 && work.worst_ticks[DMA48_8]>=work.shortest_ticks[DMA48_8] &&
        (work.compatible&(1u<<DMA48_16)) &&
        work.worst_ticks[DMA48_16]<work.shortest_ticks[DMA48_16] &&
        (!record || (!record->window[DMA48_8] &&
         !(record->probe_failed&((1u<<DMA48_8)|(1u<<DMA48_16))))) &&
        !d.key.split && !async && !wet_retained(graph) && !wet_frames && !ringing &&
        !nam && !nam_lane.owner && !spl.running && !spl.long_on && !tuning &&
        self_contained_slots(graph,d.key.enabled)) {
        d.mode=DMA48_16;
        d.reason="Smaller DMA budget";
    }
    // A cold 16 just inside the deadline can already exceed the live
    // warning margin. Start directly at 32 only when the forecast there
    // recovers that margin. A measured 16 always gets its ordinary vote.
    // Keep over-period proposals on the existing guarded trial path.
    if (minimal && parked_return && d.mode==DMA48_16 &&
        work.worst_ticks[DMA48_16]>work.shortest_ticks[DMA48_16]*SHORT_RUNNING_PERCENT/100 &&
        work.worst_ticks[DMA48_16]<work.shortest_ticks[DMA48_16] &&
        (work.compatible&(1u<<DMA48_32)) &&
        work.worst_ticks[DMA48_32]<=work.shortest_ticks[DMA48_32]*SHORT_RUNNING_PERCENT/100 &&
        (!record || (!record->window[DMA48_16] && !record->window[DMA48_32] &&
         !(record->probe_failed&((1u<<DMA48_16)|(1u<<DMA48_32))))) &&
        !d.key.split && !async && !wet_retained(graph) && !wet_frames && !ringing &&
        !nam && !nam_lane.owner && !spl.running && !spl.long_on && !tuning &&
        self_contained_slots(graph,d.key.enabled)) {
        d.mode=DMA48_32;
        d.deferred=1;
        d.reason="Smaller DMA budget";
    }
    // Bound a repeated CC stream to one failed sweep per two settle
    // intervals. Panel, editor and scene retries use the normal cooldown.
    if (d.mode<0 && mapped && active_mode>=0 && record && record->retry &&
        !record->retry_ram && !(d.probe_modes & ~(record->budget|record->faults)) &&
        fm1_ticks()-record->retry<2*TOPOLOGY_SETTLE_TICKS) {
        d.probe_modes=0;
        d.reason="DMA trial: retry shortly";
    }
#endif
    if (d.mode >= 0) {
        unsigned window = work.shortest_ticks[d.mode], demand = work.worst_ticks[d.mode];
#if COMPUTE_M7
        d.over_period=demand>=window && !(record && (record->rechecked&(1u<<d.mode)) &&
            record->clean[d.mode]==SHORT_PROVEN_BLOCKS);
#endif
        if (demand < window) d.headroom = 100 * (window - demand) / window;
    }
    return d;
}

static DmaDecision plan_graph(const FxSetup *graph, unsigned services, int fixed, unsigned limit)
{
    return plan_graph_for(graph, services, fixed, limit, 0, DMA_EDIT);
}

static int adaptive_admit(unsigned load)
{
    // SET_INTERFACE may enable both directions before the foreground runs.
    const FxSetup *graph = staged_graph ? staged_graph : &fx_live;
    if (adaptive_busy && (load & (LOAD_IN | LOAD_OUT) & ~adaptive_usb_request)) return 0;
#if COMPUTE_M7
    if (llp_work_parking && (load & (LOAD_IN | LOAD_OUT))) return 0;
#endif
    DmaDecision d = plan_graph(graph, usb_services((load & ~LOAD_EFFECTS) | adaptive_usb_request), fixed_mode, dsp_limit);
    if (d.mode < 0) adaptive_notice(d.reason);
    return d.mode >= 0;
}

// Compare observations from the SAME callback and its following bank
// boundary. At 48 kHz all supported intervals fit in 64000 timer ticks.
static __attribute__((noinline)) void worst_pair(unsigned *peak,unsigned *interval,unsigned service,unsigned window)
{
    if (!service || !window) return;
    if (service>65535) service=65535;
    if (window==*interval) {
        if (service>*peak) *peak=service;
    } else if (!*interval || service*(*interval)>(*peak)*window) {
        *peak=service;
        *interval=window;
    }
}

#if COMPUTE_M7
enum { PROBE_IDLE, PROBE_NO_SCRATCH, PROBE_RESOURCES, PROBE_START,
       PROBE_FAULT, PROBE_TIMEOUT, PROBE_OVER_BUDGET, PROBE_ACCEPTED };
enum { PROBE_WARM_FRAMES=12000, PROBE_TEST_FRAMES=6144 };
static struct {
    unsigned attempts, frames, peak, interval, faults, blocks, result, estimate, selected;
    uint8_t compatible, per_mode[MODE_COUNT], limit;
    uint16_t reserve;
    volatile uint8_t excursions;
    uint16_t warm;
} dma_admission;
#endif

#if COMPUTE_M7
// Sparse real overruns can be thousands of clean blocks apart. Preserve
// the ordinary fast strike path, but also escalate the third complete late
// pair within two settle intervals on one graph and one DMA epoch. Count
// transfers instead of TIMER4 timestamps so idle gaps cannot alias its wrap.
static __attribute__((noinline,minsize,section(".xip_cold")))
void adaptive_late_pair(unsigned service)
{
    if (!observing || adaptive_busy || admission_frame || budget_changed || tuning) return;
    unsigned now=dma.stats->transfers;
    unsigned span=2u*TOPOLOGY_SETTLE_TICKS/dma.mode->period_ticks;
    if (dma_meter.late_count==2 && now-dma_meter.first_late<=span) {
        dma_meter.late_count=0;
        worst_pair(&observing->demand[active_mode],&observing->window[active_mode],
                   service,dma.mode->period_ticks);
        // A saturated warning burst may already have been acknowledged.
        // Re-arm actual protection even then. The very next adaptive_observe
        // charges this fault once and updates the ordinary history.
        adaptive_pending|=DMA_FAULT_PENDING;
        if (strikes<2) strikes=2;
    } else {
        // Discard only the expired witness. An overrun near the right
        // edge of a previous window can start the next one.
        dma_meter.late_count=dma_meter.late_count && now-dma_meter.last_late<=span ? 2 : 1;
        dma_meter.first_late=dma_meter.last_late;
        dma_meter.last_late=now;
    }
}
#endif

// Keep strike escalation outside the normal paired IRQ path.
static __attribute__((noinline,minsize,section(".xip_cold")))
void adaptive_strike(int fault,int attributable,unsigned timed,unsigned window,int confirmed)
{
    unsigned bit=1u<<active_mode;
    clean_blocks = 0;
#if COMPUTE_M7
    if (!strikes) hard_strike=0;
    // A cold 32 can still be climbing through the warning margin.
    // Keep its original three-strike protection during the first second.
    if (!confirmed && (active_mode!=DMA48_32 || dma_meter.live_frames>=48000) &&
        strikes==2 && !hard_strike && !fault && attributable && timed<window &&
        fixed_mode<0 && !trial_size(active_mode) && !adaptive_pending &&
        latency_override==LATENCY_PRESET && !observing->key.spill &&
        !(observing->key.services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) &&
        !nam_lane.owner && !wet.owner && !spl.running && !spl.long_on) {
        dma_meter.confirm_ticks=0;
        dma_meter.confirm=SHORT_PROVEN_BLOCKS;
        return;
    }
    int rearm=!hard_strike && (fault || timed>window);
    hard_strike|=fault || timed>window;
    if (attributable) observing->rechecked &= ~bit;
#else
    int rearm=0;
#endif
    if (++strikes >= 3) {
#if COMPUTE_M7
        // Unpinned MINIMAL first moves the complete graph. A suffix
        // timeout or a worker fault still fails immediately in nam_process.
        if (nam_lane.owner && !nam_lane.failed && (fault || timed>=window)) {
            if (fixed_mode>=0 || active_mode==DMA48_128)
                nam_fail(fault ? "NAM DMA fault" : "NAM IRQ deadline");
            else
                // A true deadline miss must escalate even if an earlier
                // budget warning was already handled in this burst.
                adaptive_pending |= DMA_FAULT_PENDING;
        }
#else
        (void)timed;
        (void)window;
#endif
        if (fault || fixed_mode < 0) observing->clean[active_mode] = 0;
        if (attributable) {
            if (fault) observing->faults |= bit;
            else if (fixed_mode < 0) observing->budget |= bit;
        }
        int urgent=fault;
#if COMPUTE_M7
        // A late pair or driver fault within a mixed burst must survive
        // subsequent clean callbacks until the foreground responds.
        if (fixed_mode<0) urgent|=hard_strike;
#endif
        if (strikes==3 || adaptive_pending || rearm)
            adaptive_pending |= urgent ? DMA_FAULT_PENDING : DMA_BUDGET_PENDING;
        strikes = 3;
    }
}

static __attribute__((noinline)) void adaptive_observe(unsigned ticks, int paired, int fault)
{
    unsigned service=dma_meter.previous_service, window=dma_meter.block_window;
#if COMPUTE_M7
    if (admission_frame) {
        if (paired && dma_admission.limit && admission_frame>dma_admission.warm+2*dma.mode->frames) {
            // A fixed EQ reserve can make a shorter window fail at a
            // lower raw ratio. Keep a failing pair as the witness.
            if (window && service &&
                (service>window || service+dma_admission.reserve>window*dma_admission.limit/100)) {
                if (!dma_admission.excursions) dma_admission.interval=0;
                if (dma_admission.excursions<2) ++dma_admission.excursions;
            } else if (dma_admission.excursions) return;
            worst_pair(&dma_admission.peak,&dma_admission.interval,service,window);
        }
        return;
    }
#endif
    if (!observing || adaptive_busy || (!paired && !fault)) return;
    if ((paired && service>window) || (fault && ticks>=dma.mode->period_ticks)) ++runtime_deadline_misses;
    // Parameter churn can suppress attribution, never deadline protection.
    int attributable=!budget_changed;
#if COMPUTE_M7
    // Exclude the tuner overlay from musical workload estimates. Actual
    // driver faults still go through the ordinary recovery path.
    if (tuning && !fault) return;
#endif
    unsigned bit = 1u << active_mode;
    if (!window || window > dma.mode->period_ticks) window = dma.mode->period_ticks;
    // Recovery compares with the nominal period. Charge the completed
    // callback now, not a previous service from before a key change.
    if (paired && dma_recovery.pending && ticks>dma_recovery.peak) dma_recovery.peak=ticks;
#if COMPUTE_M7 && COMPUTE_WET
    // A one-block re-entry spike is not a steady-state veto. Remember it
    // only on a previously clean, same-DMA publication. Restarted epochs
    // reset clean[] before the first live callback.
    if (fault && ticks>=dma.mode->period_ticks && attributable && fixed_mode<0 &&
        latency_override==LATENCY_PRESET && (observing->last_good&bit) &&
        observing->clean[active_mode]==SHORT_PROVEN_BLOCKS &&
        observing->paired[active_mode]<SHORT_PROVEN_BLOCKS &&
        !(observing->key.services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)))
        observing->entry_late|=bit;
#endif
#if COMPUTE_M7
    // Age only complete live pairs for the current graph and epoch.
    // 32 clean blocks are an ownership check, not a DSP warm-up.
    if (fixed_mode<0 && dma_meter.live_frames<48000 && paired && attributable && service &&
        !fault && latency_override==LATENCY_PRESET && !observing->key.spill) {
        dma_meter.live_frames+=dma.mode->frames;
        if (dma_meter.live_frames>=48000) observing->warmed|=bit;
    }
#endif
    if (paired && attributable) {
#if COMPUTE_WET
        unsigned io = observing->key.services & (LOAD_IN|LOAD_OUT);
        if ((processed_load & io) == io && observing->paired[active_mode] < SHORT_PROVEN_BLOCKS)
            ++observing->paired[active_mode];
#endif
        // A newly attached USB direction can query admission before the next
        // edge. The current callback already has its nominal upper bound.
#if COMPUTE_WET
        if (io && ticks>observing->demand[active_mode])
            worst_pair(&observing->demand[active_mode],&observing->window[active_mode],ticks,dma.mode->period_ticks);
#endif
        if (service>observing->demand[active_mode] || window<observing->window[active_mode])
            worst_pair(&observing->demand[active_mode],&observing->window[active_mode],service,window);
    }
    if (attributable && observing->clean[active_mode] < SHORT_PROVEN_BLOCKS) {
        if (paired && !fault && service && service <= window * SHORT_RUNNING_PERCENT / 100) {
            if (++observing->clean[active_mode] == SHORT_PROVEN_BLOCKS) {
                dma_recovery.stable=modes[active_mode].frames;
#if COMPUTE_M7
                observing->last_good=bit;
                if (observing->provisional & bit) {
                    if (!((observing->faults|observing->budget|observing->probe_failed)&bit))
                        observing->qualified|=bit;
                    observing->provisional &= ~bit;
                }
#endif
                // A clean FIXED run can qualify an on-time short block
                // after a soft warning. Keep the worst pair for planning.
                if (fixed_mode==active_mode
#if COMPUTE_M7
                    && !(observing->probe_failed&bit) &&
                    (observing->demand[active_mode]<=observing->window[active_mode]*SHORT_RUNNING_PERCENT/100 ||
                     (trial_size(active_mode) && !(observing->faults&bit) &&
                      !(observing->key.services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) &&
                      observing->demand[active_mode]<observing->window[active_mode]))
#endif
                ) {
                    observing->faults &= ~bit;
                    observing->budget &= ~bit;
                }
            }
        } else observing->clean[active_mode] = 0;
    }
    unsigned limit = fixed_mode < 0 ? MINIMAL_DSP_LIMIT : dsp_limit;
    unsigned timed = paired ? service : ticks;
    // MINIMAL judges the live pair against the same running margin at
    // every size. More 16-frame slices buy little for per-sample work.
    // SAFE retains its old short/long distinction. Pins keep their limits.
    if (fixed_mode<0 && !(observing->key.services & (LOAD_IN|LOAD_OUT)) &&
        (trial_size(active_mode)
#if COMPUTE_M7
         || (latency_override==LATENCY_PRESET && !(observing->key.services&LOAD_REAMP))
#endif
        )) limit=SHORT_RUNNING_PERCENT;
#if COMPUTE_M7
    // At 32+ the same 16-frame DSP slices repeat. Three on-time peaks
    // can trigger another cold restart without buying CPU time. In
    // unpinned MINIMAL, confirm pressure on the next 32 complete pairs
    // once the cold 32-frame guard in adaptive_strike allows it.
    // A real deadline or driver fault takes the original path immediately.
    if (dma_meter.confirm) {
        if (fault || !attributable || !paired || !service || timed>=window ||
            fixed_mode>=0 || limit!=SHORT_RUNNING_PERCENT || adaptive_pending) {
            dma_meter.confirm=0;
        } else {
            // Charge the actual pair's missing slack against the period.
            dma_meter.confirm_ticks+=dma.mode->period_ticks-(window-timed);
            if (--dma_meter.confirm) return;
            unsigned total=dma.mode->period_ticks*SHORT_PROVEN_BLOCKS;
            unsigned budget=total*SHORT_RUNNING_PERCENT/100;
            // Only the once-per-bank allowance (20 us in the forecast)
            // is amortized in this model. Doubling saves half the allowance.
            if (dma_meter.confirm_ticks>budget && active_mode!=DMA48_128 &&
                dma_meter.confirm_ticks<=budget+10*FM1_TICKS_PER_US*SHORT_PROVEN_BLOCKS)
                adaptive_strike(0,1,timed,window,1);
            else strikes=clean_blocks=0;
            return;
        }
    }
#endif
    // Short-circuit an overdue IRQ before multiplying ticks. The window
    // is bounded by the hardware period, and all runtime limits are <= 100.
    if (fault || timed > window || timed * 100 > window * limit) {
        adaptive_strike(fault,attributable,timed,window,0);
    } else if (strikes && ++clean_blocks >= 32) {
        strikes = clean_blocks = 0;
        adaptive_pending &= DMA_FAULT_PENDING;
        if (dma_recovery.pending) {
            dma_recovery.since=fm1_ticks();
            dma_recovery.peak=0;
        }
    }
}

static void adaptive_status(const DmaDecision *d)
{
    adaptive_reason = d->reason;
    adaptive_headroom = d->headroom;
    adaptive_warning = d->warning;
    ++adaptive_revision;
}


#if COMPUTE_M7
static unsigned probe_route(const FxSetup *next,const EffectRoute *route,DmaDecision *decision,
                            GraphTiming *history,unsigned limit,FxInstance *cab,unsigned resident,int ascending);

static int dma_can_probe(const DmaDecision *d,unsigned services)
{
    return !d->hard_refusal && d->probe_modes && !tuning && !(services&(LOAD_IN|LOAD_OUT|LOAD_REAMP));
}

// Only a single-slot return to the same measured route can use this.
// A 16-frame callback with less than the existing 20 us IRQ allowance
// plus one 3 us dispatch can miss on its very first activation. The dry
// graph must be settled. The caller checks both histories and vetoes.
static int entry_pressure(const FxSetup *next,const GraphTiming *r,int mode,unsigned services)
{
    unsigned added=next->enabled & ~fx_live.enabled;
    if (!added || (added & (added-1)) || (fx_live.enabled & ~next->enabled) ||
        !observing || budget_changed || sync_tails.ringing || observing->key.services!=services ||
        observing->paired[mode]!=SHORT_PROVEN_BLOCKS || !observing->window[mode]) return 0;
    if (trial_size(mode))
        return mode==DMA48_16 && r->demand[mode]<r->window[mode] &&
               r->window[mode]-r->demand[mode]<(20+3)*FM1_TICKS_PER_US;
    if (r->demand[mode]<=r->window[mode]*SHORT_RUNNING_PERCENT/100) return 0;
    // At the last doubling a cold restart interrupts playback. Once a
    // whole second of this exact route has played at 64, prefer its
    // actual on-time peak to the sum of disjoint dry and slot peaks.
    // The caller independently checks recorded re-entry deadline misses.
    if (mode==DMA48_64 && (r->warmed&(1u<<mode)) && r->demand[mode]<r->window[mode])
        return 0;
    const FxInstance *inst=next->slot[__builtin_ctz(added)];
    unsigned cost=fx_budget_cost(inst,modes[mode].frames);
    if (!cost || inst->budget_key!=fx_budget_key(inst)) return 0;
    if (clock_domain==396) cost=(cost*10+10)/11;
    return observing->demand[mode]+cost>observing->window[mode]*SHORT_RUNNING_PERCENT/100;
}

static int live_peak_trial(const GraphTiming *r,int mode)
{
    unsigned bit=1u<<mode;
    // Bound a speculative restart by measured load, even if recovery has
    // not yet accumulated enough strikes to record a veto.
    return r && (r->last_good & r->qualified & bit) && r->clean[mode]==SHORT_PROVEN_BLOCKS &&
        r->paired[mode]==SHORT_PROVEN_BLOCKS && r->window[mode] &&
        r->demand[mode]>r->window[mode]*SHORT_RUNNING_PERCENT/100 &&
        r->demand[mode]<=r->window[mode]*SHORT_TRIAL_PERCENT/100 &&
        !((r->budget|r->faults|r->probe_failed)&bit) && !r->retry;
}
#endif

#if COMPUTE_M7
static void dma_minimum_settle(void);

// Only an on-time budget warning may use the parked resize. Recheck
// after the drain: a driver fault can arrive while foreground is planning.
static __attribute__((section(".xip_cold"))) inline int dma_clean_pressure(int mode)
{
    unsigned bit=1u<<mode;
    return !hard_strike && !(adaptive_pending&DMA_FAULT_PENDING) && !budget_changed &&
        observing && !((observing->faults|observing->probe_failed)&bit) &&
        stats[mode].faults==dma_meter.fault_base && dma_meter.have_peak &&
        dma_meter.peak<modes[mode].period_ticks && dma_meter.have_gap && dma_meter.gap;
}
#endif
#if COMPUTE_M7
// Enter and return with IRQs masked. Let ALNK finish the old pair before
// spending the publication time. A split RX/TX interrupt is not a boundary.
// Never clear hardware pending bits or synthesize an acknowledgement here.
static __attribute__((noinline,section(".xip_cold"))) int await_edit_boundary(void)
{
    const volatile AudioStats *s=dma.stats;
    unsigned start=fm1_ticks(), limit=3*dma.mode->period_ticks;
    unsigned prior=s->transfers;
    for (;;) {
        fm1_irq_on();
        while (s->transfers==prior && fm1_ticks()-start<limit) {}
        fm1_irq_off();
        if (fm1_ticks()-start>=limit) return 0;
        prior=s->transfers;
        if (dma.pending[RX] || dma.pending[TX]) continue;
#if COMPUTE_FAST_ALNK
        // A higher-priority service may have delayed foreground after
        // the callback. CON2 has the two unacknowledged channel bits.
        if (alnk_pair_pending()) continue;
#endif
        return 1;
    }
}
#endif

// Route storage and all referenced instances are prepared before publication.

static __attribute__((minsize)) unsigned commit_latency_floor(const FxSetup *next, const EffectRoute *route, int fixed, unsigned limit, int transition, unsigned additional_floor)
{

    unsigned services = requested_services();
#if COMPUTE_FAST_ALNK
    int budget_step=transition==DMA_BUDGET_STEP;
    if (budget_step) transition=DMA_PRESSURE;
#endif
    int hold_dma = transition == DMA_HOLD;
    if (hold_dma && active_mode < 0) {
        fm1_irq_on();
        adaptive_notice("Audio stopped");
        return FX_MODE;
    }
    int pressure = transition == DMA_PRESSURE;
#if COMPUTE_M7
    int edit=transition==DMA_USER_ENABLE || transition==DMA_TOGGLE || hold_dma;
    int origin_edit=transition;
    int released=edit && (fx_live.enabled & ~next->enabled);
    int enabling=edit && (next->enabled & ~fx_live.enabled);
    int user_enable=resident_enable(next,transition);
#endif
    unsigned floor = 0;
    if (fixed<0 && active_mode>=0 && transition!=DMA_EDIT && transition!=DMA_RECHECK && transition!=DMA_RECOVER)
        floor=modes[active_mode].frames+pressure;
#if COMPUTE_M7
    if (pressure && active_mode<0 && resume_mode>=0) {
        if (services&(LOAD_IN|LOAD_OUT)) return FX_MODE;
        floor=modes[resume_mode].frames+1;
    }
#endif
#if COMPUTE_WET
    uint32_t ringing=sync_tails.ringing;
    FxInstance *owner=wet.owner;
#endif
    if (floor<additional_floor) floor=additional_floor;
    DmaDecision d;
    int keep_current=fixed<0;
#if COMPUTE_M7
    // A bypass-only scene or the intermediate retirement of a replacement
    // releases work. The replacement itself still goes through admission.
    if (fixed==active_mode && ((hold_dma && next->retire) ||
        (next->parallel==fx_live.parallel && !memcmp(next->slot,fx_live.slot,sizeof fx_live.slot))))
        keep_current=1;
#endif
    if (keep_current && active_mode>=0 && services==adaptive_services && (transition==DMA_HOLD || transition==DMA_TOGGLE) &&
        !additional_floor && !(next->enabled & ~fx_live.enabled)
#if COMPUTE_M7
        && modes[active_mode].frames>=dma_minimum(next,services).frames
        && modes[active_mode].frames>=modes[minimal_floor_mode()].frames
#endif
        ) {
        // Only bypass bits were cleared. Publish spillover and change the
        // timing identity without running admission or touching the driver.
        d=(DmaDecision){.key=graph_key(next,services), .mode=active_mode, .reason="Scene / DMA held"};
    } else {
        d=plan_graph_for(next,services,hold_dma && fixed>=0 ? active_mode : fixed,
                         limit,floor,transition);
        if (transition==DMA_USER_ENABLE) transition=DMA_TOGGLE;
    }
#if COMPUTE_M7
    // An optional return cannot buy a larger period or trigger a trial.
    if (recall_optional && (d.mode<0 || modes[d.mode].frames!=recall_optional ||
        d.over_period || d.warning || d.headroom<100-(fixed<0 ? MINIMAL_DSP_LIMIT : limit)))
        return FX_MODE;
#endif
    if (hold_dma && fixed>=0 && d.mode>=0 && !d.warning) d.reason="Scene / DMA held";
    // No publication below can allocate a different record while this
    // foreground transaction is in progress. Probes can change the decision.
    GraphTiming *record=d.mode>=0 ? timing_for(&d.key) : NULL;
    EffectRoute old_route=guitar_route;
    int reordered=memcmp(next->slot,fx_live.slot,sizeof fx_live.slot)!=0;
#if COMPUTE_WET
    SyncChange sync=sync_change(next);
    WetChange effect=wet_change(next);
#endif
#if COMPUTE_M7
    midi_graph_init();
    FxInstance *cab=NULL, *nam=nam_requested(next);
    // A tail can only leave ringing during preparation. Read it before
    // checking reset tags so a concurrent retirement cannot be missed.
    unsigned scrub=sync.active & sync_tails.ringing;
    __asm__ volatile("" ::: "memory");
    unsigned resident=0, listeners=0, updates=0, candidates=0, contacts=0;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *inst=next->slot[i];
        FxInstance *old=fx_live.slot[i];
        if (old && (old->contacts&1) && (old!=inst || (next->enabled & (1u<<i))))
            contacts|=1u<<i;
        if (!inst) continue;
        unsigned active=next->enabled&(1u<<i);
        if (fx_exchange(inst->image)) {
            candidates |= active;
        } else if (split_effect(inst)) {
            resident|=split_residency(inst);
            if (active) cab=inst;
        }
        if (active && inst->value[LLFX_RESET]==SYNC_SCRUB) scrub=1;
        if (active && inst->midi_flags) listeners|=1u<<(inst-fx_instances);
        if (inst->value[LLFX_BPM]!=master_bpm || (!active && inst->value[LLFX_FOOT_HELD]))
            updates|=1u<<i;
    }
#endif
    // A successful probe starts the new DMA before returning.
    int previous=active_mode;
    int probed=0;
#if DMA_EVIDENCE
    unsigned request=dma_frames(fixed>=0 ? fixed : d.mode);
    unsigned cold_faults=0;
    DmaSource source=dma_source();
    int origin=previous<0 ? parked_mode : previous;
#endif
#if COMPUTE_M7
    // The current period prevents speculative downshifts during edits.
    // A failed synchronous edit can still qualify a smaller period while
    // muted, even when every size above the temporary floor has a veto.
    // Re-plan with all actual restrictions and never take a direct start.
    // A parked synchronous recall has no live period to preserve. Qualify
    // in increasing order and stop after the first validated pair of banks.
    int old_wet=!!(recall_probing && previous<0 ? wet_retained(next) : wet.owner);
    int ascending=previous<0 && fixed<0 && !cab && !candidates && !old_wet &&
        !wet_requested(next) && !sync_tail_plan(next);
    // Re-enabling an exact, previously played graph can expose a peak
    // above the live margin. A sweep down to smaller blocks cannot give
    // this running graph more time. Use the existing pressure path for
    // one larger epoch, with muted startup, rollback and normal recovery.
    if (user_enable && enabling && previous>=0 && fixed<0 && latency_override==LATENCY_PRESET &&
        (d.mode<0 || d.mode==previous) && dma_can_probe(&d,services) && !reordered && !d.key.split &&
        !nam && !nam_lane.owner && !spl.long_on && !spl.running && !cab && !candidates &&
        !wet.owner && !wet_requested(next) && !sync_tail_plan(next)) {
        GraphTiming *r=find_timing(&d.key);
        unsigned bit=1u<<previous;
        int spike=d.mode==previous && r && (r->last_good&bit) &&
            r->clean[previous]==SHORT_PROVEN_BLOCKS && r->paired[previous]==SHORT_PROVEN_BLOCKS &&
            r->window[previous] && r->demand[previous]>r->window[previous]*MINIMAL_DSP_LIMIT/100 &&
            !((r->budget|r->faults|r->probe_failed)&bit) && !r->retry &&
            ((r->entry_late&bit) || entry_pressure(next,r,previous,services));
        if ((spike || (d.mode<0 && live_peak_trial(r,previous))) && self_contained_slots(next,d.key.enabled)) {
            unsigned larger=modes[previous].frames+1;
            DmaDecision up=plan_graph_for(next,services,fixed,limit,larger,DMA_PRESSURE);
            if (up.mode>=0 && (!spike || modes[up.mode].frames==2*modes[previous].frames) &&
                !memcmp(&up.key,&r->key,sizeof up.key) &&
                !((r->budget|r->faults|r->probe_failed)&(1u<<up.mode)) &&
                (!r->window[up.mode] || r->demand[up.mode]<=r->window[up.mode]*SHORT_RUNNING_PERCENT/100)) {
                d=up;
                record=r;
                floor=larger;
            }
        }
    }
    int synchronous=(enabling || transition==DMA_TOPOLOGY) && previous>=0 && fixed<0 &&
        latency_override==LATENCY_PRESET && !d.key.split && !nam && !nam_lane.owner &&
        !cab && !candidates && !spl.long_on && !spl.running && !wet.owner &&
        !wet_requested(next) && dma_can_probe(&d,services) && self_contained_slots(next,d.key.enabled);
    int live_edit=synchronous && enabling && !reordered && !sync_tail_plan(next);
    GraphTiming *target=live_edit ? find_timing(&d.key) : NULL;
    int fresh=live_edit && (!target || (d.probe_modes & ~(target->faults|target->budget|target->probe_failed)));
    if (d.mode<0 && !d.hard_refusal && (transition==DMA_TOPOLOGY || enabling) && fixed<0 && floor>8 &&
        !(services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) && !tuning && !nam && !cab &&
        !candidates && !wet.owner && !wet_requested(next) && !sync_tail_plan(next)) {
        // Removing the temporary floor must not bypass MIDI retry throttling.
        DmaDecision trial=plan_graph_for(next,services,fixed,limit,additional_floor,origin_edit);
        if (trial.probe_modes & ~d.probe_modes) {
            // Prefer a clean exact return, otherwise try the current
            // period or larger first. Keep smaller legal sizes available
            // for muted fallback, even when the running period is fresh.
            if (fresh && !trial.preferred) {
                unsigned excluded=target ? target->faults|target->budget|target->probe_failed : 0;
                unsigned prior=target ? target->last_good & trial.probe_modes & ~excluded : 0;
                trial.preferred=prior ? prior : d.probe_modes & ~excluded;
            }
            d=trial;
            d.mode=-1;
            ascending=1;
        }
    }
    // A provisional short candidate can exceed a whole period. For a
    // synchronous MINIMAL recall or structural edit, qualify it while muted
    // before publication. A ringing synchronous tail is included in
    // probe_with_storage and restored on failure. Keep the full trial
    // for an over-period MINIMAL route while the tail is active.
    if (d.mode>=0 && fixed<0 && trial_size(d.mode) && d.over_period &&
        (transition==DMA_EDIT || transition==DMA_TOPOLOGY || enabling) &&
        !cab && !candidates && !nam && !nam_lane.owner && !spl.long_on && !spl.running &&
        !old_wet && !wet_requested(next) && dma_can_probe(&d,services) &&
        (!sync_tail_plan(next) || (latency_override==LATENCY_PRESET && (synchronous || recall_probing)))) {
        // Start at the provisional size. Smaller sizes already failed the
        // planner, including the 120% allowance. No new persistent floor.
        if (d.mode==DMA48_16) {
            // Both short forecasts exceeded a whole period. A few
            // synthetic pairs can miss delayed voice activation. Prefer
            // testing the next size first, without banning the shorter one.
            d.deferred=!!(d.probe_modes&(1u<<DMA48_8));
            d.probe_modes &= ~(1u<<DMA48_8);
        }
        d.mode=-1;
        ascending=1;
    }
    if (d.mode<0 && transition<=DMA_TOPOLOGY && dma_can_probe(&d,services)) {
        // probe_route rechecks USB under exclusion before staging.
        dma_recovery.requested=0;
        record=timing_for(&d.key);
        // A history-only retry starts at the shortest allowed period and
        // stops at the first successful measurement AND bank validation.
        if (fixed<0 && !(d.probe_modes & ~(record->faults|record->budget))) ascending=1;
        // A parked recall of an identical key can reuse a negative trial
        // when there is a previously qualified alternative. Still test that
        // alternative again. Live reevaluation remains available.
        if (previous<0 && fixed<0 && ascending && record->probe_failed &&
            (d.probe_modes & record->qualified & ~record->probe_failed)) {
            d.probe_modes &= ~record->probe_failed;
            // Do not jump below a rejected 16 into an unqualified 8 that
            // also failed the planner. A qualified 8 is independent.
            if ((record->probe_failed&(1u<<DMA48_16)) && !(record->qualified&(1u<<DMA48_8)))
                d.probe_modes &= ~(1u<<DMA48_8);
        }
        // Avoid retesting shorter periods underneath a running edit.
        // Stop at the first viable candidate and validate the real banks.
        d.quick_edit=live_edit;
        // A stress waveform can excite a different workload from the
        // incoming signal. For a single synchronous enable on a settled
        // source, measure the real input in the muted transaction. Retain
        // synthetic short-block checks, full retries and live protection.
        if (live_edit && user_enable && observing && !adaptive_pending && !budget_changed &&
            services==observing->key.services && observing->paired[previous]==SHORT_PROVEN_BLOCKS &&
            !(fx_live.enabled & ~next->enabled) &&
            __builtin_popcount(next->enabled ^ fx_live.enabled)==1) {
            unsigned bit=1u<<previous;
            d.input_modes=d.probe_modes & ~((1u<<DMA48_8)|(1u<<DMA48_16));
            if (!d.preferred && (d.input_modes & bit)) d.preferred=bit;
        }
        // Tails and structural edits need the complete measurement. The
        // admitted live limit applies only when their work was rendered,
        // with state rollback and all driver guards intact.
        d.full_live=synchronous;
        if (synchronous) ascending=1;
        d.quick_recall=ascending && recall_probing && transition==DMA_EDIT && fixed<0 &&
            latency_override==LATENCY_PRESET && !d.key.split && !candidates && !sync_tail_plan(next) &&
            self_contained_slots(next,d.key.enabled);
        // With the full timing record evicted, a reload of the same
        // instances can still have hot DSP state. Check the real input
        // with rollback. Cold boot and replaced instances keep the stress
        // waveform. A previous fault still requires a full recheck.
        if (d.quick_recall && previous<0 && parked_mode>=0 && !reordered && !sync_tails.ringing &&
            !nam && !nam_lane.owner && !spl.running && !spl.long_on && !cab && !old_wet &&
            !wet_requested(next) && observing && services==observing->key.services &&
            observing->paired[parked_mode]==SHORT_PROVEN_BLOCKS)
            d.input_modes=d.probe_modes & ~((1u<<DMA48_8)|(1u<<DMA48_16));
        d.deferred=d.deferred && d.quick_recall && !d.preferred && (d.probe_modes&(1u<<DMA48_32)) &&
            !record->window[DMA48_16] && !((record->budget|record->faults|record->probe_failed)&(1u<<DMA48_32));
        if (d.deferred) d.preferred=1u<<DMA48_32;
        unsigned rc=probe_route(next,route,&d,record,fixed>=0 ? limit : 100,cab,resident,ascending);
        if (rc) {
#if DMA_EVIDENCE
            dma_record(&d.event,&d.key,transition,origin,request,-1,floor,
                       d.probe_modes,d.event.trial,0,source);
            dma_last()->status=rc;
            dma_last()->rollback=d.rollback;
#endif
            return rc;
        }
        probed=1; // probe_route returns with IRQs excluded on success
    }
#endif
    if (!probed) {
#if COMPUTE_WET
        // EP0 has already admitted and enabled these interfaces on this DMA.
        // Prepare the timing entry now, but verify the endpoints under lock.
        unsigned io=services & (LOAD_IN | LOAD_OUT);
        int admitted=transition==DMA_SERVICES && d.mode<0 && !d.hard_refusal &&
            active_mode>=0 && io && services!=adaptive_services &&
            ((services^adaptive_services)&(LOAD_IN|LOAD_OUT)) &&
            !((services^adaptive_services)&~(LOAD_IN|LOAD_OUT|LOAD_USB_ROUTES));
        if (admitted) record=timing_for(&d.key);
#endif
        fm1_irq_off();
        if (transition==DMA_RECHECK || transition==DMA_RECOVER) {
            int smaller=d.mode>=0 && modes[d.mode].frames<modes[active_mode].frames;
            // An IRQ can invalidate the decision while the planner runs.
            // Consume a one-shot check only after this last validation.
            if (adaptive_pending || strikes || budget_changed || tuning || adaptive_busy ||
                services!=adaptive_services || services!=requested_services() ||
                (services&(LOAD_IN|LOAD_OUT))) goto unchanged;
#if COMPUTE_M7
            // A note may have arrived while the planner was running.
            if (smaller && dma_wait_for_pause()) goto unchanged;
#endif
            if (!smaller) {
                if (transition==DMA_RECHECK) topology_check_pending=0;
                goto unchanged;
            }
        } else if (services!=requested_services()) goto services_changed;
#if COMPUTE_WET
        if (admitted && (m3_load() & io)==io) {
            d.mode=active_mode;
            d.warning=1;
            d.reason=peak_warning;
        }
#endif
        if (d.mode<0) {
            fm1_irq_on();
            dma_recovery.requested=0;
            adaptive_notice(d.reason);
#if DMA_EVIDENCE
            dma_record(&d.event,&d.key,transition,origin,request,-1,floor,d.probe_modes,0,0,source);
            dma_last()->status=FX_MODE;
#endif
            return FX_MODE;
        }
    }
#if COMPUTE_M7
    // A worker can publish an old bank while admission is planning.
    if (FX_SPL2 && !probed && active_mode>=0 && modes[d.mode].frames<modes[active_mode].frames) {
        DmaMinimum transient={8,NULL};
        dma_min_worker(&transient);
        if (modes[d.mode].frames<transient.frames) {
            if (transition==DMA_RECHECK || transition==DMA_RECOVER) goto unchanged;
            fm1_irq_on();
            adaptive_notice("LLFX minimum DMA");
            return FX_MODE;
        }
    }
#endif
    if (transition==DMA_RECHECK) topology_check_pending=0;
    dma_recovery.requested=modes[d.mode].frames;
    const char *failure = "DMA switch failed";
    int restart = probed || previous != d.mode;
    int startup_pressure=0;
#if COMPUTE_M7
    if (!restart && next!=&fx_live && scrub) {
        sync_prepare(next);
        if (services!=requested_services()) goto services_changed;
    }
    if (!restart && edit && !reordered && next->enabled!=fx_live.enabled && trial_size(previous)) {
        // A tail can fall silent during the wait and acquire SYNC_SCRUB.
        // Scrub only those just retired and acquire a fresh boundary.
        for (;;) {
            unsigned rejoining=sync.active & sync_tails.ringing;
            if (!await_edit_boundary()) {
                fm1_irq_on();
                adaptive_notice("DMA pair timeout");
#if DMA_EVIDENCE
                dma_record(&d.event,&d.key,transition,origin,request,-1,floor,d.probe_modes,0,0,source);
                dma_last()->status=FX_AUDIO_BUSY;
#endif
                return FX_AUDIO_BUSY;
            }
            if (services!=requested_services()) goto services_changed;
            if (!(rejoining & ~sync_tails.ringing)) break;
            sync_prepare(next);
        }
    }
#endif
    unsigned old_services = adaptive_services;
    if (restart && !probed) {
        store_audio_restarted = 0;
        staged_graph = next;
        adaptive_busy = 1;
        fm1_irq_on();
        // Under sustained MINIMAL pressure the old DMA may miss every
        // deadline, including the silent drain. The driver is now stopped
        // and hardware muted. Try the admitted larger size directly instead
        // of reopening the overloaded stream. Still validate both new banks.
#if COMPUTE_FAST_ALNK
        if (previous>=0 && ac_arm && alnk_wide && ac_eligible() &&
            (!pressure || (budget_step && dma_clean_pressure(previous))) &&
            !((old_services|services)&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) && amp_state==AMP_READY) {
            unsigned faults=stats[previous].faults;
            if (park_audio(0,pressure ? PARK_PRESSURE : 0)!=previous || stats[previous].faults!=faults) {
                if (!ac_failed) ac_fail(AC_DRAIN);
                stop_audio();
                if (!pressure) goto rollback;
            } else if (pressure && !dma_clean_pressure(previous)) stop_audio();
        } else
#endif
        if (previous >= 0 && !drain_and_stop() && (!pressure || fixed>=0)) goto rollback;
        fm1_irq_off();
#if COMPUTE_M7
        sync_prepare(next);
        if (recall_probing) {
            sync_publish(next,&sync);
            wet_publish(next,&effect);
            ringing=sync_tails.ringing;
            owner=wet.owner;
        }
#endif
    }

#if COMPUTE_M7
    if (!restart && route->align8 && guitar_route.align8 && route->align8!=guitar_route.align8 &&
        route->delay_b==guitar_route.delay_b && !reordered)
        memcpy(route->align8,guitar_route.align8,sizeof fx_routes.history[0]);
    struct EffectGains previous_gain=guitar_route.position;
    int ramp=guitar_route.scratch && route->scratch && !restart;
#endif
    guitar_route = *route;
#if COMPUTE_M7
    fx_alignment(&guitar_route);
    if (ramp) guitar_route.position=previous_gain;
#endif
    adaptive_services = services;
    if (restart && !probed) {
        // The first muted blocks also exercise the new DSP. If the driver
        // detects an ownership/deadline fault, exclude that size for this
        // graph and try the next eligible size. Other open failures roll back.
        while (d.mode >= 0) {
            AudioStats *s = &stats[d.mode];
            unsigned before, invalid=invalid_banks(s);
#if COMPUTE_M7
            unsigned jobs=nam_lane.jobs;
#endif
            fm1_irq_on();
            int started=start_banks(d.mode,services&(LOAD_IN|LOAD_OUT) ? OPEN_ONCE : OPEN_TRIAL,&before);
#if COMPUTE_M7
            if (nam && !(services&LOAD_REAMP) && (!worker_online() || nam_lane.failed ||
                (started && nam_lane.jobs==jobs))) {
                if (started) stop_audio();
                failure=nam_lane.failed ? nam_lane.failed : "NAM worker failed";
                goto rollback;
            }
#endif
            if (started) {
                // Startup includes first-use setup and muted serializer drain.
                // Bank/address/deadline checks already passed in open_audio.
                // Never charge these one-time samples to the warmed graph.
                fm1_irq_off();
                break;
            } else {
                if (s->faults == before || transition==DMA_RECHECK || transition==DMA_RECOVER ||
                    invalid_banks(s)!=invalid) {
#if COMPUTE_M7
                    if (invalid_banks(s)!=invalid) {
                        record->faults |= 1u<<d.mode;
                        recall_optional=0; // invalid hardware bank never retries as a tail miss
                    }
#endif
                    failure = audio_stop_reason;
                    goto rollback;
                }
                record->clean[d.mode] = 0;
                record->faults |= 1u << d.mode;
#if COMPUTE_M7
                if (recall_optional) { failure=audio_stop_reason; goto rollback; }
#endif
                if (fixed >= 0) {
                    failure = "DMA faults";
                    goto rollback;
                }
#if DMA_EVIDENCE
                cold_faults|=1u<<d.mode;
#endif
                startup_pressure=1;
                d = plan_graph_for(next, services, fixed, limit, floor, DMA_PRESSURE);
                record=timing_for(&d.key);
            }
            fm1_irq_off();
        }
        if (d.mode < 0) {
            failure = d.reason;
            fm1_irq_on();
            goto rollback;
        }
    }

#if COMPUTE_WET
    if (restart || next != &fx_live || ((old_services ^ services) & ~(LOAD_IN | LOAD_OUT))) {
        usb_baseline = 0;
        record->paired[d.mode] = 0;
    } else if (record != observing) {
        if (observing && observing->paired[d.mode] == SHORT_PROVEN_BLOCKS)
            usb_baseline = observing;
        if (usb_baseline == record) usb_baseline = 0;
        record->paired[d.mode] = 0;
    }
#endif
    // The muted bank validation belongs to startup. The next live IRQ
    // must not pair with the last muted callback.
    if (restart || record!=observing) {
#if COMPUTE_M7
        dma_quiet_frames=-1;
#endif
        memset(&dma_meter,0,sizeof dma_meter);
        dma_meter.fault_base=dma.stats->faults;
    }
    // A same-route publication is not a new DMA epoch. Do not lose an
    // interrupt that happened during foreground planning.
    if (restart || record!=observing || fixed!=fixed_mode) {
        strikes = clean_blocks = adaptive_pending = 0;
#if COMPUTE_M7
        dma_meter.confirm=0;
#endif
    }
    if (dma_recovery.pending && (restart || record!=observing)) {
        // A peak in raw ticks belongs to one graph and one DMA period.
        dma_recovery.peak=0;
        dma_recovery.since=fm1_ticks();
    }
    if (record!=observing || fixed>=0) dma_recovery.backoff=dma_recovery.retry_from=0;
    observing = record;
#if COMPUTE_M7
    // A pressure promotion has validated real banks, but has no trial
    // result. Let the existing 32 clean live pairs qualify that epoch.
    // Failed trials, old vetoes and a changed key remain binding.
    if (!probed) record->provisional=pressure && restart && previous>=0 &&
        !startup_pressure && fixed<0 && latency_override==LATENCY_PRESET &&
        !(services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) && !d.key.spill &&
        !trial_size(d.mode) ? 1u<<d.mode : 0;
#endif
    if (d.reason==peak_warning) record->clean[d.mode]=0;
#if COMPUTE_WET
    // Preserve invalidation if ALNK retired a tail after graph_key().
    // Parameter changes made before planning are already in the new key.
    budget_changed=ringing!=sync_tails.ringing || owner!=wet.owner;
#else
    budget_changed=0;
#endif
#if COMPUTE_WET
#if COMPUTE_M7
    if (!recall_probing || !restart)
#endif
    {
        if (sync.leaving || sync_tails.ringing) sync_publish(next,&sync);
        if (effect.inst || wet.owner) wet_publish(next,&effect);
    }
#if COMPUTE_M7
    if (nam_lane.owner!=nam) nam_detach();
    if (FX_SPL2 && (candidates || spl.candidates)) {
        // Revoke the old loan before any descriptor can leave the graph.
        for (unsigned bits=spl.candidates; bits; bits&=bits-1) {
            unsigned i=__builtin_ctz(bits);
            FxInstance *old=fx_live.slot[i];
            if (restart || ((services^old_services)&LOAD_REAMP) || !(candidates&(1u<<i)) || next->slot[i]!=old)
                old->value[LLFX_RESET]=1;
            else if (!cab && old==spl.owner && !nam) cab=old;
        }
        spl.candidates=candidates;
    }
    if (resident && nam) resident|=SPL_NAM;
    if (resident || spl.resident || spl.owner || restart || ((services^old_services)&LOAD_REAMP))
        split_commit(cab,resident,restart || ((services^old_services)&LOAD_REAMP));
#endif
#endif
#if COMPUTE_M7
    if (restart) scene_arm=scene_left=0;
    else if (!(services & LOAD_REAMP) && (next->enabled!=fx_live.enabled || transition==DMA_TOPOLOGY)) scene_arm=1;
    if (reordered || next->enabled!=fx_live.enabled) {
        ++fx_foot_epoch;
        for (;contacts;contacts&=contacts-1)
            fx_contact(fx_live.slot[__builtin_ctz(contacts)],1,0,0);
    }
    for (;updates;updates&=updates-1) {
        unsigned i=__builtin_ctz(updates);
        next->slot[i]->value[LLFX_BPM]=master_bpm;
        if (!(next->enabled&(1u<<i))) fx_contact(next->slot[i],7,0,1);
    }
    if (listeners || midi_listeners)
        midi_graph_commit(next,restart || ((services^old_services)&LOAD_REAMP),listeners,
                          reordered || next->enabled!=fx_live.enabled);
#endif
    if (reordered || next->parallel || fx_live.parallel) fx_live = *next;
    else {
        fx_live.enabled=next->enabled;
        fx_live.parallel=next->parallel;
    }
#if COMPUTE_WET
    fx_live.retire=0;
#endif
    fixed_mode = fixed;
    dsp_limit = limit;
    last_stream_mode = d.mode;
    if (restart) {
        resume_mode = -1;
        store_audio_restarted = 1;
    }
    if (fixed>=0 || transition==DMA_EDIT) dma_recovery.pending=dma_recovery.backoff=0;
#if COMPUTE_M7
    // A parked recall has previous==-1. Its direct choice may still be
    // constrained by live pressure on a previous visit to this exact key.
    // Releasing the last USB pin also needs a check without a DMA restart.
    unsigned smaller=0;
    for (unsigned j=1;j<=5 && latency_modes[j]!=d.mode;++j) smaller|=1u<<latency_modes[j];
    if (fixed<0 && modes[d.mode].frames>modes[minimal_floor_mode()].frames &&
        !(services&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) &&
        (released ||
         (transition==DMA_EDIT && previous<0 &&
          ((d.deferred && d.mode==DMA48_32) || (record->warmed&(1u<<d.mode)) ||
           ((record->budget|record->faults) & d.probe_modes & smaller & ~record->probe_failed))) ||
         (transition==DMA_SERVICES && (old_services&(LOAD_IN|LOAD_OUT|LOAD_REAMP))))) {
        dma_recovery.pending=1;
        dma_recovery.since=fm1_ticks();
        dma_recovery.peak=dma_recovery.backoff=0;
    }
#endif
    if (restart) {
        record->clean[d.mode]=0;
        if (d.mode==DMA48_8) dma_recovery.pending=0;
        dma_recovery.requested=modes[d.mode].frames;
        dma_recovery.transition=startup_pressure ? "Start fault" : pressure ? "DSP pressure" : transition==DMA_RECOVER ? "Recovered" : d.reason;
        // A live edit admitted only at a larger size also needs a path
        // back down once the workload settles. Reuse normal hysteresis.
        int promoted=fixed<0 && previous>=0 && !(services&(LOAD_IN|LOAD_OUT)) &&
            (probed || transition==DMA_HOLD || transition==DMA_TOGGLE || transition==DMA_TOPOLOGY) &&
            modes[d.mode].frames>modes[previous].frames;
        if (startup_pressure || pressure || promoted) {
            if (dma_recovery.retry_from!=modes[d.mode].frames)
                dma_recovery.backoff=dma_recovery.retry_from=0;
            dma_recovery.pending=1;
            dma_recovery.since=fm1_ticks();
            dma_recovery.peak=0;
            dma_recovery.blocked="Settling";
        }
        // Clear only the veto on the epoch we actually started. Otherwise
        // a second overload here could be ignored forever.
        if (transition==DMA_RECOVER) {
            unsigned bit=1u<<d.mode;
            record->budget &= ~bit;
            record->faults &= ~bit;
#if COMPUTE_M7
            record->warmed &= ~bit;
            record->qualified &= ~bit;
            record->rechecked &= ~bit;
#endif
            record->window[d.mode]=record->demand[d.mode]=0;
            record->clean[d.mode]=0;
        }
    }
    staged_graph = 0;
    adaptive_busy = 0;
    adaptive_status(&d);
#if COMPUTE_FAST_ALNK
    // A real-bank trial can leave as little as 28 us of DMA8 headroom.
    // An edge pending across the atomic route publication must not have
    // to run the graph in the remaining fraction of that period. Permit
    // one checked, already silent pair while foreground finishes the edit.
    // This scope cannot call wait_silent or open another driver.
    StartPair publication;
    if (restart && d.mode==DMA48_8 && !admission_frame &&
        !master.gain && !master.remaining && !master.target &&
        dma.silent_banks==3 && startup_eligible(d.mode)) {
        publication.ready=START_PUBLISH;
        start_pair=&publication;
    }
#endif
    fm1_irq_on();

    // Foreground bookkeeping is not consumed by ALNK or TIMER5.
    retry_services=0;
    // Only changed slot contents/order get a topology recheck.
    if (transition==DMA_TOPOLOGY && fixed<0 && reordered) {
        topology_edited_at=fm1_ticks();
        topology_check_pending=1;
    } else if (fixed>=0 || transition==DMA_EDIT || pressure) topology_check_pending=0;
#if COMPUTE_M7
    if (FX_SPL2) {
        unsigned minimum=dma_minimum(&fx_live,services).frames;
        if (minimum<dma_recovery.llfx_minimum) dma_minimum_settle();
        dma_recovery.llfx_minimum=minimum;
    }
    // The edit floor may have hidden 8 from probe_modes. Check the
    // persistent LLFX floor after publication, outside the long lock.
    if (!dma_recovery.pending && (transition==DMA_EDIT || enabling || transition==DMA_TOPOLOGY) &&
        dma_recovery.llfx_minimum<=8 && revisit_short(record,d.mode,fixed)) {
        dma_recovery.peak=dma_recovery.backoff=0;
        dma_recovery.since=fm1_ticks();
        dma_recovery.pending=1;
    }
#endif
#if DMA_EVIDENCE
    if (restart || source.key!=dma_current_key() || transition==DMA_EDIT) {
        for (unsigned j=1;j<=5;++j) {
            unsigned mode=latency_modes[j];
            if (cold_faults&(1u<<mode)) d.event.row[j-1].reason=EV_COLD_FAULT;
            if (!probed && mode==d.mode) d.event.row[j-1].reason=EV_DIRECT;
        }
        dma_record(&d.event,&d.key,transition,origin,request,d.mode,floor,d.probe_modes,
                   probed ? PROBE_ACCEPTED : 0,startup_pressure,source);
    }
#endif
#if COMPUTE_FAST_ALNK
    // Same CPU as ALNK. No later callback may borrow foreground storage.
    if (start_pair==&publication) start_pair=0;
#endif
    return FX_OK;
unchanged:
    fm1_irq_on();
    return FX_OK;

services_changed:
    fm1_irq_on();
    adaptive_notice("USB routing changed");
    return FX_MODE;

rollback:
    // The driver is stopped and masked here. Restore the old graph before
    // its first callback. A failed rollback leaves the amp muted.
#if COMPUTE_M7
    if (nam_lane.owner!=nam_requested(&fx_live)) nam_detach();
#endif
    guitar_route = old_route;
#if COMPUTE_M7
    fx_alignment(&guitar_route);
#endif
    adaptive_services = old_services;
    staged_graph = 0;
    if (previous >= 0 && !store_resume_audio(previous)) failure = audio_stop_reason;
    adaptive_busy = 0;
    adaptive_notice(failure);
#if DMA_EVIDENCE
    dma_record(&d.event,&d.key,transition,origin,request,-1,floor,d.probe_modes,PROBE_START,0,source);
    dma_last()->status=FX_MODE;
    dma_last()->rollback=active_mode>=0 ? 1 : 5;
#endif
    return FX_MODE;
}

// The candidate setting becomes visible to USB and ALNK only on success.
static unsigned commit_latency(const FxSetup *next,const EffectRoute *route,int fixed,unsigned limit,int transition)
{
    return commit_latency_floor(next,route,fixed,limit,transition,0);
}

#if COMPUTE_M7
static void dma_minimum_settle(void)
{
    if (fixed_mode>=0 || active_mode<0) return;
    topology_edited_at=fm1_ticks();
    topology_check_pending=1;
    dma_recovery.pending=1;
    dma_recovery.since=topology_edited_at;
    dma_recovery.backoff=dma_recovery.retry_from=0;
}

static unsigned fx_admit_controls(FxInstance *inst,const uint8_t *port)
{
    if (!FX_SPL2 || !fx_dma_record(inst->image)) return FX_OK;
    unsigned required=fx_dma_count(inst->image,port);
    unsigned old=fx_dma_count(inst->image,inst->value);
    unsigned live=sync_tails.ringing&(1u<<(inst-fx_instances));
    for (unsigned bits=fx_live.enabled;bits && !live;bits&=bits-1)
        live=fx_live.slot[__builtin_ctz(bits)]==inst;
    if (!live) return FX_OK;
    if ((adaptive_services&LOAD_REAMP) && inst!=wet.owner &&
        !(sync_tails.ringing&(1u<<(inst-fx_instances)))) return FX_OK;
    if (active_mode<0 && required>old) {
        adaptive_notice("LLFX minimum DMA: audio stopped");
        return FX_MODE;
    }
    if (active_mode>=0 && required>modes[active_mode].frames) {
        if (fixed_mode>=0 || (requested_services()&(LOAD_IN|LOAD_OUT))) {
            adaptive_notice("LLFX minimum DMA");
            return FX_MODE;
        }
        unsigned rc=commit_latency_floor(&fx_live,&guitar_route,fixed_mode,dsp_limit,DMA_HOLD,required);
        if (rc) return rc;
    }
    if (required!=old) dma_minimum_settle();
    return FX_OK;
}

// Called with the audio IRQ excluded, immediately before publishing a
// changed snapshot. SPL2 replies from another minimum expire together.
static void fx_expire_dma_replies(FxInstance *inst,const uint8_t *port)
{
    if (fx_exchange(inst->image) && spl.owner==inst &&
        fx_dma_count(inst->image,port)!=fx_dma_count(inst->image,inst->value))
        split_tail_epoch();
}

static void fx_foot_control_edit(FxInstance *inst,unsigned field,unsigned value)
{
    unsigned control=field+1;
    unsigned routing=inst->foot_cc && (control==inst->foot_cc || control+1==inst->foot_cc);
    if (!routing && control!=inst->hold_field && control!=inst->freeze_foot_field &&
        (!fx_sequence(inst->image) || control!=fx_seq_ref(inst,3))) return;
    if (value==fx_get(inst,field)) return;
    ++fx_foot_epoch;
    fx_contact(inst,routing ? 7 : 1,0,1);
}

static unsigned fx_edit_control(FxInstance *inst,unsigned field,unsigned value,int copy_factory)
{
    const uint8_t *image=inst->image;
    if (FX_SPL2 && fx_dma_record(image)) {
        FxInstance candidate=*inst;
        if (copy_factory) fx_copy_factory(&candidate);
        if (field<image[32]) fx_put(image,candidate.value,field,value);
        ps_unpack_factory(&candidate);
        unsigned rc=fx_admit_controls(inst,candidate.value);
        if (rc) return rc;
        fm1_irq_off();
        if (field<image[32]) fx_foot_control_edit(inst,field,value);
        fx_expire_dma_replies(inst,candidate.value);
        unsigned offset=fx_parameter_offset(image);
        memcpy(inst->value+offset,candidate.value+offset,fx_snapshot_bytes(image));
        ps_unpack_factory(inst);
        fx_controls_written();
        fm1_irq_on();
        return FX_OK;
    }
    fm1_irq_off();
    if (field<image[32]) fx_foot_control_edit(inst,field,value);
    if (copy_factory) fx_copy_factory(inst);
    if (field<image[32]) {
        fx_put(image,inst->value,field,value);
        if (field+1==fx_seq_ref(inst,0)) ps_unpack_factory(inst);
    }
    fm1_irq_on();
    return FX_OK;
}
#endif

static unsigned set_latency(int mode, unsigned limit)
{
    if ((mode != -1 && (mode < DMA48_64 || mode >= MODE_COUNT)) || limit < 50 || limit > 90)
        return FX_MODE;
#if COMPUTE_M7
    if (latency_override!=LATENCY_PRESET && (limit==dsp_limit || latency_override==LATENCY_SAFE)) {
        preset_fixed_mode=mode;
        dsp_limit=limit;
        return FX_OK;
    }
    unsigned rc=commit_latency(&fx_live,&guitar_route,effective_fixed(mode),limit,DMA_EDIT);
    if (!rc) preset_fixed_mode=mode;
    return rc;
#else
    return commit_latency(&fx_live, &guitar_route, mode, limit, DMA_EDIT);
#endif
}

#if COMPUTE_M7
// Called with ALNK excluded before changing an OFF selector. Leave the
// established graph and DMA in place when the extra cascade will not fit.
static int dma_master_eq_admit(void)
{
    int mode=active_mode;
    if (mode<0) return 1;
    if (!observing || observing->key.eq_reserved || adaptive_busy || budget_changed ||
        strikes || adaptive_pending || tuning || requested_services()!=adaptive_services ||
        observing->clean[mode]<SHORT_PROVEN_BLOCKS || !dma_meter.have_gap ||
        dma_meter.consecutive<SHORT_PROVEN_BLOCKS) return 0;
    unsigned limit=fixed_mode>=0 ? dsp_limit : MINIMAL_DSP_LIMIT;
    if (fixed_mode<0 && trial_size(mode) && !(adaptive_services&(LOAD_IN|LOAD_OUT)))
        limit=SHORT_RUNNING_PERCENT;
    unsigned reserve=master_eq_budget(modes[mode].frames);
    unsigned period=modes[mode].period_ticks;
    unsigned window=observing->window[mode];
    return window && dma_meter.gap>=reserve+period*(100-limit)/100 &&
        observing->demand[mode]+reserve<=window*limit/100;
}
#endif

static __attribute__((noinline,minsize)) void adaptive_service(void)
{
    if (resume_mode >= 0 && active_mode < 0) {
#if COMPUTE_M7
        // Both cold starts lost TX. Reuse normal admission and its recovery
        // backoff once, only for an unpinned MINIMAL graph. Never substitute
        // a different size for a bad pointer, active bank or driver failure.
        if (resume_pressure) {
            // A final in-flight job can retire after the driver has stopped.
            // store_recover_audio still bounds the wait to one deferred round.
            if (resume_mode==DMA48_128 && worker_online() && worker_busy()) return;
            resume_pressure=0;
            if (!worker_busy() && spill_detach()) {
                budget_changed|=1;
                store_resume_audio(resume_mode);
                return;
            }
            if (fixed_mode<0 && resume_rounds<RESUME_ROUNDS) {
                if (resume_mode!=DMA48_128) {
                    commit_latency(&fx_live,&guitar_route,fixed_mode,dsp_limit,DMA_PRESSURE);
                } else if (!(requested_services()&(LOAD_IN|LOAD_OUT|LOAD_REAMP)) &&
                           !tuning && !adaptive_busy && worker_online() && !worker_busy()) {
                    // There is no 129-frame candidate. Veto a direct restart
                    // at the failed size, then use the same admission as recall.
                    GraphKey key=graph_key(&fx_live,requested_services());
                    GraphTiming *r=timing_for(&key);
                    r->faults|=1u<<DMA48_128;
                    r->clean[DMA48_128]=0;
                    commit_latency(&fx_live,&guitar_route,fixed_mode,dsp_limit,DMA_EDIT);
                }
            }
        }
#endif
        return;
    }
#if COMPUTE_M7
    if (nam_lane.failed && nam_lane.owner) {
        FxSetup safe=fx_live;
        for (unsigned i=0;i<FX_SLOTS;++i)
            if (safe.slot[i]==nam_lane.owner) safe.enabled &= ~(1u<<i);
        const char *reason=nam_lane.failed;
        if (!fx_publish_route(&safe,DMA_TOGGLE)) adaptive_notice(reason);
        return;
    }
#endif
    unsigned services = requested_services();
#if COMPUTE_M7
    // A fade to OFF keeps the transition reserve until the last active bank
    // retires. Switch timing history once, without restarting audio.
#if COMPUTE_UNIFIED && COMPUTE_BLE
    if (observing && observing->key.radio!=dma_radio_mode()) budget_changed|=1;
#endif
    if (observing && observing->key.eq_reserved!=!!master_eq_reserved())
        budget_changed|=1;
#endif
    if (budget_changed && !adaptive_busy) {
        fm1_irq_off();
        // Keep IRQ attribution suspended while the old key is still live.
        // Producers set bit 0 if another refresh is needed during this one.
        enum { REFRESHING=2 };
        budget_changed=REFRESHING;
        fm1_irq_on();
        GraphKey current=graph_key(&fx_live,adaptive_services);
#if COMPUTE_M7
        if (FX_SPL2) {
            unsigned minimum=dma_minimum(&fx_live,adaptive_services).frames;
            if (minimum<dma_recovery.llfx_minimum) dma_minimum_settle();
            dma_recovery.llfx_minimum=minimum;
        }
#endif
        GraphTiming *sample=timing_for(&current);
        fm1_irq_off();
        if (budget_changed==REFRESHING) {
#if COMPUTE_M7
            if (observing!=sample) dma_quiet_frames=-1;
            if (observing && observing->key.spill && !current.spill) {
                // A service pair straddling a tail retirement belongs to neither graph.
                // Leave driver faults and all per-key vetoes intact.
                dma_meter.split_valid=dma_meter.consecutive=dma_meter.have_peak=dma_meter.have_gap=0;
                dma_meter.peak=dma_meter.gap=0;
                adaptive_pending &= DMA_FAULT_PENDING;
                strikes=clean_blocks=0;
            }
            if (observing && observing->key.eq_reserved!=current.eq_reserved) {
                dma_meter.have_peak=dma_meter.have_gap=dma_meter.consecutive=0;
                dma_meter.peak=dma_meter.gap=0;
            }
#endif
#if COMPUTE_M7
            if (observing!=sample && dma_recovery.llfx_minimum<=8 &&
                revisit_short(sample,active_mode,fixed_mode)) dma_recovery.pending=1;
#endif
            if (dma_recovery.pending && observing!=sample) {
                dma_recovery.since=fm1_ticks();
                dma_recovery.peak=dma_recovery.backoff=dma_recovery.retry_from=0;
            }
#if COMPUTE_M7
            if (observing!=sample) {
                if (dma_meter.confirm) strikes=clean_blocks=0;
                dma_meter.consecutive=0;
                dma_meter.late_count=dma_meter.confirm=0;
                dma_meter.live_frames=0;
            }
#endif
            observing=sample;
            budget_changed=0;
        }
        fm1_irq_on();
    }
#if COMPUTE_M7
    // Both adaptive policies share the existing input/mix scan. A busy
    // passage consumes neither a topology check nor a recovery window.
    int audible=0;
    if (active_mode>=0 && active_mode!=minimal_floor_mode() && fixed_mode<0 &&
        (dma_recovery.pending || topology_check_pending))
        audible=dma_wait_for_pause();
    else dma_quiet_frames=-1;
#else
    int audible=0;
#endif
    if (!audible && dma_recovery.pending && !topology_check_pending && !adaptive_pending && !strikes &&
        fm1_ticks()-dma_recovery.since >= ((uint32_t)TOPOLOGY_SETTLE_TICKS << dma_recovery.backoff)) {
        dma_recovery.since=fm1_ticks();
        const char *blocked=NULL;
#if DMA_EVIDENCE
        dma_attempt(9); // cancelled unless admission actually ran
#define DMA_BLOCK(id,message) do { dma_check.outcome=(id); blocked=(message); } while (0)
#else
#define DMA_BLOCK(id,message) blocked=(message)
#endif
        if (active_mode<0 || fixed_mode>=0 || !observing) dma_recovery.pending=0;
        else if (services!=adaptive_services || services&(LOAD_IN|LOAD_OUT)) DMA_BLOCK(2,"USB stream");
        else if (tuning || adaptive_busy) DMA_BLOCK(3,"Busy");
        else {
            // Keep the live peak visible to the foreground planner until
            // this decision is complete. IRQs may only raise it.
            unsigned peak=dma_recovery.peak;
            unsigned period=modes[active_mode].period_ticks;
            unsigned load=peak>=period ? 100 : 100*peak/period;
            if (observing->key.parameters!=dma_recovery.fingerprint ||
                dma_recovery.retry_from!=modes[active_mode].frames) dma_recovery.retry_from=0;
#if DMA_EVIDENCE
            dma_check.peak=peak;
#endif
            if (!peak) DMA_BLOCK(4,"Low headroom");
            else if (load>MINIMAL_DSP_LIMIT-5) DMA_BLOCK(5,"Low headroom");
            else if (dma_recovery.retry_from && load+10>=dma_recovery.failed_load) DMA_BLOCK(6,"Load repeated");
            else {
                int before=active_mode;
                if (commit_latency(&fx_live,&guitar_route,fixed_mode,dsp_limit,DMA_RECOVER)) {
                    // A failed cold downshift has already cost an outage.
                    // Do not mute the restored stream again on the same request.
                    dma_recovery.pending=0;
                    DMA_BLOCK(7,adaptive_reason);
                } else if (active_mode!=before) {
#if DMA_EVIDENCE
                    dma_check.outcome=1;
#endif
                    dma_recovery.fingerprint=observing->key.parameters;
                    dma_recovery.failed_load=load;
                    // Only a promotion back to this same period makes
                    // this downshift a failed attempt. Further steps from a
                    // smaller period have a different measured load.
                    dma_recovery.retry_from=modes[before].frames;
#if COMPUTE_M7
                    dma_recovery.pending=active_mode!=minimal_floor_mode();
#else
                    dma_recovery.pending=active_mode!=DMA48_8;
#endif
                } else DMA_BLOCK(8,"No smaller DMA");
            }
            fm1_irq_off();
            dma_recovery.peak=0;
            fm1_irq_on();
        }
#undef DMA_BLOCK
        dma_recovery.blocked=blocked;
        if (dma_recovery.backoff<5) ++dma_recovery.backoff;
    }
    if (!audible && topology_check_pending && fm1_ticks()-topology_edited_at>=TOPOLOGY_SETTLE_TICKS) {
        if (fixed_mode>=0) topology_check_pending=0;
        else if (active_mode>=0 && !adaptive_pending && !strikes && !adaptive_busy &&
                 !budget_changed && !tuning && services==adaptive_services && !(services&(LOAD_IN|LOAD_OUT))) {
            // A rolled-back cold start has already cost an interruption.
            // Don't let an older recovery request immediately repeat it.
#if DMA_EVIDENCE
            dma_attempt(10);
#endif
            int failed=commit_latency(&fx_live,&guitar_route,fixed_mode,dsp_limit,DMA_RECHECK);
            if (failed && !topology_check_pending) dma_recovery.pending=0;
#if DMA_EVIDENCE
            dma_check.outcome=failed ? 11 : dma_frames(active_mode)==dma_check.frames ? 12 : 10;
#endif
        }
    }
    if (!adaptive_pending && services == adaptive_services) {
        retry_services=0;
        if (adaptive_reason==peak_warning && !strikes && active_mode>=0 && observing &&
            observing->clean[active_mode]==SHORT_PROVEN_BLOCKS) {
            adaptive_warning=0;
            adaptive_reason="Within limit";
            ++adaptive_revision;
        }
        return;
    }
    if (retry_services == services + 1 && fm1_ticks() - retry_since < (SERVICE_RETRY_TICKS << retry_shift)) return;
    fm1_irq_off();
    int pressure = adaptive_pending;
#if COMPUTE_M7 && COMPUTE_WET
    if (pressure && active_mode>=0 && spill_shed()) {
        // Observe the target alone before escalating. Carrying this strike
        // burst across the new key would charge a second graph for the tail.
        strikes=clean_blocks=adaptive_pending=0;
        dma_meter.split_valid=dma_meter.consecutive=dma_meter.late_count=0;
        dma_recovery.peak=0;
        fm1_irq_on();
        return;
    }
    unsigned overrun=active_mode==DMA48_8 && dma_meter.last_service>=dma.mode->period_ticks ?
        dma_meter.last_service : 0;
#endif
    adaptive_pending = 0;
    fm1_irq_on();
    int pressure_only=pressure && services==adaptive_services;
    if (pressure_only) {
#if DMA_EVIDENCE
        if (active_mode>=0 && (fixed_mode>=0 || (services&(LOAD_IN|LOAD_OUT)) || active_mode==DMA48_128)) {
            DmaEvent *last=&dma_last()->event;
            if (!dma_serial || last->key!=dma_current_key() || last->trigger!=DMA_PRESSURE ||
                last->promoted!=(pressure<<1) || last->actual!=dma_frames(active_mode)) {
                DmaEvent e={.promoted=pressure<<1,.trigger=DMA_PRESSURE,.key=dma_current_key(),
                    .previous=dma_frames(active_mode),.actual=dma_frames(active_mode),
                    .services=services,.mhz=clock_domain,.radio=dma_radio_mode(),.slots=fx_live.enabled};
                dma_log_event(&e,dma_source(),observing);
            }
        }
#endif
        if (fixed_mode>=0 || (services & (LOAD_IN|LOAD_OUT))) {
            adaptive_notice(pressure & DMA_FAULT_PENDING ? "DMA faults" : peak_warning);
            return;
        }
        // No candidate can satisfy a 129-frame floor. Keep the stream live.
        if (active_mode==DMA48_128) {
            adaptive_notice("No larger DMA");
            return;
        }
    }
#if DMA_EVIDENCE
    unsigned serial=dma_event.serial, log_before=dma_serial;
#endif
    int change=pressure_only ? DMA_PRESSURE : DMA_SERVICES;
#if COMPUTE_FAST_ALNK
    if (pressure_only && pressure==DMA_BUDGET_PENDING) change=DMA_BUDGET_STEP;
#endif
    if (commit_latency(&fx_live, &guitar_route, fixed_mode, dsp_limit,change)) {
        // A rejected size or a rolled-back start must not keep remuting
        // the restored graph. A new burst can arm a fresh request. Only
        // an outstanding service change requires a timed retry.
        if (pressure_only) {
#if DMA_EVIDENCE
            if (log_before!=dma_serial) dma_last()->event.promoted|=pressure<<1;
#endif
#if COMPUTE_M7
            // No larger safe epoch. Retain the original NAM fail-safe
            // instead of running indefinitely on the failed smaller one.
            if (pressure&DMA_FAULT_PENDING) {
                fm1_irq_off();
                if (nam_lane.owner) nam_fail("NAM DMA fault");
                fm1_irq_on();
            }
#endif
            return;
        }
        if (retry_services != services + 1) retry_shift = 0;
        else if (retry_shift < 5) ++retry_shift;
        retry_services = services + 1;
        retry_since = fm1_ticks();
    }
#if COMPUTE_M7 && COMPUTE_WET
    else if (pressure_only && (pressure&DMA_FAULT_PENDING) && overrun &&
             active_mode==DMA48_16 && !dma_recovery.retry_from &&
             !(observing->qualified&(1u<<DMA48_8)) && observing->paired[DMA48_8]<SHORT_PROVEN_BLOCKS) {
        // Both sizes call a synchronous LLFX once. A new workload still
        // overrunning DMA8 at promotion can look cheap at twice the period.
        // Reuse the load-drop guard until there is evidence of relief.
        // Proven keys and multi-slice periods keep ordinary recovery.
        unsigned period=dma.mode->period_ticks;
        dma_recovery.fingerprint=observing->key.parameters;
        dma_recovery.failed_load=overrun>=period ? 100 : 100*overrun/period;
        dma_recovery.retry_from=16;
    }
#endif
#if DMA_EVIDENCE
    if (log_before!=dma_serial) dma_last()->event.promoted|=pressure<<1;
    if (serial!=dma_event.serial) dma_event.promoted|=pressure<<1;
#endif
}
