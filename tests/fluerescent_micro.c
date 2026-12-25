// SPDX-License-Identifier: GPL-3.0-only
// Host WAV and timing checks. A separate native fixture exercises all eight
// voices together without adding an artificial pattern to the library build.
#ifdef __PI32V2__
#define llfx_process micro_process
#endif
#include "../modules/pedal-effects/fluerescent-micro.c"

#ifdef __PI32V2__
#undef llfx_process
#ifndef MICRO_STRESS_VOICES
#define MICRO_STRESS_VOICES 255u
#endif

typedef struct {
    Micro module;
    unsigned countdown;
} Stress;

void llfx_process(void *state, const uint8_t *p, int32_t *audio, unsigned frames)
{
    Stress *s = state;
    if (s->countdown < frames) {
        const MicroTables *tables = micro_tables();
        transport_control(&s->module, p, p[LEVEL] * (LLFX_FS * .008f));
        sound_controls(tables, &s->module, p);
        // Hit closed before open to measure all eight voices through the tail.
        for (unsigned i = 0; i < VOICES; ++i)
            if (MICRO_STRESS_VOICES & (1u << i)) trigger(tables, &s->module, i, 3);
        s->countdown += 12000;
    }
    s->countdown -= frames;
    micro_process(&s->module, p, audio, frames);
}

#elif defined(TEST_LIVE_FOOT)
int fluerescent_running(const void *state)
{
    return ((const Micro *)state)->running;
}

#else
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void defaults(uint8_t p[LLFX_PROCESS_BYTES])
{
    memset(p, 0, LLFX_PROCESS_BYTES);
    p[PATTERN] = 1;
    p[LEVEL] = 100;
    p[BD_PITCH] = p[SD_PITCH] = 12;
    p[BD_DECAY] = p[SD_DECAY] = 100;
    p[LLFX_BPM] = 120;
}

static void dry_and_controls(void)
{
    Micro s = {0};
    uint8_t p[LLFX_PROCESS_BYTES];
    int32_t dry[] = {12345, -54321, -3544321, 2376};
    int32_t audio[4];
    defaults(p);
    p[START_STOP] = p[BUTTON] = 1;
    memcpy(audio, dry, sizeof audio);
    llfx_process(&s, p, audio, 2);
    assert(!s.running && !memcmp(audio, dry, sizeof audio)); // saved START at initial load
    p[START_STOP] = 0;
    llfx_process(&s, p, audio, 2);
    assert(!s.running);
    p[START_STOP] = 1;
    llfx_process(&s, p, audio, 2);
    assert(s.running && s.transport.step == 1 && s.voice[KICK].age == 1);
    p[START_STOP] = 0;
    llfx_process(&s, p, audio, 2);
    assert(s.running && s.voice[KICK].age == 2);  // release
    p[START_STOP] = 1;
    llfx_process(&s, p, audio, 2);
    assert(!s.running && s.voice[KICK].age == 3);
    p[START_STOP] = 0;
    ++p[LLFX_FOOT_PRESSES];
    llfx_process(&s, p, audio, 2);
    assert(s.running && s.voice[KICK].age == 1);
    ++p[LLFX_FOOT_PRESSES];
    llfx_process(&s, p, audio, 2);
    assert(!s.running && s.voice[KICK].age == 2);

    for (unsigned i = 0; i < 30000; ++i) {
        memcpy(audio, dry, sizeof audio);
        llfx_process(&s, p, audio, 2);
        assert(audio[0] - dry[0] == audio[1] - dry[1]);
        assert(audio[2] - dry[2] == audio[3] - dry[3]);
    }
    assert(!s.active && !memcmp(audio, dry, sizeof audio));
}

static void momentary_controls(void)
{
    Micro s = {0};
    uint8_t p[LLFX_PROCESS_BYTES];
    defaults(p);
    p[BUTTON] = 1;
    p[LLFX_FOOT_PRESSES] = 255;
    p[START_STOP] = p[NEXT_BEAT] = 1;
    transport_control(&s, p, 0);
    assert(!s.running && s.transport.selected == 0);
    p[START_STOP] = p[NEXT_BEAT] = 0;
    transport_control(&s, p, 0);
    p[PREV_BEAT] = 1;
    for (unsigned i = 0; i < 32; ++i) transport_control(&s, p, 0);
    assert(!s.running && s.transport.selected == 19);
    p[PREV_BEAT] = 0;
    ++p[LLFX_FOOT_PRESSES];
    transport_control(&s, p, 0);
    assert(s.running && s.transport.active == 19);
    p[NEXT_BEAT] = 1;
    for (unsigned i = 0; i < 32; ++i) transport_control(&s, p, 0);
    assert(s.running && s.transport.selected == 0 && s.transport.active == 19);
    p[NEXT_BEAT] = 0;
    transport_control(&s, p, 0);
    p[NEXT_BEAT] = 1;
    transport_control(&s, p, 0);
    assert(s.transport.selected == 1 && s.transport.active == 19);
    p[NEXT_BEAT] = 0;
    p[PATTERN] = 7;
    transport_control(&s, p, 0);
    assert(s.transport.selected == 6);
    p[PREV_BEAT] = p[NEXT_BEAT] = 1;
    transport_control(&s, p, 0);
    assert(s.transport.selected == 6);
    ++p[LLFX_HOLD_CANCEL];
    ++p[LLFX_FOOT_PRESSES];
    transport_control(&s, p, 0);
    assert(s.running);
    p[START_STOP] = 1;
    ++p[LLFX_FOOT_PRESSES];
    transport_control(&s, p, 0);
    assert(!s.running);
    p[START_STOP] = 0;
    transport_control(&s, p, 0);
    assert(!s.running);
}

static void timing(void)
{
    const MicroTables *tables = micro_tables();
    enum { BPM = 137, BARS = 101 };
    for (unsigned index = 0; index < COUNT(tables->factory_patterns); ++index) {
        const Meter *m = &tables->factory_patterns[index].meter;
        Micro s = {.transport = {.active = index, .selected = index, .swing = 100}};
        unsigned bar_ticks = m->steps_per_bar * STEP_PHASE;
        assert(m->steps_per_bar == m->numerator * 16u / m->denominator);
        unsigned grouped = 0;
        for (unsigned i = 0; i < COUNT(m->groups); ++i) {
            assert(step_phase(m, grouped, 100) == grouped * STEP_PHASE);
            grouped += m->groups[i];
        }
        assert(grouped == m->steps_per_bar && grouped * m->bars <= MAX_STEPS);
        for (unsigned k = 1; k <= grouped; ++k)
            assert(step_phase(m, k, 100) > step_phase(m, k - 1, 100));
        unsigned frames = 0;
        for (unsigned bar = 0; bar <= BARS; ++bar) {
            unsigned steps = bar == BARS ? 1 : m->steps_per_bar;
            for (unsigned i = 0; i < steps; ++i) {
                unsigned n = (s.transport.next - s.transport.phase + 2 * BPM - 1) / (2 * BPM);
                frames += n;
                s.transport.phase += n * (2 * BPM);
                schedule(tables, &s);
                if (i == 0) {
                    unsigned exact = (bar * bar_ticks + 2 * BPM - 1) / (2 * BPM);
                    assert(frames == exact);
                }
            }
        }
        unsigned previous = s.transport.active;
        s.transport.selected = (index + 1) % COUNT(tables->factory_patterns);
        for (unsigned i = 1; i < m->steps_per_bar; ++i) {
            s.transport.phase = s.transport.next;
            schedule(tables, &s);
            assert(s.transport.active == previous);
        }
        s.transport.phase = s.transport.next;
        schedule(tables, &s);
        assert(s.transport.active == s.transport.selected && !s.transport.bar && s.transport.step == 1);
    }
}

static void choke_and_retrigger(void)
{
    const MicroTables *tables = micro_tables();
    Micro s = {.rng = 0x7d34a9u};
    trigger(tables, &s, OPEN_HAT, 3);
    for (unsigned i = 0; i < 1000; ++i) drum_sample(tables, &s);
    float previous = s.voice[OPEN_HAT].last;
    trigger(tables, &s, OPEN_HAT, 2);
    assert(drum_sample(tables, &s) == previous);
    trigger(tables, &s, CLOSED_HAT, 3);
    assert(s.active & (1u << OPEN_HAT));
    for (unsigned i = 0; i < 98; ++i) drum_sample(tables, &s);
    assert(!(s.active & (1u << OPEN_HAT)));
    assert(s.active & (1u << CLOSED_HAT));
}

static void put_int(FILE *f, unsigned x, unsigned bytes)
{
    for (unsigned i = 0; i < bytes; ++i) fputc((x >> (i * 8)) & 255, f);
}

static FILE *wave(const char *path, unsigned frames)
{
    FILE *f = fopen(path, "wb");
    assert(f);
    fwrite("RIFF", 1, 4, f);
    put_int(f, 36 + frames * 2, 4);
    fwrite("WAVEfmt ", 1, 8, f);
    put_int(f, 16, 4);
    put_int(f, 1, 2);
    put_int(f, 1, 2);
    put_int(f, LLFX_SAMPLE_RATE, 4);
    put_int(f, LLFX_SAMPLE_RATE * 2, 4);
    put_int(f, 2, 2);
    put_int(f, 16, 2);
    fwrite("data", 1, 4, f);
    put_int(f, frames * 2, 4);
    return f;
}

static void render(FILE *f, Micro *s, uint8_t *p, unsigned duration)
{
    for (unsigned i = 0; i < duration; i += 8) {
        int32_t stereo[16] = {0};
        unsigned block = duration - i < 8 ? duration - i : 8;
        llfx_process(s, p, stereo, block);
        for (unsigned j = 0; j < block; ++j) {
            assert(stereo[2*j] == stereo[2*j + 1]);
            assert(abs(stereo[2*j]) < LLFX_FS);
            put_int(f, (unsigned)(stereo[2*j] / 256), 2);
        }
    }
}

static void hit(FILE *f, uint8_t *p, unsigned voice, unsigned velocity, unsigned frames)
{
    const MicroTables *tables = micro_tables();
    Micro s = {.initialized = 1, .rng = 0xa5295ba7u, .gain = LLFX_FS * .8f};
    sound_controls(tables, &s, p);
    trigger(tables, &s, voice, velocity);
    render(f, &s, p, frames);
}

static void demos(char **paths)
{
    enum { HIT = LLFX_SAMPLE_RATE * 3 / 5 };
    uint8_t p[LLFX_PROCESS_BYTES];
    defaults(p);
    FILE *f = wave(paths[0], (VOICES + 3) * HIT * 2);
    for (unsigned i = 0; i < VOICES; ++i) {
        unsigned frames = i == CRASH ? HIT * 4 : HIT;
        hit(f, p, i, 2, frames);
        hit(f, p, i, 3, frames);
    }
    fclose(f);

    const unsigned pitch[] = {0, 12, 24, 12, 12};
    const unsigned decay[] = {100, 100, 100, 25, 200};
    f = wave(paths[1], 2 * COUNT(pitch) * HIT);
    for (unsigned voice = KICK; voice <= SNARE; ++voice) {
        for (unsigned j = 0; j < COUNT(pitch); ++j) {
            p[voice == KICK ? BD_PITCH : SD_PITCH] = pitch[j];
            p[voice == KICK ? BD_DECAY : SD_DECAY] = decay[j];
            hit(f, p, voice, 3, HIT);
        }
    }
    fclose(f);

    const unsigned examples[] = {1, 3, 17, 19, 20};
    const MicroTables *tables = micro_tables();
    unsigned lengths[COUNT(examples)], total = 0;
    for (unsigned i = 0; i < COUNT(examples); ++i) {
        const Meter *m = &tables->factory_patterns[examples[i] - 1].meter;
        lengths[i] = m->steps_per_bar * 2 * LLFX_SAMPLE_RATE / 8;
        total += lengths[i] + HIT;
    }
    f = wave(paths[2], total);
    for (unsigned i = 0; i < COUNT(examples); ++i) {
        Micro s = {0};
        defaults(p);
        p[PATTERN] = examples[i];
        int32_t audio[2] = {0};
        llfx_process(&s, p, audio, 1);
        p[START_STOP] = 1;
        render(f, &s, p, 8);
        p[START_STOP] = 0;
        render(f, &s, p, lengths[i] - 9);
        p[START_STOP] = 1;
        render(f, &s, p, HIT + 1);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    assert(argc == 1 || argc == 4);
    dry_and_controls();
    momentary_controls();
    timing();
    choke_and_retrigger();
    if (argc == 4) demos(argv + 1);
    printf("FLUERESCENT MICRO host checks passed, state %zu bytes\n", sizeof(Micro));
}
#endif
