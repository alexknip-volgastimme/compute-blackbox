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
    wet_fft_job=hd_real_fft(wet_fft_descriptor,buffer,HD_REAL_FFT2048_FORWARD);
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

// Separate host-owned scratch stays reserved even if the device times out.
// CPU1 runs the wet and phased callbacks in sequence. Neither CPU0's IRQ
// nor its foreground can take the accelerator while that worker runs.
static int32_t split_fft_buffer[LLFX_REAL_FFT256_WORDS] __attribute__((aligned(16)));

static __attribute__((noinline,section(".xip_cold"))) unsigned wet_fft_split_transform(int32_t *buffer,unsigned operation)
{
    if (wet_fft_buffer || wet_fft_failed) return LLFX_FFT_UNAVAILABLE;
    if (buffer!=split_fft_buffer ||
        (operation!=LLFX_FFT256_FORWARD && operation!=LLFX_FFT256_INVERSE))
        return LLFX_FFT_UNAVAILABLE;
    HdJob job=hd_real_fft(wet_fft_descriptor,buffer,hd_fft_config[3][1][operation==LLFX_FFT256_INVERSE]);
    unsigned status;
    do status=hd_poll_until(&job,40u*FM1_TICKS_PER_US); while (status==HD_WAIT);
    if (status==HD_DONE) return LLFX_FFT_READY;
    wet_fft_failed=1;
    return LLFX_FFT_UNAVAILABLE;
}

static __attribute__((noinline,section(".xip_cold"))) void wet_fft_split_prepare(const uint8_t *image,
                                                                                uint8_t *parameters)
{
    if (!fx_split_fft256(image)) return;
    static const LlfxWetPort fft={.fft_buffer=split_fft_buffer,.fft=wet_fft_split_transform};
    wet_fft_collect();
    const LlfxWetPort *port=wet_fft_buffer || wet_fft_failed ? NULL : &fft;
    memcpy(parameters+LLFX_WET_PORT_OFFSET,&port,sizeof port);
}
