// SPDX-License-Identifier: AGPL-3.0-only
// Derived from NoAmp Low Rider DI V1 Early by Leigh Pierce and contributors.
// Circuit values and calibration: a8f387a9fe9854a24582b9b358801a65059295e6.
// Modified for COMPUTE on 2026-12-22: scalar float32 filters and local 2× ADAA.
// LLFX v2 (2026-12-22): pair both 96 kHz phases within each stage.
// LLFX v3: add the independent, latency-matched stereo DI from Tommy OD.
#include "calibration.h"
#include "tone.h"

typedef struct { float z1, z2; } Biquad;

static inline float biquad(Biquad *s, float x, float b0, float b1, float b2,
                         float a1, float a2)
{
    float y = b0 * x + s->z1;
    s->z1 = b1 * x - a1 * y + s->z2;
    s->z2 = b2 * x - a2 * y;
    return y;
}

static inline float one_pole(float *z, float x, float g)
{
    float v = g * (x - *z);
    float y = *z + v;
    *z = y + v;
    return y;
}

typedef struct {
    float shunt_g, wet_g, wet_step, level;
    float shunt_cap, wet_cap, feedback;
} Level;

// Keep the full-wet V1 Early loading with the analog DI input grounded.
static void set_level(Level *s, float level)
{
    const float shunt_g = CAP_G(2.2e-6f), wet_g = CAP_G(47e-9f);
    float shunt = series(shunt_g, 100000.f);
    float wet = series(wet_g, .5f);
    float load = pot_resistance(level) + pot_resistance(1.f - level) + 1000.f;
    float sum = 1.f / (shunt + wet + 1.f / load);
    s->shunt_g = shunt * sum;
    s->wet_g = wet * sum;
    s->wet_step = 2.f * wet / wet_g;
    s->level = -2.2f * (pot_resistance(level) + 1000.f) / load;
}

static inline float level_tick(Level *s, float wet)
{
    const float shunt_step = 2.f / (1.f + CAP_G(2.2e-6f) * 100000.f);
    float a = -s->shunt_cap, b = wet - s->wet_cap;
    float wiper = s->shunt_g * a + s->wet_g * b;
    s->shunt_cap += shunt_step * (a - wiper);
    s->wet_cap += s->wet_step * (b - wiper);
    return s->level * one_pole(&s->feedback, wiper, 0.955599046f);
}

// First-order ADAA as the mean of the rail-clamped line between samples.
// Compute the integral in local coordinates to avoid subtracting nearly
// equal antiderivatives. The common linear and saturated cases need no divide.
static inline float rail(float *previous, float x)
{
    const float neg = -4.10f, pos = 4.20f;
    float lo = *previous, hi = x;
    *previous = x;
    if (lo > hi) {
        hi = lo;
        lo = x;
    }
    if (hi <= neg) return neg;
    if (lo >= pos) return pos;
    if (lo >= neg && hi <= pos) return 0.5f * (lo + hi);
    float a = lo < neg ? neg : lo;
    float b = hi > pos ? pos : hi;
    return ((a - lo) * a + 0.5f * (a + b) * (b - a) + (hi - b) * b) / (hi - lo);
}

// x*tanh(x), with a bounded Padé approximation for the two even harmonics.
static inline float even(float x)
{
    float a = __builtin_fabsf(x);
    if (a >= 3.f) return a;
    float q = x * x;
    return q * (27.f + q) / (27.f + 9.f * q);
}

typedef struct {
    Tone tone;
    Level level;
    Biquad notch[2], recovery[3], top;
    float input, presence_hp, presence_lp, drive_lp, previous, recovery_pole;
    float output[3], hf[4], presence_pole, presence_gain, drive_gain;
    unsigned tone_key, drive_key, level_key;
    float up[7], down[7], delay[3];
    int32_t dry[14];
    unsigned dry_index;
} Behswerk;

_Static_assert(sizeof(Behswerk) == 368, "manifest state size");

static inline float lowpass(Biquad *s, float x, float b0, float a1, float a2)
{
    float bx = b0 * x;
    float y = bx + s->z1;
    s->z1 = (bx + bx) - a1 * y + s->z2;
    s->z2 = bx - a2 * y;
    return y;
}

// Advance the full and interpolated samples in time order at each stage.
// Inlining lets PI32 reuse the first update without spilling it between calls.
static inline __attribute__((always_inline)) void drive_recovery(Behswerk *s, float phase[2])
{
    for (unsigned i = 0; i < 2; ++i) {
        float x = phase[i];
        phase[i] = rail(&s->previous, x + s->drive_gain * one_pole(&s->drive_lp, x, 0.136314068f));
    }
    // E5a: Sallen-Key pair plus the real pole/zero from the R18/C23 shunt.
    for (unsigned i = 0; i < 2; ++i)
        phase[i] = lowpass(&s->recovery[0], phase[i], .005536300275f, -1.695786816f, .820594292f);
    for (unsigned i = 0; i < 2; ++i) {
        float shelf = one_pole(&s->recovery_pole, phase[i], .00282866195f);
        phase[i] = .991845488f * phase[i] + 2.88281518f * shelf;
    }
    // E5b: second Sallen-Key pair, at 96 kHz before decimation.
    for (unsigned i = 0; i < 2; ++i)
        phase[i] = lowpass(&s->recovery[1], phase[i], .009804808692f, -1.712287694f, .7515069285f);
}

// 15-tap half-band from Tommy OD, used on each side of the local 96 kHz region.
static inline float halfway(float *h, float x)
{
    float y = .62403951f*(h[2]+h[3]) - .16664168f*(h[1]+h[4])
            + .06176405f*(h[0]+h[5]) - .01916188f*(x+h[6]);
    h[6] = h[5];
    h[5] = h[4];
    h[4] = h[3];
    h[3] = h[2];
    h[2] = h[1];
    h[1] = h[0];
    h[0] = x;
    return y;
}

static inline float wet_tick(Behswerk *s, float x)
{
    // E2: two bilinear sections of the calibrated four-capacitor twin-T.
    x = biquad(&s->notch[0], x, .7889096721f, -1.565236738f, .782585346f,
               -1.556706146f, .57879007f);
    x = biquad(&s->notch[1], x, 1.f, -1.981187224f, .9811872241f,
               -1.981942666f, .981993152f);

    // E3: IC3B gain 1 + Zf/Zg, with the C31 high-pass and C32 low-pass.
    // VR5 varies the gain and the high-pass corner.
    float hi = x - one_pole(&s->presence_hp, x, s->presence_pole);
    x += s->presence_gain * one_pole(&s->presence_lp, hi, .239923225f);
    float phase[2];
    phase[0] = s->up[3];
    phase[1] = halfway(s->up, x);
    drive_recovery(s, phase);
    x = .5f * (s->delay[2] + halfway(s->down, phase[1]));
    s->delay[2] = s->delay[1];
    s->delay[1] = s->delay[0];
    s->delay[0] = phase[0];
    // The E5 bridged T is linear and runs at the base rate.
    x = biquad(&s->recovery[2], x, .9311209721f, -1.802471291f, .874125908f,
               -1.802471291f, .8052468802f);
    x = biquad(&s->top, x, 1.19463123f, -.89426418f, .43666531f,
               -.59937786f, .33641023f);
    x += .012f * even(x * (1.f / 1.2f));
    float hf = x;
    for (unsigned i = 0; i < 4; ++i) {
        // Upstream matched-exponential one-pole high-pass, one state.
        float delta = hf - s->hf[i];
        hf = .486777414f * delta;
        s->hf[i] += (1.f - .486777414f) * delta;
    }
    return 2.78612117f * (x + .75f * even(hf * (1.f / .15f)));
}

static inline float process(Behswerk *s, float x, float output_gain)
{
    float input = .990099010f * (x - one_pole(&s->input, x, .0002193887f));
    x = tone_tick(&s->tone, level_tick(&s->level, wet_tick(s, input)));
    // E8 poles solved separately to retain precision close to DC.
    x -= one_pole(&s->output[0], x, .00086331684f);
    x -= one_pole(&s->output[1], x, .00000470883226f);
    x -= one_pole(&s->output[2], x, .00000221630714f);
    return output_gain * x;
}

static void set_controls(Behswerk *s, const uint8_t *p)
{
    unsigned drive = 1u + p[0] + (p[4] << 8);
    if (drive != s->drive_key) {
        s->drive_gain = 330000.f / (3300.f + (100u - p[0]) * 1000.f);
        float r = 3300.f + (100u - p[4]) * 1000.f;
        s->presence_pole = 1.f / (1.f + CAP_G(10e-9f) * r);
        s->presence_gain = 330000.f / r;
        s->drive_key = drive;
    }
    unsigned tone = 1u + p[2] + (p[3] << 8);
    if (tone != s->tone_key) {
        set_tone(&s->tone, .01f * p[2], .01f * p[3]);
        s->tone_key = tone;
    }
    unsigned level = 1u + p[1];
    if (level != s->level_key) {
        set_level(&s->level, .01f * p[1]);
        s->level_key = level;
    }
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Behswerk *s = state;
    set_controls(s, p);
    // E8 insertion loss and NoAmp V1 Early makeup. VOLUME zero mutes the wet path.
    float output_gain = p[1] ? 0.265589837f : 0.f;
    float dry_gain = .01f * p[5];
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        float x = llfx_pcm_to_volts(llfx_mono(pcm));
        int32_t wet = llfx_volts_to_pcm(process(s, x, output_gain));
        unsigned j = s->dry_index;
        int32_t left = s->dry[j], right = s->dry[j + 1];
        s->dry[j] = pcm[0];
        s->dry[j + 1] = pcm[1];
        s->dry_index = j == 12 ? 0 : j + 2;
        pcm[0] = llfx_audio_sample(wet + dry_gain * left);
        pcm[1] = llfx_audio_sample(wet + dry_gain * right);
    }
}
