// SPDX-License-Identifier: GPL-3.0-or-later
// Pitschmaschine SOLA runs. A head advances from the current DMA slice;
// neither the input history nor a correlation scan queues output frames.
#pragma once
#include "dsp.h"

#define POLY_PITCH_WIDTH (1400.f * (48000.f / 44100.f))
#define POLY_PITCH_INV_WIDTH (44100.f / (48000.f * 1400.f))

#ifndef PITCH_SEARCH_FRAMES
#define PITCH_SEARCH_FRAMES 512
#endif
enum { RING = 4096, MASK = RING - 1, WINDOW = 64, OFFSET = PITCH_SEARCH_FRAMES, RUN = 16 };
typedef struct {
    float ring[RING + WINDOW];
    unsigned write;
} History;
typedef struct {
    float phase, width, inc, offset[2], best_score;
    unsigned ref, candidate, step, best, limit, scan, pending, half;
    float dot, energy;
} Grain;

INLINE const float *correlation_end(const float *ring, unsigned capacity, unsigned at)
{
    // RING anchors can wrap unsigned. Other capacities use w + capacity
    // as their anchor, so a bounded offset needs at most one subtraction.
    if (capacity == RING) at &= MASK;
    else if (at >= capacity) at -= capacity;
    return ring + (at < WINDOW ? capacity + at : at);
}

// The reference stays in history for the entire search. Mirroring the wrap
// makes it contiguous for both strides without copying the reference again.
typedef struct { float dot, energy; } Correlation;

INLINE Correlation correlate(const Grain *s, const float *ring, unsigned capacity, int stride,
                             unsigned first, unsigned count, Correlation c)
{
    const float *ref = ring + s->ref - first;
    const float *q = correlation_end(ring, capacity, s->candidate - s->scan) - first;
#define TERM(j) do { float b = q[-(j)*stride]; c.dot += ref[-(j)*stride] * b; c.energy += b*b; } while (0)
#define FOUR(i) do { TERM(i); TERM(i+1); TERM(i+2); TERM(i+3); } while (0)
    FOUR(0); FOUR(4);
    if (count == 16) { FOUR(8); FOUR(12); }
#undef FOUR
#undef TERM
    return c;
}

INLINE void finish_candidate(Grain *s, Correlation c)
{
    float score = c.dot * __builtin_fabsf(c.dot) / c.energy;
    if (score > s->best_score) {
        s->best_score = score;
        s->best = s->scan;
    }
    s->scan += s->step;
    if (s->scan <= s->limit) return;
    if (s->step == 1) {
        s->step = 0;
        return;
    }
    s->step = 1;
    s->scan = s->best > 7 ? s->best - 7 : 0;
    s->limit = s->best + 7 < OFFSET ? s->best + 7 : OFFSET;
    s->best_score = -1.e30f;
}

// Default 65 coarse offsets take 44 frames, 201 take 134. Alternating
// the two halves of every third candidate bounds work to 24 products
// per frame. Up to 15 fine offsets take 30 more frames.
INLINE void align_work(Grain *s, const float *ring, unsigned capacity)
{
    const Correlation empty = {0.f, 1.e-9f};
    if (s->step == 8) {
        if (s->half) {
            Correlation c = {s->dot, s->energy};
            finish_candidate(s, correlate(s, ring, capacity, 4, 32, 8, c));
            s->half = 0;
            if (s->step == 8) finish_candidate(s, correlate(s, ring, capacity, 4, 0, 16, empty));
        } else {
            finish_candidate(s, correlate(s, ring, capacity, 4, 0, 16, empty));
            if (s->step == 8) {
                Correlation c = correlate(s, ring, capacity, 4, 0, 8, empty);
                s->dot = c.dot;
                s->energy = c.energy;
                s->half = 1;
            }
        }
    } else if (s->half) {
        Correlation c = {s->dot, s->energy};
        finish_candidate(s, correlate(s, ring, capacity, 2, 32, 16, c));
        s->half = 0;
    } else {
        Correlation c = correlate(s, ring, capacity, 2, 0, 16, empty);
        s->dot = c.dot;
        s->energy = c.energy;
        s->half = 1;
    }
}

INLINE float pitch_read(const History *h, unsigned w, float delay)
{
    unsigned n = (unsigned)delay, pos = (w - n) & MASK;
    float a = h->ring[pos], b = h->ring[(pos - 1) & MASK];
    return a + (delay - n) * (b - a);
}

typedef struct { float first, second, gain; } PitchHeads;

// One SOLA alignment can drive both channels of a stereo voice.
INLINE PitchHeads pitch_heads_ring(Grain *s, const float *ring, unsigned capacity, unsigned w,
                              float width, float inc)
{
    float phase = s->phase;
    float o0 = s->offset[0], o1 = s->offset[1];
    float a = wrap1(phase + inc);
    if ((phase < .5f) != (a < .5f)) {
        if (s->pending && !s->step) {
            if (__builtin_fabsf(phase - a) > .5f) o0 = s->best;
            else o1 = s->best;
        }
        s->step = s->pending = 0;
    }
    if (ring && !s->pending && inc != 0.f) {
        float half = a >= .5f ? a - .5f : a;
        float left = inc > 0.f ? .5f - half : half;
        if (left <= (OFFSET / 8 + 20) * __builtin_fabsf(inc)) {
            unsigned next = inc > 0.f ? a < .5f : a >= .5f;
            unsigned anchor = capacity == RING ? w : w + capacity;
            unsigned ref = anchor - (unsigned)(3.f + .5f * width + (next ? o0 : o1));
            s->ref = correlation_end(ring, capacity, ref) - ring;
            s->candidate = anchor - (unsigned)(3.f + (inc < 0.f ? width : 0.f));
            s->half = 0;
            s->step = 8;
            s->pending = 1;
            s->best = s->scan = 0;
            s->limit = OFFSET;
            s->best_score = -1.e30f;
        }
    }
    if (s->step) align_work(s, ring, capacity);
    float b = wrap1(a + .5f);
    float g = 16.f * (.5f * a) * (.5f - .5f * a);
    g *= g;
    s->phase = a;
    s->offset[0] = o0;
    s->offset[1] = o1;
    return (PitchHeads){3.f + a * width + o0, 3.f + b * width + o1, g};
}

INLINE PitchHeads pitch_heads(Grain *s, const History *h, unsigned w, float width, float inc)
{
    return pitch_heads_ring(s, h ? h->ring : 0, RING, w, width, inc);
}

// One pass per voice, like ps_voice_run. Keep phase, offsets and the glide
// in registers between samples.
INLINE void voice_run(Grain *s, const History *h, float *out, unsigned n,
                      float ratio, float target, float glide, float *end_ratio)
{
    unsigned w = h->write;
    float width = s->width, inc = s->inc;
    for (unsigned k = 0; k < n; ++k, w = (w + 1) & MASK) {
        if (end_ratio) {
            ratio += (target - ratio) * glide;
            inc = (1.f - ratio) * POLY_PITCH_INV_WIDTH;
        }
        PitchHeads heads = pitch_heads(s, h, w, width, inc);
        out[k] = pitch_read(h, w, heads.first) * heads.gain +
                 pitch_read(h, w, heads.second) * (1.f - heads.gain);
    }
    if (end_ratio) *end_ratio = ratio;
}
