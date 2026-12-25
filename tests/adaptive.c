// SPDX-License-Identifier: GPL-3.0-only
// Drive production graph publication, ALNK startup/rollback and USB admission
// against the existing register models. Simulated ticks are test inputs.
#define _POSIX_C_SOURCE 200809L
#include <time.h>
#include <stdlib.h>
#include "activation.c"
#include "llfx.h"
extern LlfxProcess mistress_process, digital_delay_process;
static uint8_t delay_file[8192];
static unsigned delay_size;
static unsigned calls8, calls16, simulated_ticks, model_dsp_preemption;
static uint8_t mistress_file[16384];
static unsigned mistress_size;
static const uint8_t *fx_payload(const uint8_t *image);
#ifdef TEST_AMP_CHAIN
extern LlfxProcess ritmik_process;
static uint8_t amp_file[8192];
static unsigned amp_size, spike_on_dma8;
#endif
#if COMPUTE_M7
static unsigned probe_spikes;
#endif
static void counted_kentaur(void *state, const uint8_t *values, int32_t *pcm, unsigned n)
{
    assert(n == 8 || n == 16);
    if (n == 8) ++calls8;
    else ++calls16;
#if COMPUTE_M7
    if (active_mode==DMA48_8 && admission_frame>12200 && probe_spikes) {
        clock_ticks+=3550;
        --probe_spikes;
    }
#endif
#ifdef TEST_AMP_CHAIN
    if (n == 8 && active_mode == DMA48_8 && spike_on_dma8) {
        clock_ticks += spike_on_dma8;
        spike_on_dma8 = 0;
    }
#endif
    // The host timer delivers pending ALNK only when sampled with IRQs on.
    // Long foreground profiles must let the running stream preempt the DSP.
    if (model_dsp_preemption && irqs) fm1_ticks();
    clock_ticks += simulated_ticks;
    llfx_process(state, values, pcm, n);
}
#ifdef TEST_PITCH_CHAIN
extern LlfxProcess pitch_process, cab_open_process;
#ifdef TEST_POLYHARM
extern LlfxProcess polyharm_process;
static uint8_t harmony_image[16384];
static unsigned harmony_bytes, harmony_probe;
static void timed_harmony(void *state,const uint8_t *params,int32_t *pcm,unsigned frames)
{
    // cpu_stamp reads the model timer with IRQs masked. Advance the model once
    // inside the native DSP call so foreground profiling can be preempted.
    fm1_ticks();
    if (harmony_probe) {
        harmony_probe += frames;
        if ((harmony_probe & 127) < 16) clock_ticks += 600;
    }
    polyharm_process(state,params,pcm,frames);
}
#endif
static uint8_t pitch_image[8192], cab_image[16384];
static unsigned pitch_bytes, cab_bytes, probe_frames, probe_on;
static void timed_pitch(void *state, const uint8_t *p, int32_t *pcm, unsigned n)
{
    if (probe_on) {
        // Simulated late search, deliberately absent from the cold probe.
        probe_frames += n;
        if (probe_frames > 4096 && (probe_frames & 127) < 16) clock_ticks += 600;
        fm1_ticks(); // allow modeled ALNK preemption during the foreground probe
    }
    pitch_process(state, p, pcm, n);
}
#endif
#ifdef TEST_SCHWARZLOCH
extern LlfxProcess schwarzloch_process;
static uint8_t schwarzloch_file[8192];
static unsigned schwarzloch_size;
#endif
#if COMPUTE_M7
#define llfx_head midi_probe_head
#define llfx_tail midi_probe_tail
#define llfx_process midi_probe_process
#include "fixtures/midi/probe.c"
#undef llfx_process
#undef llfx_tail
#undef llfx_head
static uint8_t midi_probe_file[3][2048];
static unsigned midi_probe_size[3];
#ifdef TEST_LIVE_FOOT
extern LlfxProcess fluerescent_process;
static uint8_t fluerescent_file[16384];
static unsigned fluerescent_size;
#endif
#endif
#ifdef COMPUTE_SPL2_TEST
static uint8_t dma_probe_code[128];
static unsigned dma_probe_code_size;
#endif
static LlfxProcess *bind_native(const uint8_t *code, unsigned size, unsigned entry)
{
    assert(entry < size);
#ifdef COMPUTE_SPL2_TEST
    extern LlfxProcess dma_probe_process;
    // The test fixtures have no other entry and share one DSP body.
    if (size==dma_probe_code_size && !memcmp(code,dma_probe_code,size)) return dma_probe_process;
#endif
#if COMPUTE_M7
#ifdef TEST_LIVE_FOOT
    if (fluerescent_size && size+4==(unsigned)(fluerescent_file+fluerescent_size-fx_payload(fluerescent_file)) &&
        !memcmp(code,fx_payload(fluerescent_file),size)) return fluerescent_process;
#endif
    for (unsigned i=0;i<3;++i)
        if (midi_probe_size[i] && size+4==(unsigned)(midi_probe_file[i]+midi_probe_size[i]-fx_payload(midi_probe_file[i])) &&
            !memcmp(code,fx_payload(midi_probe_file[i]),size)) return midi_probe_process;
#endif
#ifdef TEST_SCHWARZLOCH
    if (schwarzloch_size && size+4 == (unsigned)(schwarzloch_file+schwarzloch_size-fx_payload(schwarzloch_file)) &&
        !memcmp(code,fx_payload(schwarzloch_file),size)) return schwarzloch_process;
#endif
    if (mistress_size && size+4 == (unsigned)(mistress_file+mistress_size-fx_payload(mistress_file)) && !memcmp(code,fx_payload(mistress_file),size))
        return mistress_process;
    if (delay_size && size+4 == (unsigned)(delay_file+delay_size-fx_payload(delay_file)) && !memcmp(code,fx_payload(delay_file),size))
        return digital_delay_process;
#ifdef TEST_AMP_CHAIN
    if (amp_size && size+4 == (unsigned)(amp_file+amp_size-fx_payload(amp_file)) &&
        !memcmp(code,fx_payload(amp_file),size))
        return ritmik_process;
#endif
#ifdef TEST_PITCH_CHAIN
#ifdef TEST_POLYHARM
    if (harmony_bytes && size+4==(unsigned)(harmony_image+harmony_bytes-fx_payload(harmony_image)) &&
        !memcmp(code,fx_payload(harmony_image),size)) return timed_harmony;
#endif
    if (pitch_bytes && size+4 == (unsigned)(pitch_image+pitch_bytes-fx_payload(pitch_image)) &&
        !memcmp(code,fx_payload(pitch_image),size)) return timed_pitch;
    if (cab_bytes && size+4 == (unsigned)(cab_image+cab_bytes-fx_payload(cab_image)) &&
        !memcmp(code,fx_payload(cab_image),size)) return cab_open_process;
#endif
    return counted_kentaur;
}
#ifndef FX_POOL_BYTES
#define FX_POOL_BYTES 86016
#endif
uint8_t _llfx_banks[FX_POOL_BYTES] __attribute__((aligned(16)));
#if defined(COMPUTE_CAB_TEST) || defined(COMPUTE_SPL2_TEST)
#include "split.h"
extern LlfxHeadProcess llfx_head;
extern LlfxTailProcess llfx_tail;
#define FX_BIND_HEAD llfx_head
#define FX_BIND_TAIL llfx_tail
#endif
#ifndef FX_BIND
#define FX_BIND bind_native
#endif
#define FX_CODE_SYNC() ((void)0)
// Exercise the paired firmware's DSP capabilities (including FFT and
// wet envelopes) with the historical host fixtures for the Flash directory.
#if defined(COMPUTE_SPL2_TEST) || defined(COMPUTE_CAB_TEST)
#define COMPUTE_UNIFIED 1
#endif
#include "../firmware/core/m5_runtime.h"
#if defined(COMPUTE_SPL2_TEST) || defined(COMPUTE_CAB_TEST)
#undef COMPUTE_UNIFIED
#define COMPUTE_UNIFIED 0
#endif
#if COMPUTE_M7
static unsigned clock_changes;
static void preset_clock_set(unsigned target)
{
    assert(active_mode<0 && !worker_busy() && (target==360 || target==396));
    clock_changes+=clock_domain!=target;
    clock_domain=clock_actual_mhz=target;
    clock_notice=0;
}
#endif
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#include "../firmware/hardware/bsp/usb.c"

enum { FM1_PA, FM1_PC, FM1_PH };
enum { FM1_DIR, FM1_DIE, FM1_PU, FM1_IN };
static unsigned gpio[3][4];
#define FM1_PR(port, reg) gpio[port][reg]
enum { LCD_FONT_HEIGHT = 20, BLK=0, WHT=0xffff, GRN=0x07e0, YEL=0xffe0 };
#define lcd_rect(x,y,w,h,color) ((void)(color))
#define lcd_text(x,y,s,fg,bg,scale) ((void)(y), (void)(s))
static char *number(char *out, unsigned n) { return out + sprintf(out, "%u", n); }
#if COMPUTE_M7
static unsigned lcd_waits, lcd_commands, lcd_last;
static void lspi_wait(void) { ++lcd_waits; }
static void lcd_cmd(uint8_t cmd,const uint8_t *data,uint32_t n)
{
    assert(lcd_waits==lcd_commands+1 && !data && !n);
    assert(cmd==(lcd_commands%2 ? 0x21 : 0x20));
    ++lcd_commands;
    lcd_last=cmd;
}
static int model_ext_ready;
#define external_midi_ready() model_ext_ready
#endif
#include "../firmware/core/m3_panel.h"
#include "m6_nor.h"
#include "../firmware/core/m5_upload.h"
#if COMPUTE_M7
#include "../firmware/core/m7_presets.h"
static void model_midi_reset(void) {live_fsw=recall_last=0; midi_global=midi_defaults; midi_saved=1;}
static int midi_save(void) {midi_saved=1; return 0;}
#include "../firmware/core/midi_service.h"
#include "../firmware/usb/midi_transport.h"
#include "../firmware/core/m8_chain.h"
#include "../firmware/core/m7_exchange.h"
#include "../firmware/core/m8_editor.h"
#include "../firmware/core/m7_panel.h"
#endif

static uint32_t ota_crc16(const uint8_t *bytes, uint32_t size, uint32_t crc)
{
    while (size--) {
        crc ^= (unsigned)*bytes++ << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = ((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0)) & 0xffff;
    }
    return crc;
}

static void run_periods(unsigned periods)
{
    unsigned begin = clock_ticks;
    while (clock_ticks - begin < periods * period) fm1_ticks();
}

static void mode_is(unsigned frames)
{
    assert(irqs && running && !masked && m3_available() && dma.mode->frames == frames);
}

static uint64_t elapsed_ns(void)
{
    struct timespec t;
    assert(!clock_gettime(CLOCK_MONOTONIC_RAW, &t));
    return 1000000000ull*t.tv_sec + t.tv_nsec;
}

// Identical stereo input and control changes for two independent executions.
// Capture individual callback wall times on the host, outside the register clock.
static int order_times(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static void compare_route(const char *name)
{
    enum { BLOCKS = 2048 };
    printf("%s MINIMAL DMA%u estimated spare %u%%\n", name, dma.mode->frames, adaptive_headroom);
    static int32_t ref[BLOCKS][32], input[BLOCKS][32];
    static FxInstance saved[FX_BANKS], final[FX_BANKS];
    memcpy(saved, fx_instances, sizeof saved);
    static uint8_t saved_state[FX_STATE], final_state[FX_STATE];
    memcpy(saved_state, fx_state_pool, FX_STATE);
    uint32_t seed = 12;
    for (unsigned i = 0; i < BLOCKS; ++i)
        for (unsigned j = 0; j < 32; ++j) {
            seed = 1664525u*seed + 1013904223u;
            input[i][j] = (int)(seed >> 8) - 8388608;
        }
    for (unsigned trial = 0; trial < 2; ++trial) {
        unsigned frames = trial ? 8 : 16;
        assert(set_latency(trial ? DMA48_8 : DMA48_16, 80) == FX_OK);
        mode_is(frames);
        memcpy(fx_instances, saved, sizeof saved);
        memcpy(fx_state_pool, saved_state, FX_STATE);
        Master master_ref = {.gain = GAIN_ONE};
        uint64_t samples[2*BLOCKS];
        unsigned count = 0;
        for (unsigned i = 0; i < BLOCKS; ++i) {
            if (!(i % 239))
                for (unsigned slot = 0; slot < FX_SLOTS; ++slot)
                    if (fx_live.slot[slot]) {
                        FxInstance *inst = fx_live.slot[slot];
                        FxControl c = fx_control(inst->image, 0);
                        fx_put(inst->image, inst->value, 0, c.min + (i+slot)%(c.max-c.min+1));
                    }
            int32_t out[32];
            for (unsigned j = 0; j < 32; j += 2*frames) {
                uint64_t start = elapsed_ns();
                m3_transfer(&master_ref, input[i]+j, out+j, frames*2);
                uint64_t duration = elapsed_ns()-start;
                samples[count++] = duration;
            }
            if (trial) assert(!memcmp(ref[i], out, sizeof out));
            else memcpy(ref[i], out, sizeof out);
        }
        if (trial) assert(!memcmp(final, fx_instances, sizeof final));
        else memcpy(final, fx_instances, sizeof final);
        if (trial) assert(!memcmp(final_state, fx_state_pool, FX_STATE));
        else memcpy(final_state, fx_state_pool, FX_STATE);
        double deadline = frames*1e9/48000;
        qsort(samples, count, sizeof samples[0], order_times);
        uint64_t peak = samples[count-1];
        printf("%s DMA%u: host p99 %.3f us, peak %.3f us, load %.2f%%, spare %.3f us\n",
               name, frames, samples[(count*99-1)/100]/1000., peak/1000.,
               peak*100/deadline, (deadline-peak)/1000.);
    }
    memcpy(fx_instances, saved, sizeof saved);
    memcpy(fx_state_pool, saved_state, FX_STATE);
    assert(set_latency(-1, 80) == FX_OK);
}
// Compare one actual DMA half with immediately consecutive eight-frame calls,
// including parallel scratch reuse and all delay history.
static void check_half(void)
{
    FxInstance before[FX_BANKS], after[FX_BANKS];
    unsigned words = dma.mode->words;
    int32_t input[2*MAX_FRAMES] = {0}, ref[2*MAX_FRAMES], out[2*MAX_FRAMES];
    Master master_ref = {.gain = GAIN_ONE};
    for (unsigned i = 0; i < words; ++i) input[i] = pcm24(i*108237u);
    static uint8_t saved[FX_STATE], end[FX_STATE];
    memcpy(saved, fx_state_pool, FX_STATE);
    memcpy(before, fx_instances, sizeof before);
    m3_transfer(&master_ref, input, ref, words);
    memcpy(end, fx_state_pool, FX_STATE);
    memcpy(fx_state_pool, saved, FX_STATE);
    memcpy(after, fx_instances, sizeof after);
    memcpy(fx_instances, before, sizeof before);
    for (unsigned i = 0; i < words; i += 16)
        m3_transfer(&master_ref, input+i, out+i, 16);
    assert(!memcmp(end, fx_state_pool, FX_STATE));
    assert(!memcmp(out, ref, words*sizeof *out) && !memcmp(after, fx_instances, sizeof after));
}

static unsigned set_interface(unsigned interface, unsigned on)
{
    const uint8_t setup[8] = {1, 11, on, 0, interface, 0, 0, 0};
    memcpy(ep0buf, setup, sizeof setup);
    endpoint_regs[0][1] = 1;
    ep0_service();
    return endpoint_regs[0][1];
}

static unsigned read_file(const char *path, uint8_t *data, unsigned capacity)
{
    FILE *fp = fopen(path, "rb");
    assert(fp);
    unsigned n = fread(data, 1, capacity, fp);
    assert(feof(fp) && !fclose(fp));
    return n;
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    delay_size = read_file(argv[3], delay_file, sizeof delay_file);
    mistress_size = read_file(argv[2], mistress_file, sizeof mistress_file);
    unsigned n = read_file(argv[1], fx_transfer, sizeof fx_transfer);
    require_drained = 1;
    assert(fixed_mode < 0 && dsp_limit == 80);
    assert(fx_publish(&fx_live) == FX_OK);
    mode_is(8);
    memset(nor, 0xff, sizeof nor);
    store_supported = 1;
    assert(!store_edit(fx_u32(fx_transfer+12), fx_transfer, n, 0));
    assert(store_pause_audio() == DMA48_8);
    fx_live = (FxSetup){0};
    guitar_route = (EffectRoute){0};
    memset(fx_transfer, 0, sizeof fx_transfer);
#if COMPUTE_M7
    store_ready=0;
    assert(!llp_boot_chain() && store_ready && !fx_live.slot[0]);
    assert(!store_activate(library.entries[0].id,library.entries[0].generation,0,0));
#else
    assert(store_boot_read() == n);
    store_boot_play(n);
#endif
    mode_is(8);
    compare_route("KENTAUR");
    assert(!fx_install(fx_transfer, n, 1, 0));
    compare_route("KENTAUR x2 serial");
    assert(!fx_install(fx_transfer, n, 1, 1));
    compare_route("KENTAUR x2 parallel");

    FxSetup empty = {0};
    assert(!fx_publish(&empty));
    assert(!store_edit(fx_u32(mistress_file+12), mistress_file, mistress_size, 0));
    compare_route("MISTRESS");
    assert(!fx_install(fx_transfer, n, 0, 0));
    assert(!fx_install(mistress_file, mistress_size, 1, 0));
    compare_route("KENTAUR + MISTRESS serial");
    assert(!fx_install(mistress_file, mistress_size, 1, 1));
    compare_route("KENTAUR + MISTRESS parallel");
    assert(!fx_publish(&empty));
    assert(!fx_install(delay_file, delay_size, 0, 0));
    compare_route("DIGITAL DELAY");
    // Start the one-click upload from a different route. No part of a bad
    // bundle may publish; the valid transaction can lose its final ACK.
    FxInstance *original_delay = fx_live.slot[0];
    uint8_t bundle[16000];
    memcpy(bundle, fx_transfer, n);
    memcpy(bundle+n, mistress_file, mistress_size);
    memcpy(bundle+n+mistress_size, delay_file, delay_size);
    unsigned total = n+mistress_size+delay_size;
    assert(fx_serial(bundle, total-1) == FX_FORMAT && fx_live.enabled == 1);
    assert(!set_latency(DMA48_8, 65));
    assert(!fx_serial(bundle, total) && fx_live.enabled == 7 && adaptive_warning);
    mode_is(8);
    assert(!set_latency(-1, 80));
    uint8_t req[263] = {FX_BEGIN, 9};
    req[5] = total; req[6] = total >> 8;
    assert(!fx_request(req, 9));
    for (unsigned pos = 0; pos < total;) {
        unsigned count = total-pos > 256 ? 256 : total-pos;
        req[0] = FX_WRITE; req[5] = pos; req[6] = pos >> 8;
        memcpy(req+7, bundle+pos, count);
        assert(!fx_request(req, count+7));
        pos += count;
    }
    req[0] = FX_SERIAL; req[5] = total; req[6] = total >> 8;
    assert(!fx_request(req, 7) && !fx_request(req, 7));
    assert(guitar_route.count == 3 && !fx_live.parallel && fx_live.enabled == 7);
    assert(fx_u32(fx_live.slot[0]->image+12) == fx_u32(bundle+12));
    assert(fx_u32(fx_live.slot[1]->image+12) == fx_u32(mistress_file+12));
    FxInstance *delay = fx_live.slot[2];
    assert(delay == original_delay);
    assert(fx_u32(delay->image+12) == fx_u32(delay_file+12));
    assert(fx_install(delay_file, delay_size, 3, 0) == FX_STATE_RAM);
    assert(fx_install(mistress_file, mistress_size, 1, 1) == FX_PARALLEL);
    compare_route("KENTAUR + MISTRESS + DIGITAL DELAY serial");
    // GPIO Shift is sampled when the detent completes. Release before poll.
    panel_effect_open(2);
    panel_push();
    assert(fx_get(delay,0) == 363);
    for (unsigned fast = 0; fast <= 1; ++fast) {
        const unsigned detent[] = {1,3,2,0};
        gpio[FM1_PH][FM1_IN] = fast ? PH_MOD : 0;
        for (unsigned k = 0; k < 4; ++k) {
            gpio[FM1_PC][FM1_IN] = detent[k];
            panel_encoder_tick();
        }
        gpio[FM1_PH][FM1_IN] = 0;
        panel_poll();
        assert(fx_get(delay,0) == (fast ? 414 : 364));
    }
    panel_adjust(-1,1);
    assert(fx_get(delay,0) == 364);
    for (unsigned i = 0; i < 48; ++i) panel_adjust(1,1);
    assert(fx_get(delay,0) == 2000);
    panel_push(); panel_turn(1); panel_push();
    panel_adjust(-1,1);
    assert(fx_get(delay,1) == 20);
    assert(!fx_publish(&empty));
    // Sparse, longer serial routes and high-numbered slots use the same path.
    assert(!set_latency(DMA48_64,90));
    for (unsigned i = 0; i < 4; ++i)
        assert(!fx_install(bundle,n, i == 3 ? FX_SLOTS-1 : i, 0));
    assert(guitar_route.count == 4);
    assert(!fx_publish(&empty));
    assert(!set_latency(-1,80));
    assert(!fx_install(bundle, n, 0, 0));
    assert(!fx_install(mistress_file, mistress_size, 1, 1));
    FxInstance *first = fx_live.slot[0], *second = fx_live.slot[1];
    memcpy(fx_transfer, bundle, n);
    first->value[0] = 62;
    service = LATENCY_SERVICE;
    page = PLAY;
    panel_push();
    assert(field == LATENCY_MODE && !strcmp(panel_value(), "MINIMAL"));
    panel_push();
    panel_turn(1);
    assert(fixed_mode < 0 && !strcmp(panel_value(), "FIXED 8"));
    panel_push();
    panel_turn(1);
    assert(field == DSP_LIMIT && !strcmp(panel_value(), "80%"));
    panel_push();
    for (int i = 0; i < 32; ++i) panel_turn(-1);
    assert(!strcmp(panel_value(), "50%"));
    panel_push();
    assert(dsp_limit == 50 && adaptive_warning && !strcmp(adaptive_reason, "DSP LIMIT exceeded"));
    for (unsigned i = 1; i <= 5; ++i) {
        assert(!set_latency(latency_modes[i], 80));
        mode_is(modes[latency_modes[i]].frames);
        check_half();
        unsigned n8 = calls8, n16 = calls16;
        run_periods(1);
        assert(calls8-n8 == (i == 1));
        assert(calls16-n16 == (i == 1 ? 0 : dma.mode->frames / 16));
        assert(fx_live.slot[0] == first && fx_live.slot[1] == second && first->value[0] == 62);
    }
    // Current KENTAUR and MISTRESS have 30 us floors at DMA8. With
    // 47.5 us of route/IRQ overhead the modeled boundary is 64.5%.
    assert(!set_latency(DMA48_8, 50));
    mode_is(8);
    assert(fixed_mode == DMA48_8 && dsp_limit == 50 && adaptive_warning);
    assert(!set_latency(DMA48_8, 64) && adaptive_warning);
    assert(!set_latency(DMA48_8, 65) && !adaptive_warning);
    mode_is(8);
    assert(!fx_toggle(1));
    assert(!set_latency(DMA48_8, 50));
    assert(!fx_toggle(1) && fx_live.enabled == 3 && adaptive_warning);
    unsigned steady = opens;
    simulated_ticks = 2500;
    run_periods(5);
    simulated_ticks = 0;
    adaptive_service();
    assert(opens == steady && adaptive_warning && fixed_mode == DMA48_8);
    assert(!set_latency(DMA48_8, 90));
    assert(!set_latency(-1, 80));

    usb.up = usb.config = 1;
    uac_defaults();
    assert(set_interface(UAC_AS_IF, 1) == 0x48);
    adaptive_service();
    assert(set_interface(UAC_ASO_IF, 1) == 0x48); // duplex fits the new MINIMAL budget
    adaptive_service();
    mode_is(8);
    assert(set_interface(UAC_ASO_IF, 0) == 0x48);
    assert(set_interface(UAC_AS_IF, 0) == 0x48);
    assert(!set_latency(DMA48_32, 80));
    assert(set_interface(UAC_AS_IF, 1) == 0x48);
    assert(set_interface(UAC_ASO_IF, 1) == 0x48);
    adaptive_service();
    assert(!set_latency(-1, 80)); // both directions pin MINIMAL at DMA32
    steady = opens;
    assert(!fx_toggle(1));
    assert(!set_latency(-1, 80));
    mode_is(32);
    common_regs[S_FRAME1] = 1;
    for (unsigned j = 0; j < 20; ++j) usb_poll();
    for (unsigned i = 1; i <= 52; ++i) {
        run_periods(15);
        unsigned sof = 1+i*10;
        common_regs[S_FRAME1] = sof & 255;
        common_regs[S_FRAME2] = sof >> 8;
        for (unsigned j = 0; j < 20; ++j) {
            endpoint_regs[4][1] = 0;
            usb_poll();
        }
    }
    assert(usb_audio.clock.observed_frames == 24960 && usb_audio.clock.observed_ms == 520);
    short_rx = 1;
    run_periods(4);
    short_rx = 0;
    adaptive_service();
    assert(opens == steady && running && adaptive_warning);
    assert(set_interface(UAC_AS_IF, 0) == 0x48 && set_interface(UAC_ASO_IF, 0) == 0x48);
    adaptive_service();
    assert(!fx_publish(&empty));
    mode_is(8);

    // Repeated faults outside USB request one larger mode. A single bad IRQ
    // followed by clean blocks must never trigger a switch.
    fx_publish(&empty);
    short_rx = 1;
    run_periods(1);
    short_rx = 0;
    run_periods(40);
    adaptive_service();
    mode_is(8);
    short_rx = 1;
    run_periods(4);
    short_rx = 0;
    adaptive_service();
    mode_is(16);
    assert(!set_latency(DMA48_8, 80));
    mode_is(8);
    assert(adaptive_warning && !strcmp(adaptive_reason, "DMA faults"));
    assert(!set_latency(-1, 80));
    mode_is(16);
    fail_open = 1;
    assert(set_latency(DMA48_128, 80) == FX_MODE && fixed_mode < 0);
    mode_is(16);
    FxSetup heavy = {.slot = {first}, .enabled = 1};
    first->ticks8 = 180 * FM1_TICKS_PER_US;
    // At DMA16 the graph needs 270 us of 333 us, between the old and new ceilings.
    first->ticks16 = 200 * FM1_TICKS_PER_US;
    assert(!fx_publish(&heavy));
    mode_is(16);
    // The isolated probe no longer forces a jump past 16. Exhaust its
    // running budget first, then check the larger sizes' regular limits.
    first->ticks16 = 235 * FM1_TICKS_PER_US;
    assert(!fx_publish(&heavy));
    mode_is(16);
    dma_meter.block_window = period;
    dma_meter.previous_service = period;
    for (unsigned i=0; i<3; ++i) adaptive_observe(period,1,0);
    adaptive_service();
    const unsigned cost[] = {235, 243, 246};
    for (unsigned i = 0; i < 3; ++i) {
        first->ticks16 = cost[i] * FM1_TICKS_PER_US;
        assert(!fx_publish(&heavy));
        mode_is(32u << i);
    }
    first->ticks16 = 249 * FM1_TICKS_PER_US;
    assert(fx_publish(&heavy) == FX_MODE && fx_live.slot[0] == first);
    assert(!set_latency(DMA48_8, 90));
    mode_is(8);
    assert(adaptive_warning && adaptive_headroom == 0 && !strcmp(adaptive_reason, "DSP LIMIT exceeded"));
    assert(!fx_publish(&empty));
    assert(!store_edit(fx_u32(delay_file+12), delay_file, delay_size, 0));
    assert(!fx_publish(&empty));
    for (unsigned i = 0; i < STORE_SLOTS; ++i) {
        const StoreEntry *entry = &library.entries[i];
        if (entry->id == fx_u32(delay_file+12))
            assert(!store_activate(entry->id, entry->generation, 2, 0));
    }
    assert(fx_live.slot[2] && fx_get(fx_live.slot[2], 0) == 363);
    // A changed service mask requires a different DMA. Fail its first open
    // and verify the old graph keeps playing until the unchanged request retries.
    assert(!fx_publish(&empty) && !set_latency(-1,80));
    int old_mode=active_mode;
    unsigned old_services=adaptive_services;
    gate.enabled=!gate.enabled;
    unsigned wanted=requested_services();
    assert(wanted!=old_services);
    GraphKey pending_key=graph_key(&empty,wanted);
    GraphTiming *pending=timing_for(&pending_key);
    pending->faults=1u<<old_mode;
    fail_open=1;
    adaptive_service();
    assert(running && active_mode==old_mode && adaptive_services==old_services && !fail_open);
    assert(!strcmp(adaptive_reason,"I2S open failed"));
    unsigned rolled_back=opens;
    adaptive_service();
    assert(opens==rolled_back && adaptive_services==old_services);
    run_periods(SERVICE_RETRY_TICKS/period+2);
    adaptive_service();
    assert(running && active_mode!=old_mode && adaptive_services==wanted);

    // Keep a committed Flash result distinct from a failed audio resume.
    old_mode=active_mode;
    fail_open=2;
    assert(store_edit(fx_u32(delay_file+12),delay_file,delay_size,0)==FX_MODE);
    assert(!running && active_mode==-1 && !store_audio_restarted);
    assert(!strcmp(audio_stop_reason,"I2S open failed"));
    store_recover_audio();
    assert(!running);
    clock_ticks+=1000000u*FM1_TICKS_PER_US;
    store_recover_audio();
    assert(running && store_audio_restarted && active_mode==old_mode && !audio_stop_reason);
    assert(drain_and_stop() && opens == closes && !heap_bytes);
    puts("PASS: DMA8..128, graph and flash restore, fixed limits, USB pin and clock, rollback, PCM and private state");
    return 0;
}
