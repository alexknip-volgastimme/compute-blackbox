// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "aux_audio.h"

// ABI 1.4 async wet extensions. The port is valid only inside llfx_process.
enum { LLFX_REAL_FFT2048 = 2048, LLFX_REAL_FFT_WORDS = LLFX_REAL_FFT2048+2 };
enum { LLFX_REAL_FFT256_WORDS = 258, LLFX_FFT256_FORWARD = 2, LLFX_FFT256_INVERSE };
enum { LLFX_FFT_READY, LLFX_FFT_PENDING, LLFX_FFT_BUSY, LLFX_FFT_UNAVAILABLE };
enum { LLFX_WET_PORT_OFFSET = LLFX_MIDI_PORT_BYTES, LLFX_ENVELOPE_FULL = 65535 };

typedef struct {
    // Optional on older hosts. When supplied, write every frame (zero for silence).
    uint16_t *envelope; // 0..65535 maps to 0..1
    int32_t *fft_buffer; // aligned 2050-word wet prefix or host-owned 258-word SPL1 scratch
    unsigned (*fft)(int32_t *, unsigned submit);
} LlfxWetPort;

// Available to modules declaring real_fft2048, split_fft256 or an async duck control.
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

// SPL1 CPU1 only. A NULL port requests software fallback for this phase.
// Exclusive scratch is valid for this callback. Forward takes 256 signed
// samples and produces 129 complex bins. Inverse expects the same layout
// with imaginary DC and Nyquist set to zero, and normalizes by 1/256.
// Use block scaling to keep intermediate values inside signed 29-bit range.
// After failure do not access the scratch. Use the original software state.
static inline unsigned llfx_real_fft256(const LlfxWetPort *port,int inverse)
{
    return port->fft(port->fft_buffer,inverse ? LLFX_FFT256_INVERSE : LLFX_FFT256_FORWARD);
}
