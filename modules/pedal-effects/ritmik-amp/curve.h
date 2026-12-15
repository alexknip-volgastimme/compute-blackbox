// SPDX-License-Identifier: GPL-3.0-only
// Unit-slope transfer with continuous first and second derivatives at the rails.
// Integrate x - 2*x^3/3 + x^5/5 inside [-1, 1], and the constant rails outside.
#define TRIODE_RAIL (8.f/15.f)

INLINE float curve_clip(float x)
{
    return x > 1.f ? 1.f : x < -1.f ? -1.f : x;
}

INLINE float shape(float x)
{
    x = curve_clip(x);
    float x2 = x*x;
    return x*(1.f+x2*(-2.f/3.f+x2*.2f));
}

INLINE float adaa(float *history, float x)
{
#ifdef RITMIK_REFERENCE
    (void)history;
    return shape(x);
#else
    float previous = *history;
    *history = x;
    float a = curve_clip(previous), b = curve_clip(x);
    if (a == b) return shape(b);
    // Factor F(b)-F(a) before evaluating it. The divided difference has
    // no subtraction of nearly equal areas or small-denominator fallback.
    float a2 = a*a, b2 = b*b, sum = a2+b2;
    float average = (a+b)*(.5f-sum*(1.f/6.f)+(sum*sum-a2*b2)*(1.f/30.f));
    if (a == previous && b == x) return average;
    float interior = (b-a)*average;
    float tails = TRIODE_RAIL*(__builtin_fabsf(x-b)-__builtin_fabsf(previous-a));
    return (interior+tails)/(x-previous);
#endif
}

// A causal two-tap inverse approximation to the ADAA interval average.
// This restores the small-signal attack and upper-mid aperture before the next
// nonlinear stage, without inverting the zero at Nyquist.
INLINE float restore_aperture(float current, float *previous)
{
#ifdef RITMIK_REFERENCE
    (void)previous;
    return current;
#else
    float y=current+.48f*(current-*previous);
    *previous=current;
    return y;
#endif
}
