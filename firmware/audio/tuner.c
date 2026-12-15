// SPDX-License-Identifier: GPL-3.0-only
#include "raw.h"
#include "tuner.h"

// Average four 48 kHz RAW INPUT samples for one
// 12 kHz analysis sample. Select the stronger stereo slot before decimation.
void tuner_tap(Tuner *t, const int32_t *rx, unsigned frames)
{
    unsigned n = t->count;
    if (n == TUNE_BASS_WINDOW) return;
    for (; frames >= 4 && n < TUNE_BASS_WINDOW; frames -= 4, rx += 8) {
        int32_t l = 0, r = 0;
        for (unsigned j = 0; j < 4; ++j) {
            l += pcm24(rx[2*j]);
            r += pcm24(rx[2*j+1]);
        }
        int32_t v = (l < 0 ? -l : l) >= (r < 0 ? -r : r) ? l : r;
        t->window[n++] = (v + (v<0 ? 1023 : 0)) >> 10;
    }
    __asm__ volatile("" ::: "memory");
    t->count = n;
}

static void set_pitch(Tuner *t, float hz)
{
    float ref = TUNE_A4_DEFAULT + t->reference_offset;
    int note = 69;
    const float step = 1.059463094f, half = 1.029302237f;
    float ratio = hz / ref;
    while (ratio > half) { ratio *= 1.f/step; ++note; }
    while (ratio * half < 1.f) { ratio *= step; --note; }
    // Second-order log expansion on +/- half a semitone.
    float delta = ratio - 1.f;
    float cents = 1731.234f * delta * (1.f - .5f * delta);
    t->note = note;
    t->cents = (int)(cents + (cents < 0 ? -.5f : .5f));
}

// Fractional offset of a local minimum, bounded to half a sample.
static float interpolate(float left, float curve, float right)
{
    return curve > 0.f ? .5f * (left - right) / curve : 0.f;
}

int tuner_ready(const Tuner *t)
{
    return t->count > TUNE_COMPARE + t->lag;
}

// One YIN difference lag per foreground call keeps the panel and updater responsive.
int tuner_service(Tuner *t)
{
    if (!tuner_ready(t)) return 0;
    // The producer only appends beyond the published prefix on CPU0.
    __asm__ volatile("" ::: "memory");
    unsigned lag = ++t->lag;
    float difference = 0;
    // Compare half the samples across the full span. Changing parity
    // avoids sampling a strong partial at a fixed phase near 3 kHz.
    // The lag resolution remains one sample at 12 kHz.
    for (unsigned i=0; i<TUNE_COMPARE; i+=2) {
        unsigned j=i + ((i>>6)&1);
        float d = t->window[j] - t->window[j + lag];
        difference += d*d;
    }
    unsigned minimum = t->before >= t->previous && difference >= t->previous;
    if (!t->multiple) {
        // At a minimum, sum covers lags through lag-1. Compare CMND
        // without dividing on every slice. Very short periods can have a
        // shallow sampled minimum and still interpolate to a good match.
        if (lag > 8 && minimum &&
            t->previous * (lag-1) < .18f * t->sum &&
            t->sum > (lag-1) * (TUNE_COMPARE/2) * 16.f) {
            float curve = t->before + difference - 2.f*t->previous;
            float offset = interpolate(t->before, curve, difference);
            float position = lag - 1.f;
            float period = position + offset;
            // A three-point parabola leaves a positive residual at short,
            // fractional periods. Let the normalized curvature set the
            // correction so an integer multiple doesn't win on that bias.
            float fraction = offset*offset;
            float norm = position / t->sum;
            float score = (t->previous - fraction * curve * (.5f + .48f * curve * norm)) * norm;
            if (!t->period) {
                t->period = period;
                t->candidate_score = score;
            } else if (score < .45f * t->candidate_score) {
                float ratio = period / t->period;
                // Also consider 3:2 when the first minimum is already
                // two cycles of the third harmonic above the lag floor.
                if ((ratio > 1.94f && (ratio < 2.06f || ratio > 2.91f)) ||
                    (ratio > 1.45f && ratio < 1.55f)) {
                    t->period = period;
                    goto refine;
                }
            }
        }
        if (t->period && (t->candidate_score < (t->period < 16.f ? .006f : .003f) ||
                          lag > 3.09f*t->period ||
                          lag == TUNE_BASS_LAGS)) {
refine:
            // At 300 Hz and below a single interpolated cycle suffices.
            // Short periods use more cycles for sub-sample accuracy.
            if (t->period < 40.0f) {
                t->multiple = t->period < 20.f ? 12 : 4;
                t->center = (unsigned)(t->multiple * t->period + .5f);
                t->lag = t->center - (t->multiple > 4 ? 5 : 2);
                return 0;
            }
        } else if (lag < TUNE_BASS_LAGS) goto next;
    } else if (t->multiple > 4 ? (lag >= t->center-2 && minimum) || lag == t->center+4
                                : lag == t->center+1) {
        if (minimum) {
            float offset = interpolate(t->before, t->before + difference - 2.f*t->previous, difference);
            t->period = (lag - 1.f + offset) / t->multiple;
        }
    } else goto next;
    if (t->period) set_pitch(t, 12000.f / t->period);
    else {
        t->note = -1;
        t->cents = 0;
    }
    t->multiple = 0;
    t->sum = t->period = 0.f;
    t->lag = 0;
    __asm__ volatile("" ::: "memory");
    t->count = 0;
    return 1;

next:
    t->before = t->previous;
    t->previous = difference;
    t->sum += difference;
    return 0;
}
