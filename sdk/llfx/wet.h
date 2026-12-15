// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "aux_audio.h"

// ABI 1.4 async wet extensions. The port is valid only inside llfx_process.
enum { LLFX_REAL_FFT2048 = 2048, LLFX_REAL_FFT_WORDS = LLFX_REAL_FFT2048+2 };
enum { LLFX_FFT_READY, LLFX_FFT_PENDING, LLFX_FFT_BUSY, LLFX_FFT_UNAVAILABLE };
enum { LLFX_WET_PORT_OFFSET = LLFX_MIDI_PORT_BYTES, LLFX_ENVELOPE_FULL = 65535 };

typedef struct {
    // When non-null, write every frame, including zero for silence.
    uint16_t *envelope; // 0..65535 maps to 0..1
    int32_t *fft_buffer; // first 2050 words of instance state, 16-byte aligned
    unsigned (*fft)(int32_t *, unsigned submit);
} LlfxWetPort;

// Only modules declaring real_fft2048 or a duck control may read this port.
static inline const LlfxWetPort *llfx_wet_port(const uint8_t *parameters)
{
    const LlfxWetPort *port;
    __builtin_memcpy(&port,parameters+LLFX_WET_PORT_OFFSET,sizeof port);
    return port;
}

// Submit takes exclusive ownership until poll returns READY. The input is
// signed integer PCM with caller-chosen scaling. Output is the unnormalized
// spectrum in interleaved Re/Im order, including DC and Nyquist.
// BUSY leaves the input intact. UNAVAILABLE may leave it DMA-owned until reboot.
static inline unsigned llfx_real_fft2048(const LlfxWetPort *port,unsigned submit)
{
    return port && port->fft ? port->fft(port->fft_buffer,submit) : LLFX_FFT_UNAVAILABLE;
}
