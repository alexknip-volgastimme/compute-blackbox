// SPDX-License-Identifier: GPL-3.0-only
// Drive the foreground, callback adapter and allocator used by the target with
// a two-channel SDK/register model. Simulated ticks only drive event ordering.
#include "raw.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/hardware/iis_driver.h"

enum { FM1_IRQ_ALNK0 = 11, FM1_TICKS_PER_US = 24 };
static unsigned masked = 1, irqs = 1, amp, open_driver, running, banks;
static unsigned opens, closes, silence_checks, enable_checks;
static int fail_rate, fail_open, short_arena, no_events, reclaim;
static int postwrite_only, postwrite_sample;
static int drop_rx, drop_tx, short_rx, active_tx, pair_skew;
static uint32_t clock_ticks = UINT32_MAX - 2000, next_event;
static unsigned period, require_drained;
static const struct iis_platform_data *settings;
static void (*rx)(void *, uint8_t *, int, uint8_t);
static void (*tx)(void *, uint8_t *, int, uint8_t);
void isr_alnk0(void) {}
static void fm1_irq_off(void) { irqs = 0; }
static void fm1_irq_on(void) { irqs = 1; }
static void fm1_irq_mask(unsigned n) { assert(n == FM1_IRQ_ALNK0); masked = 1; }
static void fm1_irq_attach(unsigned n, void (*handler)(void), unsigned prio)
{
    assert(!irqs && n == FM1_IRQ_ALNK0 && prio == 3 && handler == isr_alnk0);
    masked = 0;
}
static int gpio_direction_output(uint32_t pin, int high) { assert(pin == 9); amp = high; return 0; }
#if COMPUTE_M7
static unsigned warm_resumes;
// Simulate a bank boundary at the post-write sample of the first TX pair
// after each cold DMA8 open. A parked stream never re-enables the channels.
static unsigned lose_cold_tx, cold_tx_armed, cold_tx_losses;
static int reject_next_tx, suppress_drain, fail_warm;
static void alnk_clear_pending_pair(void)
{
    assert(masked && !irqs && running && open_driver);
    ++warm_resumes;
    if (fail_warm) { reject_next_tx=1; fail_warm=0; }
    // Hardware kept clocking while its IRQ was masked. The next callback
    // belongs to the current bank and cannot replay a pre-recall event.
    unsigned overdue = clock_ticks - next_event;
    if ((int32_t)overdue >= 0) {
        unsigned elapsed = 1 + overdue / period;
        if (elapsed & 1) banks ^= 3;
        next_event += elapsed * period;
    }
}
#endif
static unsigned alnk_banks(void)
{
    if (postwrite_sample) {
        postwrite_sample=0;
        return banks^2;
    }
#if COMPUTE_M7
    if (cold_tx_armed==2) {
        cold_tx_armed=0;
        ++cold_tx_losses;
        reject_next_tx=lose_cold_tx==2;
        return banks^2;
    }
#endif
    return banks;
}
static int32_t irq_input_level = 200000;
static int mono_input;
static void dma_sync(void);
static uint32_t fm1_ticks(void);
#if COMPUTE_M5
#if COMPUTE_ADAPTIVE
#include "../firmware/core/m5_cpu.h"
#else
static uint32_t cpu_audio_ticks;
#endif
static unsigned split_irq;
#endif
#define COMPUTE_BENCH 1
#include "../firmware/hardware/audio.h"
#if COMPUTE_M3
#define BOOT_MODE 5
#include "../firmware/core/m3_audio.h"
#endif

static void dma_sync(void)
{
#if COMPUTE_M7
    if (cold_tx_armed && dma.silent_banks && !dma.pending[RX]) cold_tx_armed=2;
#endif
    if (reclaim) banks ^= 2;
    // An RX-first callback has no post-write bank read.
    postwrite_sample=postwrite_only && !dma.pending[RX];
}

void iis_set_enc_data_handler(void *priv, void (*cb)(void *, uint8_t *, int, uint8_t), uint8_t index)
{
    assert(!index && !priv);
    rx = cb;
}
void iis_set_dec_data_handler(void *priv, void (*cb)(void *, uint8_t *, int, uint8_t), uint8_t index)
{
    assert(!index && !priv);
    tx = cb;
}
int iis_open(struct iis_platform_data *pins, uint8_t index)
{
    assert(!amp && masked && !index && !heap_bytes && !open_driver);
    if (fail_open) { --fail_open; return -1; }
    assert(pins->channel_in == 2 && pins->channel_out == 1 && pins->data_width == 3);
    unsigned n = pins->sr_points;
    assert(n == 32 || n == 64 || n == 128 || (MAX_FRAMES == 128 && (n == 16 || n == 256)));
    settings = pins;
    unsigned bytes = 16 * pins->sr_points;
    assert(!dma_alloc(bytes - 1));
    assert(dma_alloc(bytes) == jl_heap && !dma_alloc(bytes));
    for (unsigned i = 0; i < bytes / 4; ++i) assert(jl_heap[i] == 0);
    if (short_arena) { --short_arena; heap_bytes -= 4; }
    open_driver = 1;
    ++opens;
    return 0;
}
int iis_set_sample_rate(int rate, uint8_t index)
{
    assert(!index && open_driver);
    if (fail_rate) { --fail_rate; return -1; }
    assert(rate == 44100 || rate == 48000);
    period = 24000000u * (settings->sr_points / 2) / rate;
    return 0;
}
void iis_channel_on(uint8_t mask, uint8_t index)
{
    assert(!index && mask == 3 && open_driver && !running && !amp);
    assert(!dma.pending[RX] && !dma.pending[TX] && !dma.previous[RX] && !dma.previous[TX]);
#if COMPUTE_M7
    cold_tx_armed=lose_cold_tx && settings->sr_points==(lose_cold_tx==3 ? 256 : 16);
#endif
    ++enable_checks;
    running = 1;
    banks = 0;
    next_event = clock_ticks + period;
}
void iis_channel_off(uint8_t mask, uint8_t index)
{
    assert(!index && mask == 3 && masked && !amp && open_driver);
#if COMPUTE_M7
    if (suppress_drain) {
        assert(!master.gain && !master.remaining && !dma.silent_banks);
        suppress_drain=0;
    } else
#endif
    if (require_drained) {
        assert(dma.silent_banks == 3);
        for (unsigned i = 0; i < 2u * settings->sr_points; ++i) assert(jl_heap[i] == 0);
    }
    running = 0;
}
void iis_close(uint8_t index)
{
    assert(!index && !running && open_driver && masked);
    memset(jl_heap, 0x5d, heap_bytes); // stale bytes must never survive reuse
    dma_free(jl_heap);
    open_driver = 0;
    ++closes;
}
void iis_irq_handler(uint8_t index)
{
    assert(!index && running && !masked);
#if COMPUTE_M5
    if (split_irq != 2 && split_irq != 3)
#endif
    banks ^= 3;
    unsigned n = settings->sr_points, offset = (1 - (banks & 1)) * n;
    uint8_t *in = (uint8_t *)(jl_heap + 2*n + offset), *out = (uint8_t *)(jl_heap + offset);
    if (active_tx) out = (uint8_t *)(jl_heap + n - offset);
#if COMPUTE_M7
    if (reject_next_tx) {
        reject_next_tx=0;
        out=(uint8_t *)(jl_heap+n-offset);
    }
#endif
    for (unsigned i = 0; i < n; ++i)
        jl_heap[2*n + offset + i] = (i & 1) && !mono_input ? -irq_input_level : irq_input_level;
#if COMPUTE_M5
    if (split_irq) {
        if (split_irq == 1) rx(0, in, n*4, 1);
        else tx(0, out, n*4, 0);
        if (split_irq==3) {
            // A long TX handler can see the next RX in the same dispatch.
            banks^=3;
            rx(0,(uint8_t *)(jl_heap+2*n+(1-(banks&1))*n),n*4,1);
        }
        return;
    }
#endif
    if (banks && !drop_tx) tx(0, out, n*4, 0);
    if (banks) clock_ticks+=pair_skew;
    if (!drop_rx) rx(0, in, n*4 - (short_rx ? 4 : 0), 1);
    if (!banks) clock_ticks+=pair_skew;
    if (!banks && !drop_tx) tx(0, out, n*4, 0);
}
static uint32_t fm1_ticks(void)
{
    clock_ticks += 40;
    if (running && !masked && irqs && !no_events && (int32_t)(clock_ticks-next_event) >= 0) {
        next_event += period;
        fm1_irq_off();
        fm1_alnk0_irq();
        fm1_irq_on();
#ifdef MODEL_AFTER_AUDIO_IRQ
        MODEL_AFTER_AUDIO_IRQ();
#endif
#if COMPUTE_M7
        // Model a missed drain acknowledgement, only on the outgoing epoch.
        if (suppress_drain) dma.silent_banks=0;
#endif
        if (dma.silent_banks == 3 && !master.gain && !master.remaining) ++silence_checks;
    }
    return clock_ticks;
}

#if !COMPUTE_ADAPTIVE
static void test_selection(void)
{
    assert(select_mode(&raw_work) == -1);
    Workload w = {.compatible = (1u << MODE_COUNT) - 1};
    for (unsigned i = 0; i < MODE_COUNT; ++i) {
        w.shortest_ticks[i] = modes[i].period_ticks - 10;
        w.worst_ticks[i] = w.shortest_ticks[i] * 7 / 10;
    }
    assert(select_mode(&w) == 5);
    ++w.worst_ticks[5];
    assert(select_mode(&w) == 2);
    w.compatible = (1u << 3) | (1u << 4) | (1u << 5);
    assert(select_mode(&w) == 4);
    w.shortest_ticks[4] = 0;
    assert(select_mode(&w) == 3);
    w.worst_ticks[3] = 0;
    assert(select_mode(&w) < 0);
}

int main(void)
{
    test_selection();
#if COMPUTE_M3
    int32_t in[] = {0x7fffff, 0x800000, 0x123456, 0xffedcbaa}, out[4];
    Master unity = {.gain = GAIN_ONE};
    for (int id = 0; id < MODE_COUNT; ++id) {
        active_mode = id;
        dma.mode = &modes[id];
        assert(m3_available() == (id == 5));
        gate.enabled = 0;
        m3_transfer(&unity, in, out, 4);
        for (unsigned i = 0; i < 4; ++i) assert(out[i] == pcm24(in[i]));
    }
    assert(m3_admit(LOAD_GATE));
    m3_response[LOAD_GATE] = 5601;
    assert(!m3_admit(LOAD_GATE));
    assert(m3_admit(LOAD_TUNER));
    m3_response[LOAD_GATE] = 0;
    gate.enabled = 1;
    m3_transfer(&unity, in, out, 4);
    assert(out[0] > 0 && out[0] < in[0]);
    gate.enabled = 0;
    active_mode = -1;
#endif
    for (unsigned id = 0; id < MODE_COUNT; ++id) {
        unsigned next = bench_request(id, 80), prev = bench_request(id, 799);
        assert(modes[next].rate == modes[id].rate && next != id);
        assert(bench_request(next, 400) == id && bench_request(prev, 399) == id);
        assert(modes[bench_request(id, 800)].frames == modes[id].frames);
        assert(bench_request(bench_request(id, 1400), 800) == id);
        assert(bench_request(id, 79) == id && bench_request(id, 2000) == id);
    }
    master.position = 75;
    master.clipped = 1;
    require_drained = 1;
    for (unsigned i = 0; i < 120; ++i) {
        int id = i % MODE_COUNT;
        unsigned before = silence_checks;
        assert(activate_audio(id) && active_mode == id && !amp);
        assert(activate_audio(id) && silence_checks > before);
        assert(master.position == 75 && master.clipped && dma.silent_banks == 3);
        // Start the old epoch with a hot gain and an unmatched callback.
        uint32_t start = UINT32_MAX - 15;
        assert(!restore_output(start, start, master.position) && !amp);
        assert(!restore_output(start+10, start, master.position) && amp && !master.remaining);
        assert(!restore_output(start+29, start, master.position) && !master.remaining);
        assert(restore_output(start+30, start, master.position) && master.remaining==RAMP_FRAMES);
        for (unsigned j = 0; j < 12 * period / 40; ++j) fm1_ticks();
        assert(master.gain < GAIN_ONE && jl_heap[0] > 100000 && jl_heap[modes[id].words] > 100000);
        dma.pending[RX] = dma.base[RX];
    }
    assert(!activate_audio(MODE_COUNT) && active_mode == 5);
    require_drained = 0;
    fail_rate = 1;
    assert(!activate_audio(1) && active_mode == BASELINE && !amp && fallback_count == 1);
    short_arena = 1;
    stop_audio(); // next open reports a short arena
    assert(!activate_audio(2) && active_mode == BASELINE && !amp);
    fail_open = 2;
    assert(!activate_audio(3) && active_mode < 0 && !running && masked && !amp);
    Workload baseline = {.compatible = 1, .shortest_ticks = {34829}, .worst_ticks = {12000}};
    assert(activate_workload(&baseline) == 1 && active_mode == BASELINE);
    unsigned start_count = opens;
    assert(activate_workload(&raw_work) == -1 && active_mode == BASELINE && opens == start_count);
    no_events = 1;
    uint32_t begin = clock_ticks;
    assert(!activate_audio(1) && active_mode < 0 && masked);
    assert(clock_ticks - begin < 25000u * FM1_TICKS_PER_US);
    assert(stats[BASELINE].drain_timeouts == 1);
    assert(!dma.pending[RX] && !dma.pending[TX]);
    no_events = 0;
    assert(activate_audio(2));
    reclaim = 1;
    banks ^= 3;
    unsigned free_tx = 1 - ((banks >> 1) & 1u);
    fm1_irq_off();
    transmit(0, (uint8_t *)(jl_heap + free_tx * modes[2].words), modes[2].half_bytes, 0);
    fm1_irq_on();
    assert(stats[2].reclaimed == 1);
    stop_audio();
    reclaim = 0;
    fail_open = 1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "I2S open failed"));
    short_arena = 1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "DMA arena size"));
    assert(arena_mismatch[0] == 2044 && arena_mismatch[1] == 2048);
    fail_rate = 1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "Rate setup failed"));
    assert(!arena_mismatch[0] && !arena_mismatch[1]);
    no_events = 1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "No DMA callbacks"));
    no_events = 0;
    drop_tx = 1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "No TX callbacks"));
    drop_tx = 0;
    drop_rx = 1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "No RX callbacks"));
    drop_rx = 0;
    short_rx = 1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "DMA pointer or length"));
    assert(!running && masked && !amp);
    short_rx = 0;
    active_tx = 1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "Active DMA half"));
    assert(!running && masked && !amp);
    active_tx = 0;
    // A post-write sample alone must keep the original diagnostic.
    unsigned active=stats[BASELINE].active_reject, lost=stats[BASELINE].reclaimed;
    postwrite_only=1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "TX half reclaimed"));
    assert(stats[BASELINE].reclaimed>lost && stats[BASELINE].active_reject==active);
    postwrite_only=0;
    // Flipping the bank on every sync also invalidates the next callback.
    // That mixed failure must not qualify as pure TX startup pressure.
    lost=stats[BASELINE].reclaimed;
    reclaim = 1;
    assert(!activate_audio(BASELINE) && !strcmp(audio_stop_reason, "Active DMA half"));
    assert(stats[BASELINE].reclaimed>lost && stats[BASELINE].active_reject>active);
    reclaim = 0;
    assert(activate_audio(BASELINE) && !audio_stop_reason);
#if COMPUTE_M5
    assert(dma_meter.have_peak && dma_meter.have_gap && dma_meter.gap > 0);
    fm1_irq_off();
    split_irq = 1;
    fm1_alnk0_irq();
    assert(dma_meter.split_valid);
    uint32_t start = dma_meter.split_start;
    clock_ticks += 600;
    split_irq = 2;
    fm1_alnk0_irq();
    assert(!dma_meter.split_valid && dma_meter.peak >= 600);
    assert(dma_meter.last_service == dma_meter.last_end - start);
    split_irq = 1;
    fm1_alnk0_irq();
    dma_meter = (DmaMeter){.fault_base = dma.stats->faults};
    split_irq = 2;
    fm1_alnk0_irq();
    assert(!dma_meter.have_peak && !dma_meter.have_gap);
    split_irq = 0;
    fm1_alnk0_irq();
    assert(dma_meter.have_peak && !dma_meter.have_gap);
    reclaim = 1;
    fm1_alnk0_irq();
    assert(dma_meter.have_gap && dma_meter.gap == 0 && dma.stats->faults > dma_meter.fault_base);
    fm1_irq_on();
#endif
    stop_audio();
#if COMPUTE_M6
    reclaim = 0;
    assert(activate_audio(BOOT_MODE));
    master_ramp(&master, 75);
    for (unsigned j = 0; j < 12 * period / 40; ++j) fm1_ticks();
    require_drained = 1;
    int mode = store_pause_audio();
    assert(mode == BOOT_MODE && !amp && !running && masked);
    store_resume_audio(mode);
    assert(store_audio_restarted && running && !amp && active_mode == BOOT_MODE);
    require_drained = 0;
    recover_stalled_stream();
    assert(resume_mode == BOOT_MODE && !running && !amp);
    pair_skew = period / 2;
    clock_ticks += 1000000u * FM1_TICKS_PER_US;
    store_recover_audio();
    assert(resume_mode == BOOT_MODE && !running && !amp);
    assert(!strcmp(audio_stop_reason, "DMA pair timeout"));
    pair_skew = 0;
    clock_ticks += 1000000u * FM1_TICKS_PER_US;
    store_recover_audio();
    assert(resume_mode < 0 && active_mode == BOOT_MODE && !amp && dma.silent_banks == 3);
    stop_audio();
#endif
    assert(!heap_bytes && opens == closes && enable_checks >= 120);
    puts("PASS: qualification gate, 120 activations, silent rings, wrap, failures, bounded fallback and ownership diagnostics");
}
#endif
