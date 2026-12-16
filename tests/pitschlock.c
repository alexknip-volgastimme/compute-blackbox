// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../modules/pedal-effects/pitschlock.c"

enum { FRAMES = 24000 };
static Pitschlock state;
static int32_t input[2 * FRAMES], output[2 * FRAMES], reference[2 * FRAMES];

static void process(const uint8_t *params, unsigned block)
{
    memset(&state, 0, sizeof state);
    memcpy(output, input, sizeof input);
    for (unsigned i = 0; i < FRAMES; i += block)
        llfx_process(&state, params, output + 2 * i, block);
}

static void tone(float hz, int vowel)
{
    for (unsigned i = 0; i < FRAMES; ++i) {
        float phase = TWOPI_F * hz * i / LLFX_SAMPLE_RATE;
        float value = .27f * sinf(phase);
        if (vowel) {
            value *= .33f;
            for (unsigned harmonic = 1; harmonic <= 16; ++harmonic) {
                float distance = (harmonic * hz - 900.f) / 150.f;
                value += .07f * expf(-.5f * distance * distance) * cosf(harmonic * phase);
            }
        }
        input[2 * i] = input[2 * i + 1] = (int32_t)(value * LLFX_FS);
    }
}

static double power(float hz)
{
    double real = 0, imaginary = 0;
    for (unsigned i = FRAMES / 2; i < FRAMES; ++i) {
        double phase = TWOPI_F * hz * i / LLFX_SAMPLE_RATE;
        real += output[2 * i] * cos(phase);
        imaginary += output[2 * i] * sin(phase);
    }
    return real * real + imaginary * imaginary;
}

static void correction_controls(uint8_t *p)
{
    // A held detuned note isolates SPEED. An already-wet formant path must
    // have no effect on the time base of its pitch correction.
    tone(225.5f, 0);
    p[SPEED] = 150;
    memset(&state, 0, sizeof state);
    memcpy(output, input, sizeof input);
    static float correction_at_block[FRAMES / 8];
    for (unsigned i = 0; i < FRAMES; i += 8) {
        llfx_process(&state, p, output + 2 * i, 8);
        correction_at_block[i / 8] = state.correction;
    }
    memset(&state, 0, sizeof state);
    memcpy(output, input, sizeof input);
    p[FORMANT] = 100;
    for (unsigned i = 0; i < FRAMES; i += 8) {
        llfx_process(&state, p, output + 2 * i, 8);
        assert(state.correction == correction_at_block[i / 8]);
    }
    assert(correction_at_block[400] < -.01f && correction_at_block[400] > -.35f);
    assert(correction_at_block[FRAMES / 8 - 1] < -.39f);
    p[SPEED] = 2;
    p[FORMANT] = 50;

    // Glide delays the movement between target notes, independently of
    // SPEED, when the tracker sees a continuous semitone-wide slide.
    float phase = 0.f;
    for (unsigned i = 0; i < FRAMES; ++i) {
        float change = bounds((i - 13500.f) / 9600.f, 0.f, 1.f);
        phase += TWOPI_F * (220.f + 13.1f * change) / LLFX_SAMPLE_RATE;
        input[2 * i] = input[2 * i + 1] = (int32_t)(.25f * sinf(phase) * LLFX_FS);
    }
    p[GLIDE] = 0;
    process(p, 8);
    assert(state.target == 58 && state.transition == 0.f);
    p[GLIDE] = 250;
    process(p, 8);
    assert(state.target == 58 && state.transition < -.02f);
    p[GLIDE] = 6;
}

int main(void)
{
    uint8_t p[] = {SNAP_CENTER + 100, 2, 6, 50, 100, 0, 0, GUITAR, 20};

    correction_controls(p);

    tone(225.5f, 0);
    process(p, 8);
    assert(power(220.f) > 15 * power(225.5f));
    memcpy(reference, output, sizeof output);
    process(p, 16);
    assert(!memcmp(reference, output, sizeof output));

    p[SNAP] = SNAP_CENTER + 50;
    process(p, 8);
    assert(state.wet == 1.f && fabsf(state.increment * LLFX_SAMPLE_RATE - 222.73f) < .3f);

    p[SNAP] = SNAP_CENTER - 100;
    process(p, 8);
    assert(power(231.14f) > 15 * power(225.5f));
    memcpy(reference, output, sizeof output);
    process(p, 16);
    assert(!memcmp(reference, output, sizeof output));

    tone(214.6f, 0);
    p[SNAP] = SNAP_CENTER - 50;
    process(p, 8);
    assert(state.wet == 1.f && fabsf(state.increment * LLFX_SAMPLE_RATE - 211.95f) < .3f);

    p[SNAP] = SNAP_CENTER;
    process(p, 8);
    assert(!memcmp(input, output, sizeof output));
    tone(110.3f, 1);
    p[RANGE] = VOCAL;
    p[FORMANT] = 0;
    process(p, 8);
    assert(state.wet == 1.f && fabsf(state.increment * LLFX_SAMPLE_RATE - 110.3f) < .3f);
    assert(power(4 * 110.3f) > 2 * power(8 * 110.3f));
    p[FORMANT] = 100;
    process(p, 8);
    assert(state.wet == 1.f && fabsf(state.increment * LLFX_SAMPLE_RATE - 110.3f) < .3f);
    assert(power(16 * 110.3f) > 2 * power(8 * 110.3f));

    p[MIX] = 0;
    process(p, 8);
    assert(!memcmp(input, output, sizeof output));
    p[MIX] = 100;
    p[FORMANT] = 50;
    p[SNAP] = SNAP_CENTER + 100;
    p[RANGE] = BASS;
    tone(31.55f, 0);
    process(p, 8);
    assert(state.voiced && fabsf(state.increment * LLFX_SAMPLE_RATE - 30.87f) < .2f);

    memset(input, 0, sizeof input);
    input[1000] = LLFX_FS / 2;
    input[1001] = LLFX_FS / 2;
    memcpy(output, input, sizeof input);
    for (unsigned i = 0; i < FRAMES; i += 8)
        llfx_process(&state, p, output + 2 * i, 8);
    assert(!state.voiced && !state.wet);
    process(p, 8);
    assert(!state.voiced && !memcmp(input, output, sizeof output));
    puts("PASS PITSCHLOCK bipolar SNAP, independent FORMANT, DMA partition, dry and low bass");
}
