// SPDX-License-Identifier: GPL-3.0-only
// ALNK0 is owned by CPU0. Foreground enters with global IRQs enabled.
#if COMPUTE_M5
#include "../core/m5_dma_meter.h"
#endif
static DmaPair dma;
static int active_mode = -1;
#if COMPUTE_BLE
#include "../ble/radio.h"
static struct {
    uint32_t causes[AF_COUNT], transition_count, last_cause, last_frames, last_phase, last_ble;
} audio_faults __attribute__((section(".ble.report")));
static volatile unsigned audio_phase __attribute__((section(".ble.report"))); // 0 playback, 1 starting/resuming, 2 draining
void audio_fault(AudioStats *s,unsigned cause)
{
#if COMPUTE_HARDLAB
    if (hl_state) hl_log(HL_FAULT,cause,s->faults+1,1);
#endif
    ++s->faults;
    ++audio_faults.causes[cause];
#if COMPUTE_PROBE
    probe_phase[0].causes|=1u<<cause;
#endif
    audio_faults.transition_count+=audio_phase!=0;
    audio_faults.last_cause=cause+1;
    audio_faults.last_frames=(unsigned)active_mode<MODE_COUNT ? modes[active_mode].frames : 0;
    audio_faults.last_phase=audio_phase;
    audio_faults.last_ble=bt_active_vector();
}
#endif
static Master master;
static AudioStats stats[MODE_COUNT];
#if COMPUTE_M7
// During an LLP read the peripheral repeats two silent TX banks from SRAM.
// Its IRQ is masked and active_mode is offline until the new graph is ready.
static int parked_mode = -1;
#endif
enum { AMP_OFF, AMP_WARMING, AMP_READY };
static unsigned amp_state;
static uint32_t amp_enabled_at;
static const char tx_reclaimed[] = "TX half reclaimed";
static const char *audio_stop_reason; // retained by the foreground after stop_audio tears down DMA
static uint32_t arena_mismatch[2]; // observed / expected, only used after a failed open-time check
static volatile unsigned fallback_count;
static const Workload raw_work = { .compatible = (1u << MODE_COUNT) - 1 }; // no qualified rows
extern void isr_alnk0(void);

#if COMPUTE_TRACE
// Circular trace in SRAM, read at the end of a trial using the ELF symbols.
static volatile struct {
    uint32_t ticks, mode, dir, banks, banks_after, faults;
} trace[64];
static volatile uint32_t trace_count;
#endif

#if COMPUTE_M3
static void m3_record_response(unsigned ticks);
#endif

#if COMPUTE_ADAPTIVE
static void adaptive_observe(unsigned ticks, int paired, int fault);
#if COMPUTE_M7
static void adaptive_late_pair(unsigned service);
#endif
static void adaptive_reset_usb_epoch(void);
#endif

static void callback(Direction dir, uint8_t *data, int len)
{
    unsigned banks = alnk_banks();
    uint32_t now = fm1_ticks();
#if COMPUTE_PROBE
    probe_callback(dir,now,banks);
#endif
    AudioStats *s = dma.stats;
#if COMPUTE_BLE
    // Validate the physical allocation independently of the SDK's callback pair.
    if (__builtin_expect((unsigned)active_mode >= MODE_COUNT,0)) {
        dma_reject(DMA_ARENA, dir==RX ? data : 0, dir==TX ? data : 0, len, 0, 0);
        return;
    }
    s=&stats[active_mode];
    if (dma.stats != s || dma.mode != &modes[active_mode] ||
        heap_bytes != 4 * modes[active_mode].half_bytes || dma.base[TX] != jl_heap ||
        dma.base[RX] != jl_heap + 2 * modes[active_mode].words) {
        dma_reject(DMA_ARENA, dir==RX ? data : 0, dir==TX ? data : 0, len, 0, 0);
#else
    if (heap_bytes != 4 * dma.mode->half_bytes) {
#endif
        ++s->bad_address;
        audio_fault(s,AF_ADDRESS);
        dma.pending[RX] = dma.pending[TX] = 0;
        return;
    }
#if COMPUTE_BLE
    unsigned window = (dma.mode->words << 2) | banks;
    dma_window = ((~window & 0xffffu) << 16) | window;
#endif
    unsigned completed = s->transfers;
    int32_t *written = dma_callback(&dma, &master, dir, (int32_t *)data, len, now, banks);
    dma_sync();
#if !COMPUTE_TRACE
    // RX-first only retained a pointer. No TX store to verify. Keep the
    // barrier and check both actual banks again when the partner arrives.
    if (!written && completed==s->transfers
#if COMPUTE_PROBE
        && !(probe_reference&1)
#endif
    ) return;
#endif
    unsigned after = alnk_banks();
    if (completed != s->transfers) {
        // Includes time waiting for the second callback across separate IRQs.
        unsigned service = fm1_ticks() - dma.since;
#if COMPUTE_M3
        m3_record_response(service);
#endif
        if (service > s->max_service_ticks) s->max_service_ticks = service;
        if (__builtin_expect(service >= dma.mode->period_ticks,0)) {
            ++s->service_overruns;
            audio_fault(s,AF_SERVICE);
        }
    }
    if (__builtin_expect(written && written == dma.base[TX] + ((after >> 1) & 1u) * dma.mode->words,0)) {
        ++s->reclaimed; // ownership changed by the post-write sample
        audio_fault(s,AF_RECLAIM);
    }
#if COMPUTE_TRACE
    unsigned slot = trace_count % 64;
    trace[slot].ticks = now;
    trace[slot].mode = active_mode;
    trace[slot].dir = dir;
    trace[slot].banks = banks;
    trace[slot].banks_after = after;
    trace[slot].faults = s->faults;
    ++trace_count;
#endif
}

static void receive(void *priv, uint8_t *data, int len, uint8_t channel)
{
    (void)priv;
    if (channel == 1) callback(RX, data, len);
}

static void transmit(void *priv, uint8_t *data, int len, uint8_t channel)
{
    (void)priv;
    if (channel == 0) callback(TX, data, len);
}

void fm1_alnk0_irq(void)
{
#if COMPUTE_TRACE
    PC_OUT &= ~PC7; // button-light enable, visible alongside LRCK on the analyzer
#endif
    uint32_t begin = fm1_ticks();
    AudioStats *s = dma.stats;
#if COMPUTE_M5
    uint32_t transfers = s->transfers, faults = s->faults;
    uint32_t since = dma.since;
    int split = dma.pending[RX] || dma.pending[TX];
#if COMPUTE_PROBE
    int tx_first=dma.pending[TX]!=0;
#endif
#endif
    iis_irq_handler(0);
    uint32_t end = fm1_ticks();
    uint32_t elapsed = end - begin;
    if (elapsed > s->max_irq_ticks) s->max_irq_ticks = elapsed;
    if (__builtin_expect(elapsed >= dma.mode->period_ticks,0)) {
        ++s->overruns;
        audio_fault(s,AF_IRQ);
    }
#if COMPUTE_M5
#if COMPUTE_HWDSP || COMPUTE_ADAPTIVE
    int observed=0;
#endif
    if (s->transfers != transfers) {
        if (!split || (dma_meter.split_valid && dma.since == since)) {
            dma_meter_block(split ? dma_meter.split_start : begin, end, dma.mode->period_ticks);
#if COMPUTE_PROBE
            if (dma_meter.consecutive==3 && probe_phase[0].gap==INT32_MIN)
                probe_phase[0].gap=!split ? 0 : tx_first ? dma_meter.split_start-begin : begin-dma_meter.split_start;
#endif
#if COMPUTE_HWDSP || COMPUTE_ADAPTIVE
            observed=1;
#endif
        }
        dma_meter.split_valid = 0;
    } else if (!split && (dma.pending[RX] || dma.pending[TX])) {
        dma_meter.split_start = begin;
        dma_meter.split_valid = 1;
    }
#if COMPUTE_HWDSP
    if (hd_irq_track)
        hd_irq_observe(elapsed,observed,end-dma_meter.last_service,end,
                       dma.mode->period_ticks,s->faults!=faults);
#endif
    if (__builtin_expect(s->faults != faults,0)) {
#if COMPUTE_ADAPTIVE && COMPUTE_M7
        // A late second IRQ can also deliver the next RX and replace
        // dma.since. Even without a valid split timestamp its own duration
        // is a lower bound. Never count an IRQ without a completed block.
        unsigned charged=observed ? dma_meter.last_service : elapsed;
        if (s->transfers!=transfers && charged>=dma.mode->period_ticks)
            adaptive_late_pair(charged);
#endif
        dma_meter.gap = 0;
        dma_meter.have_gap = 1;
        dma_meter.consecutive = dma_meter.split_valid = 0;
    }
#if COMPUTE_ADAPTIVE
    int paired = observed && dma_meter.consecutive;
    // A fault breaks the consecutive chain. Still charge a completed split
    // pair from its first IRQ, once, even with multiple cause flags.
    unsigned demand = observed ? dma_meter.last_service : elapsed;
    if (paired || s->faults != faults
#if COMPUTE_PROBE
        || (probe_reference&1)
#endif
    )
        adaptive_observe(demand, paired, s->faults != faults);
#endif
#if COMPUTE_HARDLAB
    if (hl_state==HL_RUN) hl_boundary(begin,dma.mode->period_ticks,s->transfers!=transfers,s->faults!=faults);
#endif
    cpu_audio_ticks += fm1_ticks() - begin;
#if COMPUTE_PROBE
    if (probe_trace) {
        unsigned i=probe_trace-1;
        ProbeIRQ *q=probe_buffer.irq+i;
        q->begin=begin; q->end=end; q->pair=(s->transfers!=transfers)|((s->faults!=faults)<<1);
        q->exit_tick=fm1_ticks();
        probe_valid=i==31;
        probe_trace=i==31 ? 0 : i+2;
    }
#endif
#endif
#if COMPUTE_TRACE
    PC_OUT |= PC7;
#endif
}

static void mute_hardware(void)
{
    gpio_direction_output(9, 0);
#if COMPUTE_HARDLAB
    fm1_irq_mask(FM1_IRQ_ALNK0);
    if (hl_state && amp_state!=AMP_OFF) {
        if (hl_state==HL_RUN) ++hl.mutes;
        hl_log(HL_MUTED,0,hl.frames,hl_state==HL_RUN);
    }
#endif
    amp_state = AMP_OFF;
    fm1_irq_mask(FM1_IRQ_ALNK0);
}

// Called only after new DMA transfers and a valid Master reading.
static int restore_output(uint32_t now, uint32_t started, unsigned position)
{
    if (amp_state == AMP_OFF) {
        if (now - started < 10) return 0;
        gpio_direction_output(9, 1);
        amp_state = AMP_WARMING;
        amp_enabled_at = now;
    }
    if (amp_state == AMP_WARMING && now - amp_enabled_at < 20) return 0;
    amp_state = AMP_READY;
    fm1_irq_off();
#if COMPUTE_HARDLAB
    if (hl_state) hl_log(HL_READY,position,hl.frames,0);
#endif
    master_ramp(&master, position);
    fm1_irq_on();
    return 1;
}

#if COMPUTE_M7
static void split_epoch(void);
#endif
static void stop_audio(void)
{
#if COMPUTE_HARDLAB
    if (hl_state==HL_RUN) ++hl.stopped;
#endif
    mute_hardware();
    int driver_open = active_mode >= 0;
#if COMPUTE_M7
    driver_open |= parked_mode >= 0;
    parked_mode = -1;
#endif
    if (driver_open) {
#if ALNK_PAIRED
        if (dma.mode) alnk_stop_pair(dma.mode->period_ticks);
#endif
        iis_channel_off(3, 0); // close refuses a running driver
        iis_close(0);
    }
    fm1_irq_off();
#if COMPUTE_M7
    split_epoch();
#endif
    dma = (DmaPair){0};
    active_mode = -1;
    fm1_irq_on();
}

// Both banks must have received a complete silent block, followed by another
// transfer to drain the serializer. Bound the wait with the independent TIMER4.
static int wait_silent(void)
{
    uint32_t start = fm1_ticks(), after_both = 0;
    unsigned timeout = 12000u * FM1_TICKS_PER_US;
    if (6 * dma.mode->period_ticks > timeout) timeout = 6 * dma.mode->period_ticks;
    int draining = 0;
    do {
        fm1_irq_off();
        unsigned mask = dma.silent_banks;
        uint32_t transfers = dma.stats->transfers;
        fm1_irq_on();
        if (draining && after_both != transfers) return 1;
        if (!draining && mask == 3) {
            draining = 1;
            after_both = transfers;
        }
    } while (fm1_ticks() - start < timeout);
    return 0;
}

// Start a fresh ownership/timing epoch. The foreground has excluded ALNK.
static void reset_audio_epoch(unsigned id)
{
#if COMPUTE_HWDSP
    ++hd_audio_epoch;
#endif
    const AudioMode *mode = &modes[id];
#if COMPUTE_PROBE
    probe_phase[0]=(PhaseRow){.gap=INT32_MIN,.epoch=probe_phase[0].epoch+1,.frames=mode->frames};
#endif
    dma = (DmaPair){ .mode = mode, .stats = &stats[id],
                     .base = {jl_heap + 2 * mode->words, jl_heap} };
    master.gain = master.target = master.increment = master.remaining = 0;
#if COMPUTE_M5
    dma_meter = (DmaMeter){.fault_base = stats[id].faults};
#endif
#if COMPUTE_ADAPTIVE
    adaptive_reset_usb_epoch();
#endif
}

static int open_audio(unsigned id)
{
    static struct iis_platform_data pins = {
        .channel_in = 2, .channel_out = 1, .port_sel = IIS_PORTA,
        .data_width = 3, .mclk_output = 1,
    };
    const AudioMode *mode = &modes[id];
    AudioStats *s = &stats[id];
#if COMPUTE_M7
    if (parked_mode >= 0) {
        if (parked_mode == (int)id) {
            unsigned faults = s->faults;
            fm1_irq_off();
            reset_audio_epoch(id);
            active_mode = id;
            parked_mode = -1;
#if COMPUTE_HARDLAB
            if (hl_state==HL_RUN) ++hl.started;
            hl_log(HL_RESTART,mode->frames,hl.frames,0);
#endif
            alnk_clear_pending_pair();
            fm1_irq_attach(FM1_IRQ_ALNK0, isr_alnk0, 3);
            fm1_irq_on();
            if (wait_silent() && s->faults == faults) return 1;
        }
        // A different DMA size or a failed warm resume needs a full reopen.
        stop_audio();
    }
#endif
    const AudioStats before = *s;
    arena_mismatch[0] = arena_mismatch[1] = 0;
    ++s->starts;
    pins.sr_points = mode->words;
    requested_bytes = 4 * mode->half_bytes;
    iis_set_enc_data_handler(0, receive, 0);
    iis_set_dec_data_handler(0, transmit, 0);
    if (iis_open(&pins, 0)) {
        audio_stop_reason = "I2S open failed";
        goto failed;
    }
    active_mode = id;
    // WL82 ADR0..3 and LEN are write-only. The SDK programs them from this
    // allocation. dma_callback checks the delivered pointer, length and CON0
    // bank before touching any samples, including during the muted startup.
    audio_stop_reason = 0;
    if (heap_bytes != requested_bytes) {
        audio_stop_reason = "DMA arena size";
        arena_mismatch[0] = heap_bytes;
        arena_mismatch[1] = requested_bytes;
        goto failed;
    }
    if (iis_set_sample_rate(mode->rate, 0)) {
        audio_stop_reason = "Rate setup failed";
        goto failed;
    }
    fm1_irq_off();
    reset_audio_epoch(id);
#if ALNK_PAIRED
    if (!alnk_start_pair()) {
        fm1_irq_on();
        audio_stop_reason="ALNK channel start";
        goto failed;
    }
#else
    fm1_irq_on();
    iis_channel_on(3, 0);
    fm1_irq_off();
#endif
#if COMPUTE_BLE
    // Drop pending edges from muted setup, as on a parked-preset resume.
    alnk_clear_pending_pair();
#endif
#if COMPUTE_HARDLAB
    if (hl_state) {
        if (hl_state==HL_RUN) ++hl.started;
        hl_log(HL_RESTART,dma.mode->frames,hl.frames,0);
    }
#endif
    fm1_irq_attach(FM1_IRQ_ALNK0, isr_alnk0, 3);
    fm1_irq_on();
    int silent = wait_silent();
    fm1_irq_off();
    if (silent && s->faults == before.faults) {
        fm1_irq_on();
        return 1;
    }
    // Freeze the failed epoch before reading the counters or closing the driver.
    mute_hardware();
    fm1_irq_on();
    int saw_rx = s->events[RX] != before.events[RX], saw_tx = s->events[TX] != before.events[TX];
    if (!saw_rx && !saw_tx && s->faults == before.faults)
        audio_stop_reason = "No DMA callbacks";
    else if (!saw_rx && saw_tx) audio_stop_reason = "No RX callbacks";
    else if (!saw_tx && saw_rx) audio_stop_reason = "No TX callbacks";
    else if (s->bad_address != before.bad_address) audio_stop_reason = "DMA pointer or length";
    else if (s->active_reject != before.active_reject) audio_stop_reason = "Active DMA half";
    else if (s->reclaimed != before.reclaimed) audio_stop_reason = tx_reclaimed;
    else if (s->expired != before.expired) audio_stop_reason = "DMA pair timeout";
    else if (s->faults != before.faults) audio_stop_reason = "DMA startup fault";
    else audio_stop_reason = "Silent bank timeout";

failed:
    ++s->start_failures;
    stop_audio();
    return 0;
}

static int start_audio(unsigned id)
{
#if COMPUTE_BLE
    audio_phase=1;
#endif
#if COMPUTE_UNIFIED && COMPUTE_BLE
    // Warm the already grouped ALNK handlers after NOR/loader traffic, before
    // unmasking either bank. No DSP call, peripheral access or cache flush.
    extern const uint8_t _audio_xip_begin[], _audio_xip_end[];
    for (uintptr_t line=(uintptr_t)_audio_xip_begin & ~(uintptr_t)63;
         line<(uintptr_t)_audio_xip_end; line+=64)
        (void)*(const volatile uint32_t *)line;
#endif
    int ok=open_audio(id);
#if COMPUTE_BLE
    audio_phase=0;
#endif
    return ok;
}

static int fade_to_silence(void)
{
#if COMPUTE_BLE
    audio_phase=2;
#endif
    fm1_irq_off();
    master_ramp(&master, 0);
    dma.silent_banks = 0;
    fm1_irq_on();
    int silent=wait_silent();
#if COMPUTE_BLE
    audio_phase=0;
#endif
    if (silent) return 1;
    ++dma.stats->drain_timeouts;
    return 0;
}

static int drain_and_stop(void)
{
    int drained = active_mode < 0 || fade_to_silence();
    stop_audio();
    return drained;
}

// Cold boot and explicit activations only. On failure revert to the original
// RAW THRU workload at its baseline rate, leaving the requested workload rejected.
static int activate_audio(unsigned requested)
{
    if (requested >= MODE_COUNT) return 0;
    if (active_mode == (int)requested) return 1;
    int drained = drain_and_stop();
    if (drained && start_audio(requested)) return 1;
    if (requested != BASELINE || !drained) {
        ++fallback_count;
        start_audio(BASELINE);
    }
    return 0;
}

#if COMPUTE_M6
static uint8_t store_audio_restarted;
static int8_t resume_mode = -1;
static uint32_t resume_failed_at;
#if COMPUTE_M7
enum { STORE_AUDIO_AUDIBLE = 2, STORE_AUDIO_RECALLED = 3 };
// One normal pair of attempts plus one deferred pair per outage. Keep the
// failed mode latched until a validated restart or an explicit graph edit.
enum { RESUME_ROUNDS = 2 };
static uint8_t resume_rounds, resume_pressure;
#endif
static unsigned invalid_banks(const AudioStats *s)
{
    return s->bad_address+s->active_reject;
}

// A failed open tears down both banks. Recovery gets its existing second
// attempt. A graph may retry only a muted timing overrun, never a bad
// pointer, active half, missing callback or a USB-pinned stream. Keep all
// driver counters, but attribute only the new epoch to the measurement.
enum { OPEN_ONCE, OPEN_TRIAL, OPEN_RESUME };
static __attribute__((noinline,minsize)) int start_banks(unsigned mode,unsigned policy,unsigned *fault_base)
{
    AudioStats *s=&stats[mode];
    unsigned before=s->faults, overruns=s->overruns, transfers=s->transfers;
    unsigned timing=overruns+s->service_overruns+s->reclaimed;
#if COMPUTE_M7
    unsigned invalid=invalid_banks(s);
#endif
    int ok=start_audio(mode);
    // One callback can account for three faults. Exclude mixed failures
    // (missing pair, expired callback, invalid slice or bank) from retry.
    if (!ok && (policy==OPEN_RESUME || (policy==OPEN_TRIAL &&
        s->transfers!=transfers && s->overruns!=overruns &&
        s->faults-before==s->overruns+s->service_overruns+s->reclaimed-timing))) {
#if COMPUTE_M7
        int pressure=audio_stop_reason==tx_reclaimed;
#endif
        before=s->faults;
        ok=start_audio(mode);
#if COMPUTE_M7
        if (policy==OPEN_RESUME)
            resume_pressure=pressure && !ok && audio_stop_reason==tx_reclaimed &&
                            invalid_banks(s)==invalid;
#endif
    }
    // A parked resume can itself fall back to a clean full open.
    if (fault_base) *fault_base=ok ? dma_meter.fault_base : before;
    return ok;
}

static int store_resume_audio(int mode)
{
    if (mode < 0) return mode == -1 && resume_mode < 0;
#if COMPUTE_M7
    if (resume_mode<0) resume_rounds=0;
    resume_pressure=0;
#endif
    store_audio_restarted=start_banks(mode,OPEN_RESUME,0);
#if COMPUTE_M7
    if (!store_audio_restarted) ++resume_rounds;
#endif
    resume_mode = store_audio_restarted ? -1 : mode;
    if (!store_audio_restarted) resume_failed_at = fm1_ticks();
    return store_audio_restarted;
}
// The stream watchdog runs in the foreground. Preserve the running graph
// and its DMA size. Reopen through the same muted epoch used by Flash resume.
static void recover_stalled_stream(void)
{
    int mode = active_mode;
    ++stats[mode].stalls;
#if COMPUTE_M7
    resume_rounds=resume_pressure=0;
#endif
    audio_stop_reason = "DMA stream stalled";
    stop_audio();
    resume_mode = mode;
    resume_failed_at = fm1_ticks();
}
// Keep the reason visible and bound retries when the driver remains offline.
static void store_recover_audio(void)
{
    if (resume_mode < 0) return;
    if (active_mode >= 0) resume_mode = -1;
#if COMPUTE_M7
    else if (resume_rounds>=RESUME_ROUNDS) return;
#endif
    else if (fm1_ticks()-resume_failed_at >= 1000000u*FM1_TICKS_PER_US)
        store_resume_audio(resume_mode);
}
#if COMPUTE_M7
static __attribute__((noinline,minsize)) int park_audio(int (*can_park)(void))
{
    int mode = active_mode;
    int32_t target=master.target;
    if (mode >= 0) {
        if (!fade_to_silence()) {
            if (can_park) {
                fm1_irq_off();
                goto cancel;
            }
            stop_audio();
            store_resume_audio(mode);
            return -2;
        }
        fm1_irq_off();
        if (can_park && !can_park()) goto cancel;
        fm1_irq_mask(FM1_IRQ_ALNK0);
        // The new route must not play stale samples from either direction.
        adaptive_reset_usb_epoch();
#if COMPUTE_HARDLAB
        if (hl_state==HL_RUN) ++hl.stopped;
        hl_log(HL_MUTED,1,hl.frames,hl_state==HL_RUN);
#endif
        parked_mode = mode;
        active_mode = -1;
        split_epoch();
        fm1_irq_on();
    }
    fm1_cpu1_wait();
    return mode;

cancel:
    master.target=target;
    master.increment=(target-master.gain)/RAMP_FRAMES;
    master.remaining=RAMP_FRAMES;
    fm1_irq_on();
    return -2;
}

static int park_preset_audio(void) { return park_audio(0); }

static void fade_from_silence(void)
{
    if (active_mode>=0 && amp_state==AMP_READY && !master.target) {
        fm1_irq_off();
#if COMPUTE_HARDLAB
        hl_log(HL_READY,master.position,hl.frames,0);
#endif
        master_ramp(&master,master.position);
        fm1_irq_on();
        if (store_audio_restarted) store_audio_restarted=STORE_AUDIO_AUDIBLE;
    }
}
#endif

static int store_pause_audio(void)
{
    int mode = active_mode;
    if (mode < 0 || drain_and_stop()) {
#if COMPUTE_WET
        // Foreground only. Flash operations require CPU1 idle in its SRAM loop.
        fm1_cpu1_wait();
#endif
        return mode;
    }
    store_resume_audio(mode);
    return -2;
}
#endif

// Returns -1 for an incompatible/unqualified workload without touching the
// current stream, 0 after a failed activation, and 1 on successful activation.
static int activate_workload(const Workload *work)
{
    int selected = select_mode(work);
    return selected < 0 ? -1 : activate_audio((unsigned)selected);
}

#if COMPUTE_BENCH
// One experimental variable per gesture; the two-second ROM hold stays reserved.
static unsigned bench_request(unsigned current, uint32_t held_ms)
{
    unsigned family = current / 3, size = current % 3;
    if (held_ms >= 80 && held_ms < 400) return family * 3 + (size + 1) % 3;
    if (held_ms >= 400 && held_ms < 800) return family * 3 + (size + 2) % 3;
    if (held_ms >= 800 && held_ms <= 1400) return (1 - family) * 3 + size;
    return current;
}
#endif
