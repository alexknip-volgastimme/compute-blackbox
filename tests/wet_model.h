// SPDX-License-Identifier: GPL-3.0-only
// A deterministic asynchronous worker. Only the test clock may complete a job.
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <assert.h>
static void (*pending)(uint32_t);
static unsigned argument, online = 1, completed;
static void worker_sync(void) { __asm__ volatile("" ::: "memory"); }
static int worker_online(void) { return online; }
static const char *worker_unavailable_reason(void) { return "CPU1 offline"; }
static int worker_busy(void) { return pending != 0; }
static int worker_submit(void (*fn)(uint32_t), unsigned arg)
{
    if (pending || !online) return 0;
    pending = fn;
    argument = arg;
    return 1;
}
static void run_job(void)
{
    if (!pending) return;
    pending(argument);
    pending = 0;
    ++completed;
}
// This entry is legal only after store_pause_audio has stopped the IRQ.
static unsigned foreground_waits;
static int fm1_cpu1_wait(void) { ++foreground_waits; run_job(); return 0; }
#ifdef TEST_SCHWARZLOCH
static unsigned run_worker_between_irqs;
#define MODEL_AFTER_AUDIO_IRQ() do { if (run_worker_between_irqs) run_job(); } while (0)
#endif
#define main adaptive_suite
#include "adaptive.c"
#undef main
