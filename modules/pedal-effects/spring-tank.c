// SPDX-License-Identifier: GPL-3.0-or-later
#include "levels.h"

enum {
    RATE_DIV = 4,
    A_ROUND_TRIP = 556, B_ROUND_TRIP = 701,
    A_PICKUP = 231, B_PICKUP = 316,
    A_SECTIONS = 16, B_SECTIONS = 13, A_LONG = 15, B_LONG = 12,
    KICK_VOICES = 4, KICK_LENGTH = 5400,
    FIR_RING = 48, PHASE_TAPS = FIR_RING / RATE_DIV,
    DECAY_MAX = 27
};

typedef struct {
    float current, previous;
} Allpass;
typedef struct {
    float dc, previous;
} Loss;
typedef struct {
    float low, high, coil;
} Tone;
typedef struct {
    float history[PHASE_TAPS], output[RATE_DIV];
} Interpolator;
typedef struct {
    unsigned age, next;
    float amplitude, balance, brightness, burst, noise;
} ImpactVoice;
typedef struct {
    float x, y;
} Mode;

typedef struct {
    float line_a[A_ROUND_TRIP], line_b[B_ROUND_TRIP];
    Allpass dispersion_a[A_SECTIONS], dispersion_b[B_SECTIONS];
    float long_a[A_LONG][3], long_b[B_LONG][3];
    float winding;
    unsigned wave_phase, index_a, index_b, phase, fir_index;
    float fir[2 * FIR_RING];
    float input_dc, input_body, previous_input, attack, pickup_peak;
    Loss loss_a, loss_b;
    Tone tone_mid, tone_side;
    Interpolator mid, side;
    float width, wet, dry, dwell, tone, gain_a, gain_b;
    float target_gain_a, target_gain_b;
    uint8_t initialized, decay, presses, cancel;
    uint16_t foot_route;
    uint32_t rng;
    unsigned impact_active, impact_samples;
    ImpactVoice impact[KICK_VOICES];
    Mode shell, spring, wire;
} Spring;

_Static_assert(sizeof(Spring) == 6372, "SPRING state manifest");

static inline float magnitude(float x) { return x < 0.f ? -x : x; }
static inline float limit(float x, float max)
{
    return x > max ? max : x < -max ? -max : x;
}

static inline float soft_drive(float x)
{
    x = limit(x, 1.5f);
    return x * (1.f - (4.f / 27.f) * x * x);
}

// Mirrored 48-tap FIR. Fit the square root of the previous wet response
// through 3.9 kHz for each pass, with a 100x stopband weight from 6 kHz.
// Unroll both directions to keep coefficients in the LLFX code section.
static const float kernel[FIR_RING / 2] = {
    -0.0002475242f, -0.0007618609f, -0.0015578276f, -0.0024597612f,
    -0.0031003150f, -0.0030028190f, -0.0017681525f,  0.0006831739f,
     0.0039123972f,  0.0069237692f,  0.0083693452f,  0.0069980235f,
     0.0022409181f, -0.0052668596f, -0.0134586036f, -0.0190752428f,
    -0.0184030275f, -0.0083589023f,  0.0123851602f,  0.0426152809f,
     0.0784413730f,  0.1139475719f,  0.1425100203f,  0.1584338629f,
};

static inline float downsample(const float *x)
{
    float y = 0.f;
#ifdef __clang__
#pragma unroll
#endif
    for (unsigned i = 0; i < FIR_RING / 2; ++i)
        y += kernel[i] * (x[i] + x[FIR_RING - 1 - i]);
    return y;
}

// Synthesize four 48 kHz frames per tank sample. Opposite phases
// use the same coefficients with the sample history reversed.
static void interpolate(Interpolator *s, float next)
{
#ifdef __clang__
#pragma unroll
#endif
    for (unsigned i = PHASE_TAPS - 1; i; --i)
        s->history[i] = s->history[i - 1];
    s->history[0] = next * RATE_DIV;
#ifdef __clang__
#pragma unroll
#endif
    for (unsigned phase = 0; phase < RATE_DIV / 2; ++phase) {
        float forward = 0.f, reverse = 0.f;
#ifdef __clang__
#pragma unroll
#endif
        for (unsigned i = 0; i < PHASE_TAPS; ++i) {
            unsigned k = RATE_DIV * i + phase;
            float g = kernel[k < FIR_RING / 2 ? k : FIR_RING - 1 - k];
            forward += g * s->history[i];
            reverse += g * s->history[PHASE_TAPS - 1 - i];
        }
        s->output[phase] = forward;
        s->output[RATE_DIV - 1 - phase] = reverse;
    }
}

// Each section realizes (a + z^-2) / (1 + a*z^-2). The two-sample
// stretch peaks in group delay near 3 kHz at the tank rate. Cascading
// it gives a swept first arrival and increases dispersion on each pass.
static inline float disperse(Allpass *memory, unsigned count, float a, float x)
{
    for (unsigned i = 0; i < count; ++i) {
        float delayed = memory[i].previous;
        float y = delayed + a * x;
        memory[i].previous = memory[i].current;
        memory[i].current = x - a * y;
        x = y;
    }
    return x;
}

// A second delay maximum near 2 kHz spreads the pick transient below
// the upper chirp. Three interleaved phases share a circular cursor.
static inline float lower_wave(float line[][3], unsigned n, unsigned phase, float a, float x)
{
    for (unsigned i = 0; i < n; ++i) {
        float y = line[i][phase] + a * x;
        line[i][phase] = x - a * y;
        x = y;
    }
    return x;
}

static inline float reflect(Loss *s, float x, float loss)
{
    s->dc += .061f * (x - s->dc);
    x -= s->dc;
    float y = x + loss * (s->previous - x);
    s->previous = x;
    return y;
}

static inline float colour(Tone *s, float x, float tone)
{
    float open = tone * tone;
    s->high += .113f * (x - s->high);
    s->low += (.38f + .56f * open) * (x - s->high - s->low);
    s->coil += (.52f + .46f * open) * (s->low - s->coil);
    return 1.35f * s->coil;
}

static uint32_t random_bits(Spring *s)
{
    uint32_t x = s->rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return s->rng = x;
}

static inline float random_unit(Spring *s)
{
    return (float)(random_bits(s) >> 16) * (1.f / 65536.f);
}

static void strike(Spring *s)
{
    ImpactVoice *voice = s->impact;
    for (unsigned i = 0; i < KICK_VOICES; ++i) {
        if (!(s->impact_active & (1u << i))) {
            voice = s->impact + i;
            break;
        }
        if (s->impact[i].age > voice->age)
            voice = s->impact + i;
    }
    // Exponential approximation to a uniform -6 .. +6 dB strike.
    float u = random_unit(s);
    float strength = .27f * (1.f + u * (1.39f + u * (.80f + .80f * u)));
    *voice = (ImpactVoice){0, 76 + (random_bits(s) & 255u), strength,
                           .21f + .58f * random_unit(s), .23f + .52f * random_unit(s),
                           strength, 0.f};
    s->impact_active |= 1u << (voice - s->impact);
    s->impact_samples = KICK_LENGTH;
}

// Damped quadrature pairs give the case and two loose spring modes
// different ring times. Collisions add momentum to the current motion.
static inline float ring(Mode *m, float c, float d, float impulse)
{
    float x = m->x + impulse;
    m->x = c * x - d * m->y;
    m->y = d * x + c * m->y;
    return x;
}

static void kick_step(Spring *s, float *a, float *b, float *local)
{
    float hit = 0.f, rattle = 0.f;
    for (unsigned bits = s->impact_active; bits; bits &= bits - 1) {
        ImpactVoice *v = s->impact + __builtin_ctz(bits);
        unsigned age = v->age++;
        float knock = 0.f;
        if (!age) knock = v->amplitude;
        else if (age == v->next && age < KICK_LENGTH - 960) {
            float bounce = (.24f + .54f * random_unit(s)) * (1.f - age / (float)KICK_LENGTH);
            knock = v->amplitude * bounce * (random_bits(s) & 1 ? 1.f : -1.f);
            v->burst += magnitude(knock);
            v->next += 85 + (age >> 4) + (random_bits(s) & 511u);
        }
        hit += knock;
        v->noise += v->brightness * (2.f * random_unit(s) - 1.f - v->noise);
        float scrape = v->burst * v->noise;
        v->burst *= .988f;
        rattle += scrape;
        *a += v->balance * (knock + .72f * scrape);
        *b += (1.f - v->balance) * (knock - .85f * scrape);
        if (v->age == KICK_LENGTH) s->impact_active &= ~(1u << (v - s->impact));
    }
    // Case, spring and wire modes at 112, 335 and 985 Hz (12 kHz tank).
    float shell = ring(&s->shell, .99568546f, .05845707f, hit);
    float spring = ring(&s->spring, .97874791f, .17346047f, hit + .13f * rattle);
    float wire = ring(&s->wire, .85426698f, .48430561f, hit - .25f * rattle);
    *a = limit(*a + .19f * shell + .16f * spring + .21f * wire, 2.f);
    *b = limit(*b + .17f * s->shell.y - .19f * s->spring.y + .17f * wire, 2.f);
    *local = .28f * shell + .16f * spring + .14f * wire + .23f * rattle;
    if (!--s->impact_samples)
        s->shell = s->spring = s->wire = (Mode){0};
}

static void foot_events(Spring *s, const uint8_t *p, unsigned route)
{
    uint8_t presses = llfx_foot_presses(p, LLFX_FOOT_UP);
    uint8_t cancel = p[LLFX_HOLD_CANCEL];
    uint8_t count = presses - s->presses;
    // A chord can withdraw a provisional press. A decrement is neither
    // a new hit nor normal modulo-256 wrap, which has a delta of one.
    if (s->initialized && !p[LLFX_RESET] && route == s->foot_route &&
        cancel == s->cancel && (route & 1u) && count < 128) {
        while (count--)
            strike(s);
    }
    s->presses = presses;
    s->cancel = cancel;
    s->foot_route = route;
}

// DECAY uses tenths of seconds. Smaller steps preserve useful resolution
// in the short-spring range; the same scale is displayed by the manifest.
static float decay_seconds(unsigned index)
{
    if (index < 8) return .1f * (3 + index);
    if (index < 18) return .1f * (12 + 2 * (index - 8));
    if (index > DECAY_MAX) index = DECAY_MAX;
    return .1f * (33 + 3 * (index - 18));
}

// Approximate exp(-x) off the sample path without importing libm.
static float round_trip_gain(float seconds, float rt60)
{
    float g = 1.f / (1.f + .4317347f * seconds / rt60);
    g *= g;
    g *= g;
    g *= g;
    g *= g;
    // Compensate passive filter insertion loss in the working band.
    // Keep the short end unchanged and bound the longest-loop gain.
    return g + .065f * (rt60 - .3f) / (rt60 + .5f);
}

static inline float electric_driver(Spring *s, float input)
{
    s->input_dc += .028f * (input - s->input_dc);
    float x = input - s->input_dc;
    float level = magnitude(x);
    s->input_body += .0133f * (level - s->input_body);
    float accent = 6.f * (level - s->input_body);
    s->attack *= .986f;
    if (accent > s->attack) s->attack = accent > 1.f ? 1.f : accent;

    float dwell = s->dwell * s->dwell;
    float drive = soft_drive(x * (1.f + 4.1f * dwell));
    float edge = limit(3.5f * (x - s->previous_input), .85f);
    s->previous_input = x;
    // Nonlinear drive at 48 kHz. The following decimator filters the
    // harmonics and emphasised leading edge before they enter the tank.
    float body = (.92f - .61f * s->dwell) * drive;
    float splash = (.08f + 3.2f * dwell) * (.23f + 1.5f * s->attack) * edge;
    return body + splash;
}

static void tank_step(Spring *s, float input, float width, int stereo)
{
    float kick_a = 0.f, kick_b = 0.f, local = 0.f;
    if (s->impact_samples)
        kick_step(s, &kick_a, &kick_b, &local);

    s->winding += (.63f + .30f * s->tone * s->tone) * (input - s->winding);
    input = s->winding;
    unsigned a = s->index_a, b = s->index_b;
    unsigned tap_a = a >= A_PICKUP ? a - A_PICKUP : a + A_ROUND_TRIP - A_PICKUP;
    unsigned tap_b = b >= B_PICKUP ? b - B_PICKUP : b + B_ROUND_TRIP - B_PICKUP;
    float return_a = s->line_a[a], return_b = s->line_b[b];
    float pickup_a = .81f * s->line_a[tap_a] + .19f * return_a;
    float pickup_b = .84f * s->line_b[tap_b] + .16f * return_b;

    float echo_a = s->gain_a * reflect(&s->loss_a, return_a, .165f - .079f * s->tone);
    float echo_b = s->gain_b * reflect(&s->loss_b, return_b, .203f - .098f * s->tone);
    // Opposite winding polarities on reflection, with passive cross-coupling.
    float xa = input + kick_a + .978f * echo_a + .206f * echo_b;
    float xb = .91f * input + kick_b + .206f * echo_a - .978f * echo_b;
    xa = lower_wave(s->long_a, A_LONG, s->wave_phase, .827f, xa);
    xb = lower_wave(s->long_b, B_LONG, s->wave_phase, .761f, xb);
    if (++s->wave_phase == 3) s->wave_phase = 0;
    s->line_a[a] = disperse(s->dispersion_a, A_SECTIONS, .79f, xa);
    s->line_b[b] = disperse(s->dispersion_b, B_SECTIONS, .72f, xb);
    s->index_a = a + 1 == A_ROUND_TRIP ? 0 : a + 1;
    s->index_b = b + 1 == B_ROUND_TRIP ? 0 : b + 1;

    // A common pickup envelope tames sustained overload before colour and
    // stereo separation. Gain is unity throughout the normal playing range.
    float level_a = magnitude(pickup_a + local);
    float level_b = magnitude(pickup_b + local);
    float level = level_a > level_b ? level_a : level_b;
    s->pickup_peak *= .996f;
    if (level > s->pickup_peak) s->pickup_peak = level;
    float gain = s->pickup_peak > .38f ? .68f / (.30f + s->pickup_peak) : 1.f;
    float mid = colour(&s->tone_mid, gain * (.5f * (pickup_a + pickup_b) + local), s->tone);
    mid = limit(mid, .92f);
    interpolate(&s->mid, mid);
    if (stereo) {
        s->width += .023f * (width - s->width);
        float side = colour(&s->tone_side, (.5f * gain) * (pickup_a - pickup_b), s->tone);
        // Preserve mid exactly when guarding the last part of the wet headroom.
        interpolate(&s->side, limit(s->width * side, .92f - magnitude(mid)));
    }
}

void llfx_process(void *state, const uint8_t *p, int32_t *audio, unsigned frames)
{
    Spring *s = state;
    const uint8_t *values = llfx_parameter_data(p);
    float wet_target = llfx_level_gain(llfx_bits(values, 0, 7));
    float dry_target = llfx_level_gain(llfx_bits(values, 34, 7));
    unsigned decay = llfx_bits(values, 7, 5);
    float dwell = .01f * llfx_bits(values, 12, 7);
    float tone = .01f * llfx_bits(values, 19, 7);
    float width = .01f * llfx_bits(values, 26, 7);
    unsigned foot_route = llfx_bits(values, 33, 1) | llfx_bits(values, 42, 9) << 1;
    foot_events(s, p, foot_route);

    if (!s->initialized || s->decay != decay) {
        float seconds = decay_seconds(decay);
        s->target_gain_a = round_trip_gain(.051f, seconds);
        s->target_gain_b = round_trip_gain(.063f, seconds);
        s->decay = decay;
    }
    if (!s->initialized) {
        s->initialized = 1;
        s->rng = 0x21bf003du;
        s->wet = wet_target;
        s->dry = dry_target;
        s->tone = tone;
        s->dwell = dwell;
        s->width = width;
        s->gain_a = s->target_gain_a;
        s->gain_b = s->target_gain_b;
    }
    int stereo = width > 0.f || s->width > .00001f;
    if (!stereo && s->width != 0.f) {
        s->width = 0.f;
        for (unsigned i = 0; i < PHASE_TAPS; ++i) s->side.history[i] = 0.f;
        for (unsigned i = 0; i < RATE_DIV; ++i) s->side.output[i] = 0.f;
        s->tone_side = (Tone){0};
    }

    for (unsigned i = 0; i < frames; ++i, audio += 2) {
        if (!s->phase) {
            s->dwell += .027f * (dwell - s->dwell);
            s->tone += .027f * (tone - s->tone);
            s->gain_a += .021f * (s->target_gain_a - s->gain_a);
            s->gain_b += .021f * (s->target_gain_b - s->gain_b);
        }
        unsigned at = s->fir_index;
        float input = electric_driver(s, llfx_mono(audio) * (1.f / LLFX_FS));
        s->fir[at] = s->fir[at + FIR_RING] = input;
        s->fir_index = at ? at - 1 : FIR_RING - 1;
        if (!s->phase)
            tank_step(s, downsample(s->fir + at), width, stereo);
        unsigned phase = s->phase;
        s->phase = (phase + 1) & (RATE_DIV - 1);

        if (s->wet != wet_target) {
            s->wet += .005f * (wet_target - s->wet);
            if (magnitude(wet_target - s->wet) < .00002f) s->wet = wet_target;
        }
        if (s->dry != dry_target) {
            s->dry += .005f * (dry_target - s->dry);
            if (magnitude(dry_target - s->dry) < .00002f) s->dry = dry_target;
        }
        if (s->wet == 0.f && s->dry == 1.f)
            continue;
        float dry = s->dry, wet = LLFX_FS * s->wet;
        float mid = wet * s->mid.output[phase];
        if (stereo) {
            float side = wet * s->side.output[phase];
            audio[0] = llfx_audio_sample(dry * audio[0] + mid + side);
            audio[1] = llfx_audio_sample(dry * audio[1] + mid - side);
        } else {
            audio[0] = llfx_audio_sample(dry * audio[0] + mid);
            audio[1] = llfx_audio_sample(dry * audio[1] + mid);
        }
    }
}
