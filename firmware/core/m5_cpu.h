// SPDX-License-Identifier: GPL-3.0-only
// CPU0 has two sources: audio can preempt TIMER5. Charge nested time once.
#if COMPUTE_BLE
// Shared with the lower-priority radio IRQ. Keep counters in reserved BLE RAM.
volatile uint32_t cpu_audio_ticks __attribute__((section(".ble.report")));
volatile uint32_t cpu_timer_ticks __attribute__((section(".ble.report")));
#else
static volatile uint32_t cpu_audio_ticks, cpu_timer_ticks;
#endif
typedef struct { uint32_t tick, interrupts; } CpuStamp;
typedef struct { uint32_t start, idle; } CpuWindow;

// A higher-priority ALNK handler may land on either side of the timer read.
static inline __attribute__((always_inline)) CpuStamp cpu_audio_stamp(void)
{
    CpuStamp s;
    do {
        s.interrupts = cpu_audio_ticks;
        s.tick = fm1_ticks();
    } while (s.interrupts != cpu_audio_ticks);
    return s;
}

static CpuStamp cpu_stamp(void)
{
    fm1_irq_off();
    CpuStamp s = {fm1_ticks(), cpu_audio_ticks + cpu_timer_ticks};
    fm1_irq_on();
    return s;
}

static void cpu_idle_interval(CpuWindow *w, CpuStamp before, CpuStamp after)
{
    uint32_t span = after.tick - before.tick;
    uint32_t busy = after.interrupts - before.interrupts;
    if (span > busy) w->idle += span - busy;
}

static int cpu_read(CpuWindow *w, uint32_t now)
{
    uint32_t span = now - w->start;
    if (span < 1000000u * FM1_TICKS_PER_US) return -1;
    uint32_t busy = span > w->idle ? span - w->idle : 0;
    w->start = now;
    w->idle = 0;
    unsigned unit = span / 100;
    unsigned percent = busy / unit + (busy % unit >= unit / 2);
    return percent > 100 ? 100 : (int)percent;
}
