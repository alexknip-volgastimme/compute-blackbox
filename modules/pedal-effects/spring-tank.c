// SPDX-License-Identifier: GPL-3.0-or-later
#include "llfx.h"

enum {
    RATE_DIV = 4,
    A_ROUND_TRIP = 556, B_ROUND_TRIP = 701,
    A_PICKUP = 231, B_PICKUP = 316,
    A_SECTIONS = 20, B_SECTIONS = 17,
    KICK_VOICES = 4, KICK_LENGTH = 960,
    FIR_RING = 32,
    DECAY_MAX = 27
};

typedef struct {
    float current, previous;
} Allpass;
typedef struct {
    float dc, previous;
} Loss;
typedef struct {
    float low, high;
} Tone;
typedef struct {
    float value, step;
} Interpolator;
typedef struct {
    unsigned age, next;
    float amplitude, balance;
} Impact;

typedef struct {
    float line_a[A_ROUND_TRIP], line_b[B_ROUND_TRIP];
    Allpass dispersion_a[A_SECTIONS], dispersion_b[B_SECTIONS];
    unsigned index_a, index_b, phase, fir_index;
    float fir[2 * FIR_RING];
    float input_dc, input_body, previous_input, attack, pickup_peak;
    Loss loss_a, loss_b;
    Tone tone_mid, tone_side;
    Interpolator mid, side;
    float width, mix, dwell, tone, gain_a, gain_b;
    float target_gain_a, target_gain_b;
    uint8_t initialized, decay, presses, cancel;
    uint16_t foot_route;
    uint32_t rng;
    unsigned impact_active, impact_samples;
    Impact impact[KICK_VOICES];
    float thump_x, thump_y, noise;
} Spring;

_Static_assert(sizeof(Spring) == 5792, "SPRING state manifest");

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

// Symmetric 24-tap Blackman low-pass at 4.3 kHz. The two end taps
// are zero. Evaluate once per tank sample, with no audio-rate table loads.
static float downsample(const float *x)
{
    return -.0000775066f * (x[1]  + x[22])
           -.0008123020f * (x[2]  + x[21])
           -.0027840858f * (x[3]  + x[20])
           -.0054772739f * (x[4]  + x[19])
           -.0060313310f * (x[5]  + x[18])
           +.0010108941f * (x[6]  + x[17])
           +.0216190014f * (x[7]  + x[16])
           +.0581023628f * (x[8]  + x[15])
           +.1053305186f * (x[9]  + x[14])
           +.1506056678f * (x[10] + x[13])
           +.1785140545f * (x[11] + x[12]);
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

static inline float reflect(Loss *s, float x)
{
    s->dc += .045f * (x - s->dc);
    x -= s->dc;
    float y = x + .027f * (s->previous - x);
    s->previous = x;
    return y;
}

static inline float colour(Tone *s, float x, float tone)
{
    s->low += (.35f + .57f * tone) * (x - s->low);
    s->high += (.033f + .052f * tone) * (s->low - s->high);
    return s->low - s->high;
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
    Impact *voice = s->impact;
    for (unsigned i = 0; i < KICK_VOICES; ++i) {
        if (!(s->impact_active & (1u << i))) {
            voice = s->impact + i;
            break;
        }
        if (s->impact[i].age > voice->age)
            voice = s->impact + i;
    }
    float strength = .15f + .09f * random_unit(s);
    *voice = (Impact){0, 14 + (random_bits(s) & 63u), strength,
                      .25f + .5f * random_unit(s)};
    s->impact_active |= 1u << (voice - s->impact);
    // Every press adds to the initial mechanical mode, including when
    // the oldest voice has already yielded its remaining small rattles.
    s->thump_x = limit(s->thump_x + strength, .65f);
    s->impact_samples = KICK_LENGTH;
}

static void kick_step(Spring *s, float *a, float *b, float *local)
{
    float thump = s->thump_x;
    s->thump_x = .9908f * thump - .0489f * s->thump_y;
    s->thump_y = .0489f * thump + .9908f * s->thump_y;
    *a = .58f * thump;
    *b = .45f * s->thump_y;
    *local = .62f * thump;

    for (unsigned bits = s->impact_active; bits; bits &= bits - 1) {
        unsigned i = __builtin_ctz(bits);
        Impact *voice = s->impact + i;
        unsigned age = voice->age++;
        if (age < 56) {
            s->noise += .36f * (2.f * random_unit(s) - 1.f - s->noise);
            float burst = .24f * voice->amplitude * s->noise * (1.f - age / 56.f);
            *a += voice->balance * burst;
            *b -= (1.f - voice->balance) * burst;
        }
        if (age == voice->next) {
            float bounce = voice->amplitude * (random_bits(s) & 1u ? .65f : -.49f);
            *a += voice->balance * bounce;
            *b += (1.f - voice->balance) * bounce;
            s->thump_y = limit(s->thump_y + .23f * bounce, .65f);
            voice->amplitude *= .68f;
            voice->next += 22 + (age >> 2) + (random_bits(s) & 63u);
        }
        if (voice->age == KICK_LENGTH)
            s->impact_active &= ~(1u << i);
    }
    *a = limit(*a, .42f);
    *b = limit(*b, .42f);
    if (!--s->impact_samples)
        s->thump_x = s->thump_y = s->noise = 0.f;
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
    return g + .043f * (rt60 - .3f) / (rt60 + .5f);
}

static inline void interpolate(Interpolator *s, float next)
{
    s->step = (next - s->value) * (1.f / RATE_DIV);
}

static inline float electric_driver(Spring *s, float input)
{
    s->input_dc += .0146f * (input - s->input_dc);
    float x = input - s->input_dc;
    float level = magnitude(x);
    s->input_body += .0133f * (level - s->input_body);
    float accent = 6.f * (level - s->input_body);
    s->attack *= .986f;
    if (accent > s->attack) s->attack = accent > 1.f ? 1.f : accent;

    float dwell = s->dwell * s->dwell;
    float drive = soft_drive(x * (.88f + 3.0f * dwell));
    float edge = limit(3.5f * (x - s->previous_input), .85f);
    s->previous_input = x;
    // Nonlinear drive at 48 kHz. The following decimator filters the
    // harmonics and emphasised leading edge before they enter the tank.
    float body = (.92f - .61f * s->dwell) * drive;
    float splash = (.05f + 2.5f * dwell) * (.23f + 1.5f * s->attack) * edge;
    return body + splash;
}

static void tank_step(Spring *s, float input, float width, int stereo)
{
    float kick_a = 0.f, kick_b = 0.f, local = 0.f;
    if (s->impact_samples)
        kick_step(s, &kick_a, &kick_b, &local);

    unsigned a = s->index_a, b = s->index_b;
    unsigned tap_a = a >= A_PICKUP ? a - A_PICKUP : a + A_ROUND_TRIP - A_PICKUP;
    unsigned tap_b = b >= B_PICKUP ? b - B_PICKUP : b + B_ROUND_TRIP - B_PICKUP;
    float return_a = s->line_a[a], return_b = s->line_b[b];
    float pickup_a = .81f * s->line_a[tap_a] + .19f * return_a;
    float pickup_b = .84f * s->line_b[tap_b] + .16f * return_b;

    float echo_a = s->gain_a * reflect(&s->loss_a, return_a);
    float echo_b = s->gain_b * reflect(&s->loss_b, return_b);
    // Near-orthogonal coupling spreads later arrivals without increasing
    // the loop gain. The passive loss filters darken successive passes.
    s->line_a[a] = disperse(s->dispersion_a, A_SECTIONS, .74f,
                           input + kick_a + .995f * echo_a + .098f * echo_b);
    s->line_b[b] = disperse(s->dispersion_b, B_SECTIONS, .69f,
                           .86f * input + kick_b + .995f * echo_b - .098f * echo_a);
    s->index_a = a + 1 == A_ROUND_TRIP ? 0 : a + 1;
    s->index_b = b + 1 == B_ROUND_TRIP ? 0 : b + 1;

    // A common pickup envelope tames sustained overload before colour and
    // stereo separation. Gain is unity throughout the normal playing range.
    float level_a = magnitude(pickup_a + local);
    float level_b = magnitude(pickup_b + local);
    float level = level_a > level_b ? level_a : level_b;
    s->pickup_peak *= .996f;
    if (level > s->pickup_peak) s->pickup_peak = level;
    float gain = s->pickup_peak > .44f ? .84f / (.40f + s->pickup_peak) : 1.f;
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
    float mix = .01f * llfx_bits(values, 0, 7);
    unsigned decay = llfx_bits(values, 7, 5);
    float dwell = .01f * llfx_bits(values, 12, 7);
    float tone = .01f * llfx_bits(values, 19, 7);
    float width = .01f * llfx_bits(values, 26, 7);
    unsigned foot_route = llfx_bits(values, 33, 1) | llfx_bits(values, 35, 9) << 1;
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
        s->mix = mix;
        s->tone = tone;
        s->dwell = dwell;
        s->width = width;
        s->gain_a = s->target_gain_a;
        s->gain_b = s->target_gain_b;
    }
    int stereo = width > 0.f || s->width > .00001f;
    if (!stereo && s->width != 0.f) {
        s->width = 0.f;
        s->side = (Interpolator){0};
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
        s->fir_index = (at - 1) & (FIR_RING - 1);
        if (!s->phase)
            tank_step(s, downsample(s->fir + at), width, stereo);
        s->phase = (s->phase + 1) & (RATE_DIV - 1);
        s->mid.value += s->mid.step;

        s->mix += .005f * (mix - s->mix);
        if (magnitude(mix - s->mix) < .00001f)
            s->mix = mix;
        if (s->mix == 0.f) {
            if (stereo) s->side.value += s->side.step;
            continue;
        }
        // Quadratic approximation to an equal-power mix, exact at the endpoints.
        float m = s->mix, d = 1.f - m;
        float dry = d * (1.f + .5f * m);
        float wet = (LLFX_FS * m) * (1.f + .5f * d);
        float mid = wet * s->mid.value;
        if (stereo) {
            s->side.value += s->side.step;
            float side = wet * s->side.value;
            audio[0] = llfx_audio_sample(dry * audio[0] + mid + side);
            audio[1] = llfx_audio_sample(dry * audio[1] + mid - side);
        } else {
            audio[0] = llfx_audio_sample(dry * audio[0] + mid);
            audio[1] = llfx_audio_sample(dry * audio[1] + mid);
        }
    }
}
