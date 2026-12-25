// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

enum { SENS, DECAY };
enum { TICK = 8, HOLD = 96, QUIET = 60, MUTE = 12, DAMP = 48 };

typedef struct {
    unsigned key, threshold, sustain, low, floor;
    unsigned peak, count, hold, quiet, mute;
    float phase, release;
} HardGate;
_Static_assert(sizeof(HardGate) == 48, "HARD GATE private state");

INLINE void configure(HardGate *g, const uint8_t *p)
{
    unsigned key = 1 + p[SENS] + (p[DECAY] << 8);
    if (key == g->key) return;
    g->key = key;
    float s = p[SENS] > 100 ? 100 : p[SENS];
    // PCM24 peak. Reserve half the knob for -57.5 through -32.5 dBFS.
    float db = s < 25 ? -80.f + .9f*s : s <= 75 ? -70.f + .5f*s : -85.f + .7f*s;
    unsigned threshold = LLFX_FS * exp2_control(db * .166096405f) + .5f;
    g->threshold = threshold;
    g->sustain = threshold * .45f;
    g->low = threshold * .36f;
    g->floor = threshold / 10;
    float d = p[DECAY] > 100 ? 100 : p[DECAY];
    float ms = 1.f + d*(.29f + d*(.001f + .00011f*d));
    g->release = 1.f / (48.f * ms);
}

// Peak envelope at 6 kHz. A B0 fundamental and second harmonic can
// cancel for ~15 ms below sustain, including ~10 ms close to zero.
// Shorten the hold only on a fall between adjacent windows: from
// threshold to <36% in one tick (2 ms) or from >=45% (8 ms).
// Cancel the shortcut if the next lobe arrives before expiry.
INLINE void envelope(HardGate *g)
{
    unsigned peak = g->peak;
    g->peak = g->count = 0;
    if (peak >= g->sustain) {
        g->hold = HOLD;
        g->quiet = QUIET;
        g->mute = peak >= g->threshold ? MUTE : DAMP;
    } else {
        if (peak >= g->low) g->mute = 0;
        if (peak >= g->floor) g->quiet = QUIET;
        else if (!--g->quiet) g->hold = 0;
        if (g->mute && !--g->mute) g->hold = 0;
        if (g->hold) --g->hold;
    }
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    HardGate *g = state;
    const int32_t *raw = llfx_raw_input(p);
    if (p[LLFX_RESET]) {
        g->key = g->hold = 0;
        g->phase = 0.f;
    }
    // Detached spillover has no live sidechain. Leave upstream tails alone.
    if (!raw) return;
    configure(g, p);
    float phase = g->phase;
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        int32_t l = llfx_raw_input_sample(raw,i,0), r = llfx_raw_input_sample(raw,i,1);
        unsigned a = l < 0 ? -l : l, b = r < 0 ? -r : r;
        unsigned level = a > b ? a : b;
        if (level >= g->threshold && !g->hold) {
            g->hold = HOLD;
            g->count = g->peak = g->mute = 0;
            g->quiet = QUIET;
        }
        if (g->hold) {
            if (level > g->peak) g->peak = level;
            if (++g->count == TICK) envelope(g);
            if (phase == 1.f) continue;  // exact unity, including all guard bits
            phase += level >= 2*g->threshold ? 1.f/6 : 1.f/12;
            if (phase >= 1.f) {
                phase = 1.f;
                continue;
            }
        } else {
            phase -= g->release;
            if (phase <= 0.f) {
                phase = 0.f;
                pcm[0] = pcm[1] = 0;
                continue;
            }
        }
        float gain = phase*phase*(3.f - 2.f*phase);
        pcm[0] = llfx_audio_sample(pcm[0]*gain);
        pcm[1] = llfx_audio_sample(pcm[1]*gain);
    }
    g->phase = phase;
}
