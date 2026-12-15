// SPDX-License-Identifier: GPL-3.0-only
// CPU1 owns the engine during wet callbacks. Foreground may collect only
// with audio IRQ masked and the worker idle, or with audio stopped.
#include "hardware_dsp_driver.h"

static int32_t *volatile wet_fft_buffer;
static uint32_t wet_fft_descriptor[4] __attribute__((aligned(16)));
static HdJob wet_fft_job;
static volatile unsigned wet_fft_failed;

static void wet_fft_collect(void)
{
    if (!wet_fft_buffer || wet_fft_failed) return;
    unsigned status=hd_poll(&wet_fft_job);
    if (status==HD_DONE) wet_fft_buffer=NULL;
    if (status==HD_TIMEOUT) wet_fft_failed=1;
}

static unsigned wet_fft_request(int32_t *buffer,unsigned submit)
{
    wet_fft_collect();
    if (wet_fft_failed) return LLFX_FFT_UNAVAILABLE;
    if (!submit) return buffer==wet_fft_buffer ? LLFX_FFT_PENDING : LLFX_FFT_READY;
    if (wet_fft_buffer) return LLFX_FFT_BUSY;

    wet_fft_buffer=buffer;
    wet_fft_job=hd_real_fft2048(wet_fft_descriptor,buffer);
    return LLFX_FFT_PENDING;
}

static void wet_fft_service(void)
{
    if (!wet_fft_buffer || wet_fft_failed) return;
    fm1_irq_off();
    if (!worker_busy()) wet_fft_collect();
    fm1_irq_on();
}

// Only the foreground admission transaction uses this, after stopping audio
// and joining CPU1. A timeout keeps the affected SRAM range leased.
static void wet_fft_drain(void)
{
    while (wet_fft_buffer && !wet_fft_failed) wet_fft_collect();
}

static unsigned wet_fft_reserved_prefix(const void *state)
{
    return state && state==(const void *)wet_fft_buffer ? sizeof(int32_t)*LLFX_REAL_FFT_WORDS : 0;
}
