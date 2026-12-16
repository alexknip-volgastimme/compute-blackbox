// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Trapezoidal state-variable realization of the EttoreBox RBJ equalizers.
// At low centers it avoids subtracting nearly equal direct-form coefficients.
#define EQ_INLINE static inline __attribute__((always_inline))

typedef struct { float z1, z2; } EqHistory;
typedef struct { float g, a1, a2, dry, band, low; } EqSection;
enum { EQ_LOW, EQ_MID, EQ_HIGH, EQ_BANDS };

EQ_INLINE float eq_exp2(float x)
{
    int n = (int)(x + (x < 0 ? -.5f : .5f));
    union { unsigned bits; float value; } scale = {(unsigned)(n + 127) << 23};
    float z = (x - n) * .69314718f;
    return scale.value * (1.f + z * (1.f + z * (.5f + z * (1.f / 6 + z * (1.f / 24 + z / 120)))));
}

EQ_INLINE EqSection eq_section(unsigned band, unsigned hz, unsigned q10, int db)
{
    float x = hz * (3.14159265359f / 48000.f);
    float x2 = x*x;
    // Prewarp tan(pi*f/fs), for centers through 20 kHz.
    float sh = x * (1.f+x2*(-1.f/6+x2*(1.f/120+x2*(-1.f/5040+x2/362880))));
    float ch = 1.f+x2*(-.5f+x2*(1.f/24+x2*(-1.f/720+x2*(1.f/40320-x2/3628800))));
    float g = sh/ch;
    float root = eq_exp2(db * .0415241012f); // 10^(dB/80)
    float a = root*root;
    float dry = 1.f, low = 0.f, mix, k;
    if (band == EQ_MID) {
        k = 10.f / (q10*a);
        mix = k*(a*a-1.f);
    } else {
        k = 1.41421356f;
        if (band == EQ_LOW) {
            g /= root;
            mix = k*(a-1.f);
            low = a*a-1.f;
        } else {
            g *= root;
            dry = a*a;
            mix = k*a*(1.f-a);
            low = 1.f-a*a;
        }
    }
    float a1 = 1.f/(1.f+g*(g+k));
    return (EqSection){g, a1, g*a1, dry, mix, low};
}

EQ_INLINE float eq_integrate(EqHistory *z, float x, float g, float a1, float a2, float *low)
{
    float band = a1*z->z1 + a2*(x-z->z2);
    *low = z->z2 + g*band;
    z->z1 = (band+band)-z->z1;
    z->z2 = (*low+*low)-z->z2;
    return band;
}

EQ_INLINE float eq_section_tick(const EqSection *c, EqHistory *z, float x)
{
    float low, band = eq_integrate(z, x, c->g, c->a1, c->a2, &low);
    return c->dry*x + c->band*band + c->low*low;
}
