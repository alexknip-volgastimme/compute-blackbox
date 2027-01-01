// SPDX-License-Identifier: GPL-3.0-only
#include <stdint.h>
#if COMPUTE_DUAL
// Keep the profile in SRAM even while the SFC is unavailable.
unsigned compute_modern;
#endif
#include "raw.h"
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#if COMPUTE_BLE
#include "fm1_exception_log.h"
#endif
#include "fm1_guard.h"
#include "fm1_adc.h"
#include "libc.c"
#include "display.h"
#include "lcd_value.h"
#include "build_id.h"
#include "version.h"
#include "iis.h"
#if COMPUTE_HWDSP
static uint8_t *hd_lease_start;
static unsigned hd_lease_size;
static volatile uint32_t hd_cpu1_ticks;
static unsigned hd_irq_track, hd_irq_peak, hd_irq_slack, hd_irq_last_end, hd_irq_have_end, hd_audio_epoch;
static void hd_irq_observe(unsigned elapsed, int paired, unsigned start, unsigned end,
                           unsigned period, int fault);
enum { HD_OP=65 };
static unsigned hd_exchange(const uint8_t *, unsigned, uint8_t *);
static int hd_isolated(void);
#endif
#if COMPUTE_M5
#include "m5_cpu.h"
#endif
#if COMPUTE_WET
#if FM1_CPU1_RECORD
#define FM1_CPU1_DIAG_STORAGE __attribute__((section(".cpu1_diag")))
#endif
#if COMPUTE_BLE
void bt_cpu_checkpoint(void);
#define FM1_CPU1_RETIRED() bt_cpu_checkpoint()
#endif
#include "fm1_cpu1.h"
static unsigned worker_started;
#define worker_sync fm1_cpu1_sync
static int worker_online(void) { return fm1_cpu1_on && !fm1_cpu1_fault.count && !fm1_cpu1_mb.rejected; }
#if COMPUTE_M7
#include "cpu1_diagnostics.h"
#endif
static int worker_busy(void)
{
    fm1_cpu1_sync();
    int busy = fm1_cpu1_on && fm1_cpu1_mb.request != fm1_cpu1_mb.complete;
    fm1_cpu1_sync();
    return busy;
}
// Single CPU0 dispatcher: call from the audio IRQ or with that IRQ masked.
static int worker_submit(fm1_cpu1_fn fn, unsigned arg)
{
    if (!worker_online() || !fm1_cpu1_run(fn, arg)) return 0;
    worker_started = fm1_ticks();
    return 1;
}
static void worker_health(void)
{
    fm1_irq_off();
    fm1_cpu1_check();
    if (worker_busy() && fm1_ticks()-worker_started > FM1_CPU1_TIMEOUT_US*FM1_TICKS_PER_US)
        fm1_cpu1_retire(FM1_CPU1_LATE);
    fm1_irq_on();
}
#endif
#if COMPUTE_BLE
#include "dma_diagnostic.h"
#endif
#include "audio.h"
static char *number(char *out, unsigned value);
#if COMPUTE_M3
#include "m3_audio.h"
#if COMPUTE_M5
#define FX_PROFILE_FEED() fm1_wdt_feed()
#define FX_CODE_SYNC() __asm__ volatile("csync" ::: "memory")
#define FX_BIND(code, size, offset) ((LlfxProcess *)((code) + (offset)))
#include "m5_runtime.h"
#endif
#include "m3_panel.h"
#if COMPUTE_M5
#if COMPUTE_M6
#include "m6_effects.h"
#endif
#include "m5_upload.h"
#if COMPUTE_M7
#include "m7_presets.h"
#include "midi_service.h"
#if COMPUTE_BLE
#include "ble_service.h"
#endif
#include "m8_chain.h"
#include "m7_exchange.h"
#include "m8_editor.h"
#include "m7_panel.h"
#endif
#endif
#endif

static volatile struct { uint32_t magic, pending, failed; } guard __attribute__((section(".noinit")));
static volatile struct { uint32_t magic, starts; } boot_log __attribute__((section(".noinit")));
#include "update.h"
#if COMPUTE_M7
#include "preset_clock.h"
#endif

static void fm1_fault(const fm1_crash_t *crash)
{
#if COMPUTE_BLE
    bt_cpu_checkpoint(); // Includes the fatal PC/SP before the boot loader can reuse SRAM.
#endif
    (void)crash; // Vector, PC and registers remain in the BSP .noinit crash record.
    mute_hardware();
    fm1_reboot();
}

static char *number(char *out, unsigned value)
{
    if (value >= 10) out = number(out, value / 10);
    *out++ = '0' + value % 10;
    *out = 0;
    return out;
}

// Show the observed and expected arena sizes from a failed allocation check.
static void hex_word(char *out, uint32_t word)
{
    for (int i = 7; i >= 0; --i) {
        out[i] = "0123456789ABCDEF"[word & 15];
        word >>= 4;
    }
}

static void render_master(unsigned position, int redraw)
{
    char line[20];
    char *end = number(line, position);
    *end++ = '%';
    *end = 0;
    static char percent[20], decibels[20];
    if (redraw) percent[0] = decibels[0] = 0;
    lcd_update_text(8, 67, line, percent, WHT, BLK, 2);
    if (!position) {
        lcd_update_text(8, 109, "MUTE", decibels, WHT, BLK, 1);
        return;
    }
    int db = master_db_tenths(position);
    line[0] = db < 0 ? '-' : '+';
    unsigned magnitude = db < 0 ? -db : db;
    end = number(line + 1, magnitude / 10);
    *end++ = '.';
    end = number(end, magnitude % 10);
    *end++ = ' ';
    *end++ = 'd';
    *end++ = 'B';
    *end = 0;
    lcd_update_text(8, 109, line, decibels, WHT, BLK, 1);
}

// Use a small ADC deadband around the previous bin to avoid chatter while
// retaining every integer setting, including unity. PA10 is ADC channel 2.
static unsigned knob_position(int sample, unsigned previous)
{
    int value = (sample - 12) * 100;
    if (value <= 0) return 0;
    if (value >= 99800) return 100;
    int distance = value - (int)previous * 998;
    if (distance >= -650 && distance <= 650) return previous;
    return (value + 499) / 998;
}

#if COMPUTE_M5
static int foreground_due(uint32_t serviced_ms)
{
    return usb_ms != serviced_ms || (sx_ready | usb.boot_request) ||
           (tuning && tuner_ready(&tuner));
}
#endif

#if COMPUTE_M7
#include "m8_ui.h"
#include "m8_panel_io.h"
#include "m8_screen.h"
#endif
#if COMPUTE_HWDSP
#include "hardware_dsp.h"
#endif

static __attribute__((minsize)) void run(void)
{
    gpio_direction_output(9, 0);
    lcd_init();
    lcd_rect(0, 0, 240, 240, BLK);
#if COMPUTE_M7
    FM1_PR(FM1_PC,FM1_DIR)|=1u<<9;
    FM1_PR(FM1_PC,FM1_DIE)&=~(1u<<9);
    FM1_PR(FM1_PC,FM1_PU)&=~(1u<<9);
    FM1_PR(FM1_PC,FM1_PD)&=~(1u<<9);
    // Keep the full package identity in the app for diagnostics.
    static const char identity[] __attribute__((used))="COMPUTE " COMPUTE_VERSION;
    const char *version_text=identity+sizeof("COMPUTE ")-1;
    int splash;

#else
    lcd_text(8, 3, "COMPUTE " COMPUTE_VERSION, YEL, BLK, 1);
    lcd_text(8, 25, BUILD_ID, WHT, BLK, 1);
    lcd_text(8, 47, "Master", WHT, BLK, 1);
#endif
#if !COMPUTE_M3
    lcd_text(8, 218, "HOME 2s: recovery", WHT, BLK, 1);
#endif
    unsigned home = 1u << 1;
    FM1_PR(FM1_PA, FM1_DIR) |= home | (1u << 10);
    FM1_PR(FM1_PA, FM1_DIE) |= home;
    FM1_PR(FM1_PA, FM1_PU) |= home;
    FM1_PR(FM1_PA, FM1_DIE) &= ~(1u << 10);
    FM1_PR(FM1_PA, FM1_PU) &= ~(1u << 10);
    FM1_PR(FM1_PA, FM1_PD) &= ~(1u << 10);

#if COMPUTE_M3
    panel_init();
#if COMPUTE_M7
    unsigned ladder_pins=(1u<<7)|(1u<<8);
    FM1_PR(FM1_PA,FM1_DIR)|=ladder_pins;
    FM1_PR(FM1_PA,FM1_DIE)&=~ladder_pins;
    FM1_PR(FM1_PA,FM1_PU)&=~ladder_pins;
    FM1_PR(FM1_PA,FM1_PD)&=~ladder_pins;
    leds_init();
#endif
#endif
#if COMPUTE_M4
    extern uint8_t _effect_storage[], _effect_storage_end[];
    const EffectBranch boot_route[2] = {{.gain = EFFECT_UNITY}, {0}};
    effect_route_prepare(&guitar_route, boot_route, _effect_storage,
                         (uintptr_t)_effect_storage_end - (uintptr_t)_effect_storage);
#endif
#if COMPUTE_BLE
    cpu_audio_ticks=cpu_timer_ticks=0;
    audio_phase=0;
    memset(&audio_faults,0,sizeof audio_faults);
#endif
    update_init();
    fm1_irq_enable_all();
#if COMPUTE_M6
#if COMPUTE_M7
    clock_inspect();
    master_eq_init();
    prefs_load();
    splash=logo_enabled;
    if (splash) wordmark_strip(0,LOGO_W,COMPUTE_YELLOW);
#if COMPUTE_BLE
    bt_settings_load(); // raw flash, before the audio scheduler can submit DSP work
#endif
    llp_boot_chain();
#else
    unsigned installed_size = store_boot_read();
#endif
#endif
    unsigned request = BASELINE;
#if COMPUTE_ADAPTIVE
#if !COMPUTE_M7
    store_boot_play(installed_size);
#endif
    if (active_mode < 0) fx_publish(&fx_live);
    if (active_mode >= 0) request = active_mode;
    unsigned shown_revision = ~0u;
#elif COMPUTE_BENCH
    request = BOOT_MODE;
#if !COMPUTE_M3
    unsigned home_down = 0;
#endif
    activate_audio(request);
#else
    // Original baseline remains the startup route until qualification exists.
    if (activate_workload(&raw_work) < 0) activate_audio(BASELINE);
    if (active_mode >= 0) request = (unsigned)active_mode;
#endif
#if COMPUTE_M6 && !COMPUTE_M7 && !COMPUTE_ADAPTIVE
    store_boot_play(installed_size);
#endif
#if COMPUTE_BLE
    bt_boot();
#endif
    uint32_t started = usb_ms;
#if COMPUTE_M7
    panel_default_page();
    uint32_t splash_at=started;
    uint32_t output_started=fm1_ticks();
    unsigned previous_phase=8;
    battery_at=started;
#endif
    int shown_mode = -2;
    unsigned position = 0, shown = 101, shown_clip = 2, last_status = 4;
#if !COMPUTE_M3
    uint32_t home_since = 0;
#endif
    uint32_t master_drawn_at = 0, previous_sample = 0, last_block = 0, last_progress = 0;
    int filtered = -1, audible = 0, seen_audio = 0;
#if COMPUTE_M3
    int seen_configured = -1;
#endif
#if COMPUTE_M5
    CpuWindow cpu_window = {.start = fm1_ticks()};
    uint32_t serviced_ms = usb_ms - 1;
    int shown_run_faults = 0;
#endif
    uint32_t displayed_faults = UINT32_MAX;
    for (;;) {
#if COMPUTE_M5
        // Idle polling yields immediately to incoming frames and a full tuner
        // window. Periodic foreground work is due on the existing 1 ms tick.
        if (!foreground_due(serviced_ms)) {
            CpuStamp idle_begin = cpu_stamp();
            while (!foreground_due(serviced_ms)) {}
            cpu_idle_interval(&cpu_window, idle_begin, cpu_stamp());
        }
        serviced_ms = usb_ms;
#if COMPUTE_WET
        worker_health();
#endif
#if FX_HARDWARE_FFT
        wet_fft_service();
#endif
        int load = cpu_read(&cpu_window, fm1_ticks());
        if (load >= 0 && (load != cpu0_percent || page == CPU_VIEW)) {
            cpu0_percent = load;
            if (page == PLAY || page == CPU_VIEW) panel_dirty = 1;
        }
#endif
        fm1_wdt_feed();
#if COMPUTE_LIB6
        maintenance_service();
#endif
        update_service();
#if COMPUTE_HWDSP
        hd_service();
        if (hd_isolated()) continue;
#endif
#if COMPUTE_M6
        store_recover_audio();
#endif
#if COMPUTE_ADAPTIVE
        adaptive_service();
#endif
#if COMPUTE_M7
        split_service();
        // A successful warm recall can ramp before the next 10 ms panel
        // poll. A second park to bind an IR replaces the restart marker.
        if (store_audio_restarted==STORE_AUDIO_RECALLED) fade_from_silence();
        llp_idle_service();
#endif
        uint32_t now = usb_ms;

#if !COMPUTE_M3
        if (FM1_PR(FM1_PA, FM1_IN) & home) {
#if COMPUTE_BENCH
            if (home_down) {
                unsigned next = bench_request(request, now - home_since);
                if (next != request) {
                    request = next;
                    if ((int)request != active_mode) {
                        activate_audio(request);
                        started = now = usb_ms;
                        audible = seen_audio = 0;
                        last_block = 0;
                        shown_mode = -2;
                    }
                }
            }
            home_down = 0;
#endif
            home_since = now;
        } else {
#if COMPUTE_BENCH
            home_down = 1;
#endif
            if (now - home_since >= 2000) recovery();
        }
#endif
#if COMPUTE_M3
        if (tuning && tuner_ready(&tuner)) {
            static volatile unsigned tuner_lag_max_ticks;
            unsigned begin = fm1_ticks();
            int ready = tuner_service(&tuner);
            unsigned elapsed = fm1_ticks() - begin;
            if (elapsed > tuner_lag_max_ticks) tuner_lag_max_ticks = elapsed;
            if (ready && (tuner.note != shown_note || tuner.cents != shown_cents))
                panel_dirty = 1;
        }
#endif
#if COMPUTE_M7
        panel_sample(now);
        // TIMER5 ticks can coalesce behind a long ALNK interrupt. Run the
        // output checks on each foreground pass during recovery, without
        // increasing the ADC, controls or display update rate.
        int panel_due=now-previous_sample>=10;
        if (!panel_due && !store_audio_restarted && (audible || active_mode<0)) continue;
        if (panel_due) {
            previous_sample=now;
            if (panel_poll()) recovery();
        }
#else
        if (now - previous_sample < 10) continue;
        previous_sample = now;
#if COMPUTE_M3
        if (panel_poll()) recovery();
#endif
#endif
#if COMPUTE_M6
        if (store_audio_restarted) {
#if COMPUTE_M7
            audible=store_audio_restarted==STORE_AUDIO_AUDIBLE;
            output_started=fm1_ticks();
#else
            audible=0;
#endif
            store_audio_restarted = 0;
            started = now = usb_ms;
            seen_audio = 0;
            last_block = 0;
        }
#endif
#if COMPUTE_M7
        int sample=panel_due ? panel_master_sample() : -1;
        if (panel_due && !splash) panel_lights(now);
#else
        (void)fm1_adc_read(2);
        int sample = fm1_adc_read(2);
#endif
        if (sample >= 0) {
            filtered = filtered < 0 ? sample * 8 : filtered + sample - filtered / 8;
            position = knob_position(filtered / 8, position);
        }

        // Foreground and ALNK run on the same core. No old block can publish
        // a clip between the new target and the clear or after this transaction.
        fm1_irq_off();
        int configured = active_mode >= 0;
        AudioStats *s = configured ? dma.stats : &stats[request];
        uint32_t blocks = s->transfers, faults = s->faults;
        if (audible) master_set(&master, position);
        else if (master.position != position) {
            master.position = position;
            master.clipped = 0;
        }
        unsigned clipped = master.clipped;
        fm1_irq_on();
        int progressed = blocks != last_block;
        if (progressed) {
            seen_audio = 1;
            last_progress = now;
            last_block = blocks;
        }
        int healthy = configured && seen_audio && now - last_progress < 40;
#if COMPUTE_M7
        if (healthy) clock_healthy();
#endif
        if (configured && !healthy && now - started >= 40) {
#if COMPUTE_M6
            recover_stalled_stream();
#else
            ++s->stalls;
            audio_stop_reason = "DMA stream stalled";
            stop_audio();
#endif
            configured = audible = 0;
        }
        if (!audible && healthy && progressed && filtered >= 0) {
#if COMPUTE_M7
            audible=restore_output_time(fm1_ticks(),output_started,position,AMP_TICKS_MS);
#else
            audible = restore_output(now, started, position);
#endif
        }
#if COMPUTE_M7
        // A CHAIN redraw can occupy a whole amp warm-up interval. Service
        // panel input and the normal health/settling checks before painting.
        if (!panel_due || (configured && !audible && !splash && now-started<50)) continue;
#endif
#if COMPUTE_ADAPTIVE
#if COMPUTE_M7
        if (splash) {
            if (now-splash_at<1250 && configured && !fallback_count && !adaptive_warning && !tap_mode) {
                previous_phase=startup_step(now-splash_at,previous_phase);
                continue;
            }
            if (!configured || (page!=PLAY && page!=CHAIN_VIEW)) {
                lcd_rect(0,24,240,216,BLK);
                lcd_text(8,25,version_text,YEL,BLK,1);
            }
            splash=0;
            panel_dirty=1;
            panel_lights(now);
        }
        status_bar(battery,active_mode,clipped,position,now);
        if ((configured || tap_mode
#if COMPUTE_BLE
             || bt.prompt || page==BT_VIEW || page==SETTINGS_HUB
#endif
             || page==LLP_VIEW || page==TUNER || page==SEQUENCE_VIEW || (page==CPU_VIEW && cpu_diag_page)) && ui_graphic(position,clipped,configured ? faults-dma_meter.fault_base : 0,now)) {
            if (guard.pending && now>=6000 && healthy) guard.failed=guard.pending=0;
            continue;
        }
        if (ui_screen) {
            ui_screen=0;
            lcd_rect(0,24,240,216,BLK);
            painted=~0u; panel_dirty=1; shown_mode=-2; last_status=~0u;
            displayed_faults=UINT32_MAX; shown_clip=2; shown=101;
        }
#endif
        if (shown_revision != adaptive_revision) {
            shown_mode = -2;
            panel_dirty = 1;
            shown_revision = adaptive_revision;
        }
#endif
        if (active_mode != shown_mode) {
            char line[32] = "DMA";
            lcd_rect(8, 154, 232, LCD_FONT_HEIGHT, BLK);
            if (configured) {
                char *end = number(line + 3, dma.mode->frames);
#if COMPUTE_ADAPTIVE
                const char *label = fixed_mode < 0 ? " MINIMAL" : " FIXED";
                while (*label) *end++ = *label++;
                if (dma.mode->frames == 8 || dma.mode->frames == 128) {
                    memcpy(end, " EXP", 5);
                } else *end = 0;
#else
                *end++ = ' ';
                number(end, dma.mode->rate);
#endif
                lcd_text(8, 154, line, WHT, BLK, 1);
            } else if (audio_stop_reason) {
                lcd_text(8, 154, audio_stop_reason, WHT, BLK, 1);
            }
            lcd_rect(8, 196, 232, LCD_FONT_HEIGHT, BLK);
            if (!configured && arena_mismatch[0] != arena_mismatch[1]) {
                char values[] = "00000000/00000000";
                hex_word(values, arena_mismatch[0]);
                hex_word(values + 9, arena_mismatch[1]);
                lcd_text(8, 196, values, YEL, BLK, 1);
            } else if (fallback_count) lcd_text(8, 196, "Fallback attempted", YEL, BLK, 1);
            shown_mode = active_mode;
        }
        unsigned status = !configured ? 0 : !healthy ? 3 : faults ? 1 : 2;
#if COMPUTE_M3
        if (status == 2 && m3_available()) {
            if (tuning) status = 5;
#if COMPUTE_M5
            else if (guitar_route.count && !reamp) status = 6;
#endif
            else if (gate.enabled) status = 4;
        }
        if (panel_dirty || configured != seen_configured) {
            panel_render(!configured || fallback_count);
            seen_configured = configured;
        }
#endif
        if (status != last_status) {
            lcd_rect(8, 132, 224, LCD_FONT_HEIGHT, BLK);
            static const char *const labels[] = {"Audio stopped", "DMA order fault", "RAW THRU", "Starting audio"
#if COMPUTE_M3
                , "Smart Gate ON", "Output muted"
#if COMPUTE_M5
                , "Effect route"
#endif
#endif
            };
            lcd_text(8, 132, labels[status], status == 2 ? GRN : YEL, BLK, 1);
            last_status = status;
        }
        char fault_line[24] = "Faults ";
        unsigned digits = 7;
#if COMPUTE_M5
        int run_faults = page == CPU_VIEW && configured;
        if (run_faults) {
            faults -= dma_meter.fault_base;
            memcpy(fault_line, "Run err ", 9);
            digits = 8;
        }
        int fault_page_changed = run_faults != shown_run_faults;
        shown_run_faults = run_faults;
#else
        int fault_page_changed = 0;
#endif
        if (fault_page_changed || faults != displayed_faults) {
            number(fault_line + digits, faults);
            lcd_rect(8, 175, 224, LCD_FONT_HEIGHT, BLK);
            lcd_text(8, 175, fault_line, WHT, BLK, 1);
            displayed_faults = faults;
        }
#if COMPUTE_M3
        if (page != PLAY) shown = 101;
        else
#endif
        if (position != shown && (shown == 101 || now - master_drawn_at >= 80)) {
            render_master(position, shown == 101);
            master_drawn_at = now;
            shown = position;
        }
        if (clipped != shown_clip) {
            lcd_rect(164, 69, 62, LCD_FONT_HEIGHT, clipped ? RED : BLK);
            if (clipped) lcd_text(171, 69, "CLIP", WHT, RED, 1);
            shown_clip = clipped;
        }
        if (guard.pending && now >= 6000 && healthy) guard.failed = guard.pending = 0;
    }
}

void fm1_cstart(void)
{
    extern uint32_t _rt_load[], _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
    uint32_t *dest, *src;
    fm1_cpu1_stop();
#if COMPUTE_BLE
    fm1_reset_reason();
    exception_log_boot(fm1_boot.p3_rst);
    dma_diag_boot(fm1_boot.p3_rst);
#if COMPUTE_SCALE_TRACE
    scale_trace_boot(fm1_boot.p3_rst);
#endif
    const unsigned p33=fm1_boot.p3_rst, soc=fm1_boot.rst_src, wdt=fm1_boot.wdt_con;
    if (bt_active_cookie==BT_ACTIVE_COOKIE) {
        bt_cpu_capture();
        bt_cpu.prior.reset_p33=p33;
        bt_cpu.prior.reset_soc=soc;
        bt_cpu.prior.watchdog=wdt;
    }
#endif
    fm1_time_init();
    if (boot_log.magic != 0x4d324254) {
        boot_log.starts = 0;
        boot_log.magic = 0x4d324254;
    }
    ++boot_log.starts;
    fm1_p33_write(0x94u, 0); // Disable stock long-press reset.
    fm1_wdt_arm(0x0d);
    if (guard.magic != 0x43505531 || guard.pending > 1 || guard.failed > 1) {
        guard.magic = 0x43505531;
        guard.failed = guard.pending = 0;
    }
    if (guard.pending && ++guard.failed >= 2) {
        guard.failed = guard.pending = 0;
        gpio_direction_output(9, 0);
        fm1_enter_uboot();
    }
    guard.pending = 1;
#if COMPUTE_BLE
    /* BlackBox_020 active supplies, with TIMER running and CPU1 held. */
    fm1_p33_or(FM1_P3_ANA_CON6, 0x08u);
    fm1_vdc14_raise(7u);
    fm1_p33_or(FM1_P3_ANA_CON9, 0x10u);
    fm1_sysvdd_raise(15u);
    fm1_power_stock();
#endif
    fm1_irq_init();
    for (dest = _bss_start; dest < _bss_end;) *dest++ = 0;
#if COMPUTE_M7
    // Volatile graph history, worker banks and instance descriptors live
    // outside BSS. Never carry a qualification or a veto across a reset.
    extern uint32_t _fx_states_start[], _fx_states_end[];
    for (dest = _fx_states_start; dest < _fx_states_end;) *dest++ = 0;
#endif
#if COMPUTE_DUAL
    // Native SPLs map the JLFS head to the same virtual address. Never
    // infer the profile from the USB client, BLE name or untrusted package.
    unsigned slot=*(const volatile uint32_t *)0x02000028u;
    if (slot!=0x4f740u && slot!=0x4d740u) fm1_enter_uboot();
    compute_modern=slot==0x4d740u;
#endif
    for (dest = _data_start, src = _data_load; dest < _data_end;) *dest++ = *src++;
    for (dest = _rt_start, src = _rt_load; dest < _rt_end;) *dest++ = *src++;
#if COMPUTE_LIB6
    // Before CPU1, USB or the panel can run, even if NOR probing fails.
    store_invalidate();
#endif
#if COMPUTE_BLE
    // Each boot starts with BLE off. A warm reset during a radio session
    // leaves a breadcrumb for the Bluetooth page.
    memset(&bt,0,sizeof bt);
    int interrupted=bt_active_cookie==BT_ACTIVE_COOKIE ? 1 : bt_active_cookie==BT_ROLLBACK_COOKIE ? 2 : 0;
    bt.failure=bt_radio_boot(interrupted);
    bt_active_cookie=0;
    bt_cpu.phase=bt_cpu.original=0;
    bt_cpu.baseline=fm1_crash.magic==FM1_CRASH_MAGIC ? fm1_crash.count : 0;
    fm1_boot.p3_rst=p33; fm1_boot.rst_src=soc; fm1_boot.wdt_con=wdt;
#endif
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS | FM1_GUARD_PC);
#if COMPUTE_WET
#if COMPUTE_M7
    extern uint32_t _cpu1_diag_start[], _cpu1_diag_end[];
    for (dest=_cpu1_diag_start; dest<_cpu1_diag_end;) *dest++=0;
#if COMPUTE_LIB6
    // Share one build identity with DMA hints. Avoid data-dependent
    // cold XIP table fetches before starting the second core.
    fm1_cpu1_bar_build(preset_hash(2166136261u,BUILD_ID,sizeof BUILD_ID-1));
#else
    fm1_cpu1_bar_build(fx_crc32((const uint8_t *)BUILD_ID,sizeof BUILD_ID-1));
#endif
#else
    fm1_cpu1_bar_build(0x57455431u);
#endif
#if COMPUTE_BLE
    // CPU1 is still held and its BSS has now been cleared.
    dma_mark_stack(fm1_cpu1_ustack, fm1_cpu1_sstack_top);
#endif
    fm1_cpu1_start();
#if FM1_CPU1_RECORD
    cpu1_boot=cpu1_snapshot();
#endif
#endif
    run();
}
