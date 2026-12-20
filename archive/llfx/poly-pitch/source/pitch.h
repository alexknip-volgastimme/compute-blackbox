// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../../../modules/pedal-effects/pitch-grains.h"

typedef struct {
    History history;
    Grain grains[POLY_OCTAVE ? 2 : 1];
#if !POLY_OCTAVE
    float ratio, target, glide;
#endif
    unsigned key;
} Voice;
_Static_assert(sizeof(Voice) == (POLY_OCTAVE ? 16776 : 16724), "manifest state size");

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Voice *v = state;
    History *h = &v->history;
    Grain *first = v->grains;
#if POLY_OCTAVE
    first->width = POLY_PITCH_WIDTH;
    first->inc = .5f / first->width;
    v->grains[1].width = 1000.f * (48000.f / 44100.f);
    v->grains[1].inc = -1.f / v->grains[1].width;
    float dry = p[0] * .01f, down = p[2] * .012f, up = p[4] * .01f;
#else
    // pitchmaschine-v44 WHAMMY: continuous SHIFT (-24..+24), MIX, GLIDE.
    unsigned key = 1u + p[0] + (p[4] << 8);
    if (key != v->key) {
        first->width = POLY_PITCH_WIDTH;
        if (!v->key || (key & 255) != (v->key & 255)) {
            v->target = exp2_control((p[0] * .01f - .5f) * 4.f);
            if (!v->key) v->ratio = v->target;
        }
        if (!v->key || (key >> 8) != (v->key >> 8)) {
            float glide = p[4] * .01f;
            float inv = 1.f / (48000.f * (.003f + .6f * glide * glide));
            v->glide = inv * (1.f - .5f * inv);
        }
        v->key = key;
    }
    float mix = p[2] * .01f, dry = 1.f - mix;
#endif
    while (frames) {
        unsigned n = frames < RUN ? frames : RUN;
        unsigned w = h->write;
        // Longest tap is below 2100. Writing up to 16 input frames ahead
        // leaves all samples referenced by either head intact.
        for (unsigned i = 0; i < n; ++i) {
            unsigned at = (w + i) & MASK;
            float x = llfx_mono(pcm + 2*i) * (1.f / 8388608.f);
            h->ring[at] = x;
            if (at < WINDOW) h->ring[RING + at] = x;
        }
        float voice[POLY_OCTAVE ? 2 : 1][RUN];
#if !POLY_OCTAVE
        voice_run(first, h, voice[0], n, v->ratio, v->target, v->glide, &v->ratio);
#else
        for (unsigned j = 0; j < (POLY_OCTAVE ? 2u : 1u); ++j)
            voice_run(&v->grains[j], h, voice[j], n, 0.f, 0.f, 0.f, 0);
#endif
        for (unsigned i = 0; i < n; ++i, pcm += 2) {
#if POLY_OCTAVE
            float wet = down * voice[0][i] + up * voice[1][i];
#else
            float wet = mix * voice[0][i];
#endif
            wet *= LLFX_FS;
            if (dry == 0.f) {
                pcm[0] = pcm[1] = pcm24(wet);
            } else {
                int32_t left = pcm[0], right = pcm[1];
                pcm[0] = pcm24(dry * left + wet);
                pcm[1] = left == right ? pcm[0] : pcm24(dry * right + wet);
            }
        }
        h->write = (w + n) & MASK;
        frames -= n;
    }
}
