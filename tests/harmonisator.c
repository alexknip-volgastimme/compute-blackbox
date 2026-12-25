// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../modules/pedal-effects/harmonisator.c"

#define TAU 6.283185307179586

typedef struct {
    Harmonizer state;
    uint8_t port[LLFX_RAW_INPUT_PORT_BYTES];
    int32_t raw[2];
} Fixture;

static void start(Fixture *f, int trig)
{
    const uint8_t values[] = {20, 15, 25, 35, 34, 33, 50, trig};
    memset(f, 0, sizeof(*f));
    memcpy(f->port, values, sizeof(values));
    const int32_t *raw = f->raw;
    memcpy(f->port + LLFX_RAW_INPUT_OFFSET, &raw, sizeof(raw));
    f->port[LLFX_RESET] = 1;
}

static void process(Fixture *f, int32_t graph_l, int32_t graph_r, int32_t input, int32_t *pcm)
{
    f->raw[1] = input & 0xffffff;
    pcm[0] = graph_l;
    pcm[1] = graph_r;
    llfx_process(&f->state, f->port, pcm, 1);
    f->port[LLFX_RESET] = 0;
}

static void scales(void)
{
    const int cents[] = {0, 1, 2, 3, 4, 5, 6, 8, 10, 12, 15, 20, 25, 30, 40, 50,
                          100, 200, 300, 400, 500, 600, 700, 800, 900, 1000, 1100, 1200};
    for (unsigned i = 0; i < sizeof(cents)/sizeof(*cents); ++i) {
        for (int sign = -1; sign <= 1; sign += 2) {
            double ratio = 1. - phase_step(pitch_octaves(27 + sign * i)) * (SWEEP / 4294967296.);
            assert(fabs(1200. * log2(ratio) - sign * cents[i]) < .01);
        }
    }
    assert(glide_ticks(0) == MS && glide_ticks(33) == 80 * MS && glide_ticks(102) == 2000 * MS);
    for (unsigned i = 2; i <= 102; ++i) assert(glide_ticks(i) > glide_ticks(i - 1));
}

static void mix_and_delay(void)
{
    Fixture dry, wet, mixed;
    start(&dry, 0);
    start(&wet, 0);
    start(&mixed, 0);
    dry.port[MIX] = 0;
    wet.port[MIX] = 100;
    mixed.port[MIX] = 50;
    for (int i = 0; i < 8192; ++i) {
        int32_t d[2], w[2], m[2], left = 100 * i, right = 3 * i - 25000;
        process(&dry, left, right, 0, d);
        process(&wet, left, right, 0, w);
        process(&mixed, left, right, 0, m);
        assert(d[0] == left && d[1] == right && w[0] == w[1]);
        assert(abs(2 * m[0] - w[0] - left) < 4);
        assert(abs(2 * m[1] - w[1] - right) < 4);
    }
    // Anti-phase input cancels at the wet mono sum. No stereo dry leaks at 100%.
    start(&wet, 0);
    wet.port[MIX] = 100;
    for (unsigned i = 0; i < 8192; ++i) {
        int32_t out[2];
        process(&wet, 500000, -500000, 0, out);
        assert(out[0] == 0 && out[1] == 0);
    }

    unsigned arrival[2] = {0};
    for (unsigned j = 0; j < 2; ++j) {
        start(&wet, 0);
        wet.port[PITCH_A] = 27;
        wet.port[DELAY] = j * 80;
        wet.port[FEEDBACK] = 0;
        wet.port[MIX] = 100;
        for (unsigned i = 0; i < 5000; ++i) {
            int32_t out[2], input = i == 0 ? 4000000 : 0;
            process(&wet, input, input, 0, out);
            if (!arrival[j] && abs(out[0]) > 20000) arrival[j] = i;
        }
    }
    assert(arrival[0] >= SWEEP && arrival[0] <= SWEEP + 16);
    assert(arrival[1] - arrival[0] == 80 * 48);
    printf("first wet impulse at %u frames with zero DELAY, %u with 80 ms\n", arrival[0], arrival[1]);
}

static void glide_and_raw(void)
{
    Fixture f;
    start(&f, 1);
    f.port[PITCH_A] = 0;
    f.port[PITCH_B] = 54;
    f.port[GLIDE] = 102;  // 2000 ms; reverse the first glide before it finishes.
    f.port[MIX] = 100;
    unsigned hits = 0, previous_target = 0;
    float previous_pitch = -1.f;
    int32_t out[2];
    for (unsigned i = 0; i < 3 * LLFX_SAMPLE_RATE; ++i) {
        const unsigned second_pick = LLFX_SAMPLE_RATE * 6 / 5;
        int32_t raw = i < 65 || (i >= second_pick && i < second_pick + 65) ? -1000000 : 0;
        uint32_t previous_phase = f.state.c.phase;
        process(&f, 0, 0, raw, out);
        Controls *c = &f.state.c;
        assert(out[0] == 0 && out[1] == 0);   // RAW never enters the wet loop.
        if (i) assert(c->phase == previous_phase || c->phase == previous_phase + (uint32_t)c->phase_step);
        if (previous_target != c->use_b) {
            ++hits;
            if (hits == 2) assert(previous_pitch > .18f && previous_pitch < .22f);
        }
        if (i == LLFX_SAMPLE_RATE / 2) assert(fabsf(c->pitch.value + .5f) < .002f);
        if (i == LLFX_SAMPLE_RATE) assert(fabsf(c->pitch.value) < .002f);  // through unison
        assert(fabsf(c->pitch.value - previous_pitch) < .00005f);
        previous_pitch = c->pitch.value;
        previous_target = c->use_b;
    }
    assert(hits == 2 && !f.state.c.use_b && f.state.c.pitch.left);
    for (unsigned i = 0; i < LLFX_SAMPLE_RATE / 4; ++i) process(&f, 0, 0, 0, out);
    assert(f.state.c.pitch.value == -1.f && !f.state.c.pitch.left);

    start(&f, 1);
    memset(f.port + LLFX_RAW_INPUT_OFFSET, 0, sizeof(const int32_t *));
    for (unsigned i = 0; i < LLFX_SAMPLE_RATE / 2; ++i) {
        int32_t input = i % 1200 < 600 ? -4000000 : 3000000;
        process(&f, input, input, 0, out);
        assert(!f.state.c.use_b);
    }
    start(&f, 0);
    for (unsigned i = 0; i < 1000; ++i) process(&f, 0, 0, 2000000, out);
    assert(!f.state.c.use_b && f.state.c.pitch.target == pitch_octaves(20));

    // Turn TRIG on during sustain, then play an attack before its held
    // reference could decay if priming had measured an artificial edge.
    start(&f, 0);
    for (unsigned i = 0; i < LLFX_SAMPLE_RATE / 3; ++i) {
        if (i == 4001) f.port[TRIG] = 1;
        int32_t x = (int32_t)((i < 9600 ? 300000 : 900000) * cos(TAU * 110 * i / LLFX_SAMPLE_RATE));
        process(&f, 0, 0, x, out);
        if (i < 9600) assert(!f.state.c.use_b);
        if (i >= 9600 + ATTACK_TICK) assert(f.state.c.use_b);
    }
}

static void repeated_attacks(void)
{
    Fixture f;
    const unsigned picks[] = {0, 6240, 12480, 21600, 32640};
    for (unsigned phase = 0; phase < 4; ++phase) {
        start(&f, 1);
        unsigned hits = 0, last = 0, pick = 0;
        int32_t out[2];
        for (unsigned i = 0; i < 2 * LLFX_SAMPLE_RATE; ++i) {
            if (pick + 1 < sizeof(picks)/sizeof(*picks) && i == picks[pick + 1]) ++pick;
            double time = (double)i / LLFX_SAMPLE_RATE, age = (double)(i - picks[pick]) / LLFX_SAMPLE_RATE;
            int32_t x = (int32_t)(500000 * exp(-8 * age) * sin(TAU * 30.87 * time + .8 * phase));
            process(&f, 0, 0, x, out);
            if (last != f.state.c.use_b) ++hits;
            last = f.state.c.use_b;
        }
        assert(hits == sizeof(picks)/sizeof(*picks));
    }
    start(&f, 1);
    unsigned hits = 0, last = 0;
    for (unsigned i = 0; i < 4 * LLFX_SAMPLE_RATE; ++i) {
        double t = (double)i / LLFX_SAMPLE_RATE;
        double a = t < 2 ? 600000 : 600000 * exp(-5 * (t - 2));
        int32_t x = (int32_t)(a * (1 + .10 * sin(TAU * 5 * t)) * sin(TAU * 82.4 * t + .5 * sin(TAU * 6 * t)));
        int32_t out[2];
        process(&f, 0, 0, x, out);
        if (last != f.state.c.use_b) ++hits;
        last = f.state.c.use_b;
    }
    assert(hits == 1);

    // Phase cancellation in a sustained chord or bass dyad is not a new pick.
    for (unsigned chord = 0; chord < 2; ++chord) {
        start(&f, 1);
        hits = last = 0;
        for (unsigned i = 0; i < 3 * LLFX_SAMPLE_RATE; ++i) {
            double t = (double)i / LLFX_SAMPLE_RATE;
            double sample = sin(TAU * 82.41 * t);
            if (chord) sample += sin(TAU * 110 * t) + sin(TAU * 146.8 * t) + sin(TAU * 196 * t);
            else sample += sin(TAU * 87.31 * t);
            int32_t x = (int32_t)(.18 * LLFX_FS * fmin(1., t / .003) * sample);
            int32_t out[2];
            process(&f, 0, 0, x, out);
            if (last != f.state.c.use_b) ++hits;
            last = f.state.c.use_b;
        }
        assert(hits == 1);
    }
}

static void retune_live_feedback(void)
{
    Fixture f;
    start(&f, 1);
    f.port[PITCH_A] = 27;
    f.port[PITCH_B] = 0;
    f.port[DELAY] = 80;
    f.port[FEEDBACK] = 85;
    f.port[MIX] = 100;
    f.port[GLIDE] = 0;
    double real[2] = {0}, imag[2] = {0};
    for (unsigned i = 0; i < 14400; ++i) {
        double t = (double)i / LLFX_SAMPLE_RATE;
        double source = fmax(0., fmin(1., fmin((t - .015) / .004, (.052 - t) / .004)));
        int32_t x = (int32_t)(1200000 * source * sin(TAU * 400 * t));
        int32_t trigger = i >= 7200 && i < 7264 ? 1000000 : 0;
        int32_t out[2];
        process(&f, x, x, trigger, out);
        if (t >= .21 && t < .24) {
            double window = 1 - cos(TAU * (t - .21) / .03);
            for (unsigned j = 0; j < 2; ++j) {
                double phase = TAU * (200 + 200 * j) * t;
                real[j] += window * out[0] * cos(phase);
                imag[j] += window * out[0] * sin(phase);
            }
        }
    }
    assert(f.state.c.use_b && f.state.c.pitch.value == -1.f);
    assert(hypot(real[0], imag[0]) > 1e7);
    assert(hypot(real[0], imag[0]) > 8 * hypot(real[1], imag[1]));
}

static void long_regeneration(void)
{
    Fixture f;
    start(&f, 0);
    f.port[PITCH_A] = 27;
    f.port[DELAY] = 80;
    f.port[FEEDBACK] = 120;
    f.port[MIX] = 100;
    double power = 0;
    for (unsigned i = 0; i < 30 * LLFX_SAMPLE_RATE; ++i) {
        int32_t x = i < 5000 ? (int32_t)(1000000 * sin(TAU * 400 * i / LLFX_SAMPLE_RATE)) : 0;
        int32_t out[2];
        process(&f, x, x, 0, out);
        assert(abs(out[0]) < LLFX_FS && out[0] == out[1]);
        if (i >= 29 * LLFX_SAMPLE_RATE) power += (double)out[0] * out[0];
    }
    assert(sqrt(power / LLFX_SAMPLE_RATE) > 500000);
}

int main(void)
{
    scales();
    mix_and_delay();
    glide_and_raw();
    repeated_attacks();
    retune_live_feedback();
    long_regeneration();
    puts("HARMONISATOR control, RAW onset, glide, mix, delay and feedback probes passed");
    return 0;
}
