// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

// ABI 1.3 SPL1. All addresses are native pi32v2 pointers. The host owns
// buffers and resource lifetimes. Modules retain only their private state.
typedef struct {
    const uint8_t *parameters; // little-endian u16 controls
    const void *resource;      // validated immutable asset for this block
    const void *constants;     // aligned package data
    const float *tail;         // aligned interleaved stereo return, or NULL
    uint32_t reset;            // start of a new head stream / resource
} LlfxHeadContext;

typedef struct {
    const uint8_t *parameters;
    const void *resource;
    const void *constants;
    const int32_t *input; // captured before the head processes it
    float *output;        // wet only, signed 24-bit PCM amplitude units
    uint32_t begin, end;  // consecutive half-open phase range
    uint32_t reset;       // discontinuity, applies at begin == 0
} LlfxTailJob;

typedef void LlfxHeadProcess(void *, const LlfxHeadContext *, int32_t *, unsigned);
typedef void LlfxTailProcess(void *, const LlfxTailJob *);
LlfxHeadProcess llfx_head;
LlfxTailProcess llfx_tail;

// SPL2 keeps the native SPL1 calling convention. The two entries agree
// on the contents of the messages. No CPU0 port pointers cross cores.
// NULL capture means CPU0-only operation. Initialize send at offset zero.
typedef struct {
    void *send;         // writable for this block, NULL for zero send bytes
    uint32_t offset;    // position of the current slice in the capture
} LlfxCapture;

static inline const LlfxCapture *llfx_capture(const LlfxHeadContext *ctx)
{
    return (const LlfxCapture *)ctx->resource;
}
// The complete result stays immutable for the playback block. It may be
// analysis, audio, or both. Index any audio with llfx_capture(ctx)->offset.
static inline const void *llfx_result(const LlfxHeadContext *ctx) { return ctx->tail; }
static inline const void *llfx_message(const LlfxTailJob *job) { return job->resource; }
static inline void *llfx_reply(const LlfxTailJob *job) { return job->output; }
