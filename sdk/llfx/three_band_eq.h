// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "eq_svf.h"

enum { EQ_GAIN_ZERO = 6, EQ_GAIN_MAX = 12, EQ_FREQ_DEFAULT = 48, EQ_FREQ_MAX = 90,
       EQ_Q_MIN = 4, EQ_Q_DEFAULT = 7, EQ_Q_MAX = 100, EQ_FADE = 256 };

typedef struct {
    uint8_t low, mid, high, freq, q;
} ThreeBandControls;

#define THREE_BAND_DEFAULTS {EQ_GAIN_ZERO, EQ_GAIN_ZERO, EQ_GAIN_ZERO, EQ_FREQ_DEFAULT, EQ_Q_DEFAULT}

// Logarithmic steps with anchors at 80, 800 and 6000 Hz. Derive the
// center at control rate so native LLFX needs no relocated lookup table.
static inline unsigned eq_center(unsigned index)
{
    float hz = index<=EQ_FREQ_DEFAULT
        ? 80.f*eq_exp2(index*(3.321928095f/48))
        : 800.f*eq_exp2((index-EQ_FREQ_DEFAULT)*(2.906890596f/42));
    return (unsigned)(hz+.5f);
}

typedef struct {
    EqSection section[EQ_BANDS];
    unsigned mask;
} ThreeBandCoeffs;
typedef struct {
    ThreeBandCoeffs coeffs;
    EqHistory z[EQ_BANDS][2];
} ThreeBandBank;
typedef struct {
    ThreeBandBank bank[2];
    unsigned current, left;
} ThreeBandEq;

static inline void eq_prepare_with_center(ThreeBandCoeffs *out, const ThreeBandControls *p,
                                          unsigned gain_zero)
{
    out->mask = 0;
    for (unsigned i = 0; i < EQ_BANDS; ++i) {
        unsigned gain = i==EQ_LOW ? p->low : i==EQ_MID ? p->mid : p->high;
        if (gain == gain_zero) continue;
        unsigned hz = i==EQ_LOW ? 120 : i==EQ_MID ? eq_center(p->freq) : 4000;
        out->mask |= 1u << i;
        out->section[i] = eq_section(i, hz, p->q, (int)gain-(int)gain_zero);
    }
}

static inline void eq_prepare(ThreeBandCoeffs *out, const ThreeBandControls *p)
{
    eq_prepare_with_center(out, p, EQ_GAIN_ZERO);
}

EQ_INLINE void eq_start(ThreeBandEq *eq, const ThreeBandCoeffs *coeffs, unsigned fade)
{
    ThreeBandBank *next = &eq->bank[eq->current ^ !!fade];
    next->coeffs.mask = coeffs->mask;
    for (unsigned i = 0; i < EQ_BANDS; ++i) {
        if (!(coeffs->mask & (1u << i))) continue;
        const EqSection *c = &coeffs->section[i];
        EqSection *n = &next->coeffs.section[i];
        n->g = c->g; n->a1 = c->a1; n->a2 = c->a2;
        n->dry = c->dry; n->band = c->band; n->low = c->low;
        next->z[i][0] = next->z[i][1] = (EqHistory){0};
    }
    eq->left = fade;
}

EQ_INLINE int eq_active(const ThreeBandEq *eq)
{
    return eq->left || eq->bank[eq->current].coeffs.mask;
}

EQ_INLINE float eq_cascade(ThreeBandBank *b, unsigned ch, float x)
{
    unsigned mask = b->coeffs.mask;
    if (mask & (1u << EQ_LOW))
        x = eq_section_tick(b->coeffs.section+EQ_LOW, b->z[EQ_LOW]+ch, x);
    if (mask & (1u << EQ_MID)) {
        const EqSection *c = b->coeffs.section+EQ_MID;
        float low;
        x += c->band*eq_integrate(b->z[EQ_MID]+ch, x, c->g, c->a1, c->a2, &low);
    }
    if (mask & (1u << EQ_HIGH))
        x = eq_section_tick(b->coeffs.section+EQ_HIGH, b->z[EQ_HIGH]+ch, x);
    return x;
}

EQ_INLINE void eq_stereo(ThreeBandEq *eq, float *l, float *r)
{
    ThreeBandBank *old = &eq->bank[eq->current];
    float left = eq_cascade(old, 0, *l), right = eq_cascade(old, 1, *r);
    if (eq->left) {
        ThreeBandBank *next = &eq->bank[eq->current ^ 1u];
        float mix = (EQ_FADE+1-eq->left) * (1.f/EQ_FADE);
        left += (eq_cascade(next, 0, *l)-left)*mix;
        right += (eq_cascade(next, 1, *r)-right)*mix;
        if (!--eq->left) eq->current ^= 1u;
    }
    *l = left;
    *r = right;
}
