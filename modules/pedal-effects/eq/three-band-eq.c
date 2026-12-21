// SPDX-License-Identifier: GPL-3.0-or-later
#include "llfx.h"
#include "three_band_eq.h"

enum { BAND_ZERO = 12, TRIM_ZERO = 12 };
typedef struct {
    ThreeBandEq eq;
    ThreeBandControls settings;
    uint8_t initialized, trim;
    unsigned gain_left;
    float gain, target, step;
} ThreeBandEffect;

_Static_assert(LLFX_SAMPLE_RATE == 48000, "EQ coefficients assume 48 kHz");
_Static_assert(sizeof(ThreeBandEffect) == 280, "3 BAND EQ manifest state size");

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    ThreeBandEffect *s = state;
    unsigned first = !s->initialized;
    if (!s->eq.left) {
        ThreeBandControls controls = {p[0], p[1], p[2], p[4], p[5]};
        const ThreeBandControls *old = &s->settings;
        if (first || controls.low != old->low || controls.high != old->high ||
            controls.mid != old->mid || (controls.mid != BAND_ZERO &&
            (controls.freq != old->freq || controls.q != old->q))) {
            ThreeBandCoeffs coeffs;
            eq_prepare_with_center(&coeffs, &controls, BAND_ZERO);
            if (coeffs.mask || eq_active(&s->eq))
                eq_start(&s->eq, &coeffs, first ? 0 : EQ_FADE);
            s->settings = controls;
        }
    }
    if (first || p[3] != s->trim) {
        s->trim = p[3];
        s->target = eq_exp2(((int)s->trim-TRIM_ZERO)*.166096405f);
        if (first) s->gain = s->target;
        else {
            s->step = (s->target-s->gain) * (1.f/EQ_FADE);
            s->gain_left = EQ_FADE;
        }
    }
    s->initialized = 1;
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        if (!eq_active(&s->eq) && !s->gain_left && s->gain == 1.f) return;
        if (s->gain_left) {
            --s->gain_left;
            s->gain = s->gain_left ? s->gain+s->step : s->target;
        }
        float l = pcm[0], r = pcm[1];
        eq_stereo(&s->eq, &l, &r);
        pcm[0] = llfx_audio_sample(l*s->gain);
        pcm[1] = llfx_audio_sample(r*s->gain);
    }
}
