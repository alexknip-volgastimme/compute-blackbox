// SPDX-License-Identifier: GPL-3.0-only
#include "dsp.h"

enum { KICK, SNARE, PERC, LOW_TOM, HIGH_TOM, CLOSED_HAT, OPEN_HAT, CRASH, VOICES };
enum { DRUM_RATE = 24000, STEP_PHASE = LLFX_SAMPLE_RATE * 60 / 4, MAX_STEPS = 40 };
enum { KICK_MODES = 6, SNARE_MODES = 4, SNARE_BANDS = 4, PULSES = 4, RETRIGGER = 24 };
enum { SNARE_NOISE_END = DRUM_RATE * 75 / 1000 };
enum { PATTERN, START_STOP, SWING, LEVEL, BD_PITCH, BD_DECAY, SD_PITCH, SD_DECAY, BUTTON, PREV_BEAT, NEXT_BEAT };

typedef struct {
    uint8_t numerator, denominator, bars, triplet, steps_per_bar, groups[5];
} Meter;

typedef struct {
    uint16_t offset;
    Meter meter;
} FactoryPattern;

// Format reserved for four future slots. One little-endian word per step.
typedef struct {
    uint8_t version, reserved;
    Meter meter;
    uint16_t hits[MAX_STEPS];
} UserPattern;

_Static_assert(4 * sizeof(UserPattern) == 368, "user pattern bank size");

typedef struct {
    uint16_t end;
    float inverse_length;
} EnvelopePoint;

typedef struct {
    uint16_t start, end;
    uint32_t phase, increment;
    float gain, ratio, acceleration, cosine, sine;
} Pulse;

typedef struct {
    float b0, a1, a2;
} Band;

#include "fluerescent-micro-model.h"

// As in NAM, a local call gives the current PC inside the relocated image.
// The aligned word before the helper holds the assembler-resolved offset.
#ifdef __PI32V2__
__asm__(".text\n.balign 4\n.Lmicro_offset:\n.long micro_data - .Lmicro_offset\n"
        ".local micro_tables\nmicro_tables:\n"
        "r2 = rets\nnop\ncall .Lmicro_pc\n.Lmicro_pc:\nr0 = rets\nr0 += -12\n"
        "r1 = [r0+0]\nr0 += r1\nrets = r2\nrts\n");
extern const MicroTables *micro_tables(void);
#else
static inline const MicroTables *micro_tables(void) { return &micro_data; }
#endif

enum { PERC_START = 42 };

#define COUNT(array) (sizeof(array) / sizeof((array)[0]))
_Static_assert(COUNT(((const MicroTables *)0)->factory_patterns) == 20, "factory selector size");

typedef struct {
    float fraction, time;
    unsigned segment;
} Envelope;

typedef struct {
    float gain, ratio;
    uint32_t phase;
} PulseState;

typedef struct {
    float last, carry, velocity;
    unsigned age;
} Voice;

typedef struct {
    Envelope envelope;
    float phase, bend1, bend2;
} Kick;

typedef struct {
    Envelope envelope;
    uint32_t phase[SNARE_MODES];
    uint32_t increment[SNARE_MODES];
    Filter filter[SNARE_BANDS];
    PulseState pulse[PULSES];
    unsigned pitch;
} Snare;

typedef struct {
    Envelope envelope;
    float phase, bend;
    PulseState pulse[PULSES];
} Perc;

typedef struct {
    float bend, energy;
    uint32_t phase;
} Tom;

typedef struct {
    Filter filter;
    float energy, choke;
} Cymbal;

typedef struct {
    uint32_t phase, next;
    uint8_t active, selected, bar, step, swing;
} Transport;

typedef struct {
    Voice voice[VOICES];
    Kick kick;
    Snare snare;
    Perc perc;
    Tom tom[2];
    Cymbal cymbal[3];
    Transport transport;
    uint32_t rng;
    unsigned active, half;
    uint8_t initialized, running, contacts, presses, cancel, button, pattern_value;
    uint8_t kick_decay, snare_decay, snare_pitch;
    float kick_speed, snare_speed, kick_pitch, gain, previous;
} Micro;

// Keep the manifest in sync with the native and host allocations.
_Static_assert(sizeof(Micro) == 480, "FLUERESCENT MICRO instance allocation");

INLINE float sine(const MicroTables *tables, uint32_t phase)
{
    unsigned index = phase >> 24;
    float fraction = (float)((phase >> 16) & 255) * (1.f / 256);
    return tables->sine_table[index] + (tables->sine_table[index + 1] - tables->sine_table[index]) * fraction;
}

INLINE uint32_t phase_word(float cycles)
{
    return (uint32_t)(cycles * 4294967296.f);
}

INLINE float white(Micro *s)
{
    uint32_t n = s->rng;
    n ^= n << 13;
    n ^= n >> 17;
    n ^= n << 5;
    s->rng = n;
    return (float)(int32_t)n * (1.7320508f / 2147483648.f);
}

INLINE float bandpass(Filter *s, const Band *b, float noise)
{
    float y = noise + s->z1;
    s->z1 = s->z2 - b->a1 * y;
    s->z2 = -noise - b->a2 * y;
    return b->b0 * y;
}

INLINE unsigned envelope_advance(Envelope *e, const EnvelopePoint *points,
                                 unsigned count, float speed)
{
    unsigned segment = e->segment;
    float time = e->time + speed;
    e->time = time;
    if (time >= points[segment].end && ++segment == count) return 0;
    e->segment = segment;
    e->fraction = 1.f - ((float)points[segment].end - time) * points[segment].inverse_length;
    return 1;
}

INLINE float envelope_value(const float *a, const float *b, unsigned i, float t)
{
    return a[i] + (b[i] - a[i]) * t;
}

static float kick_sample(const MicroTables *tables, Micro *s, unsigned age)
{
    Kick *k = &s->kick;
    const float *a = tables->kick_gain[k->envelope.segment];
    const float *b = tables->kick_gain[k->envelope.segment + 1];
    uint32_t phase = phase_word(k->phase);
    float sin_prev = 0.f, cos_prev = 1.f;
    float sin_n = sine(tables, phase), cos_n = sine(tables, phase + 0x40000000u);
    float twice_cos = 2.f * cos_n;
    float y = 0.f;
    for (unsigned i = 0; i < KICK_MODES * 2; i += 2) {
        float re = envelope_value(a, b, i, k->envelope.fraction);
        float im = envelope_value(a, b, i + 1, k->envelope.fraction);
        y += re * sin_n + im * cos_n;
        // All six partials share the same phase trajectory.
        float sin_next = twice_cos * sin_n - sin_prev;
        float cos_next = twice_cos * cos_n - cos_prev;
        sin_prev = sin_n;
        cos_prev = cos_n;
        sin_n = sin_next;
        cos_n = cos_next;
    }
    if (age >= 48) {
        k->phase = wrap1(k->phase + s->kick_pitch * (38.f + k->bend1 + k->bend2) / DRUM_RATE);
        k->bend1 *= .99638486f;
        k->bend2 *= .93278202f;
    }
    if (!envelope_advance(&k->envelope, tables->kick_points, COUNT(tables->kick_points),
                          age < 144 ? 1.f : s->kick_speed))
        s->active &= ~(1u << KICK);
    return y * .50f;
}

INLINE float pulse_sample(const MicroTables *tables, PulseState *state, const Pulse *pulse, unsigned age)
{
    if (age < pulse->start || age >= pulse->end) return 0.f;
    if (age == pulse->start) {
        state->gain = pulse->gain;
        state->ratio = pulse->ratio;
        state->phase = pulse->phase;
    }
    float gain = state->gain;
    state->gain *= state->ratio;
    state->ratio *= pulse->acceleration;
    if (!pulse->increment) return gain * pulse->cosine;
    uint32_t phase = state->phase;
    state->phase += pulse->increment;
    return gain * (pulse->cosine * sine(tables, phase + 0x40000000u) + pulse->sine * sine(tables, phase));
}

static float snare_sample(const MicroTables *tables, Micro *s, unsigned age)
{
    Snare *sd = &s->snare;
    const float *a = tables->snare_gain[sd->envelope.segment];
    const float *b = tables->snare_gain[sd->envelope.segment + 1];
    float f = sd->envelope.fraction, y = 0.f;
    for (unsigned i = 0; i < SNARE_MODES; ++i) {
        y += envelope_value(a, b, i, f) * sine(tables, sd->phase[i]);
        sd->phase[i] += sd->increment[i];
    }
    if (sd->envelope.time < SNARE_NOISE_END) {
        const Band *bands = tables->snare_filters[sd->pitch];
        for (unsigned i = 0; i < tables->snare_band_count[sd->pitch]; ++i) {
            float noise = bandpass(&sd->filter[i], &bands[i], white(s));
            y += envelope_value(a, b, SNARE_MODES + i, f) * noise;
        }
    }
    if (age < 128) {
        float attack = 0.f;
        for (unsigned i = 0; i < PULSES; ++i)
            attack += pulse_sample(tables, &sd->pulse[i], &tables->snare_pulses[i], age);
        y += attack * (age < 5 ? (float)age * .2f : 1.f);
    }
    if (!envelope_advance(&sd->envelope, tables->snare_points, COUNT(tables->snare_points),
                          age < 120 ? 1.f : s->snare_speed))
        s->active &= ~(1u << SNARE);
    return y * .29f;
}

static float perc_sample(const MicroTables *tables, Micro *s, unsigned age)
{
    Perc *p = &s->perc;
    float amp = envelope_value(tables->perc_gain[p->envelope.segment],
                               tables->perc_gain[p->envelope.segment + 1], 0, p->envelope.fraction);
    float y = 0.f;
    if (age >= PERC_START) {
        uint32_t phase = phase_word(p->phase);
        uint32_t harmonic = phase;
        for (unsigned i = 0; i < COUNT(tables->perc_harmonics); ++i) {
            y += tables->perc_harmonics[i][0] * sine(tables, harmonic) +
                 tables->perc_harmonics[i][1] * sine(tables, harmonic + 0x40000000u);
            harmonic += phase;
        }
        p->phase = wrap1(p->phase + (tables->perc_pitch + p->bend) * (1000.f / DRUM_RATE));
        p->bend *= tables->perc_bend_decay;
    }
    y *= amp;
    if (age < 104) {
        float attack = 0.f;
        for (unsigned i = 0; i < PULSES; ++i)
            attack += pulse_sample(tables, &p->pulse[i], &tables->perc_pulses[i], age);
        y += attack * (age < 15 ? (float)age * (1.f / 15) : 1.f);
    }
    if (!envelope_advance(&p->envelope, tables->perc_points, COUNT(tables->perc_points), 1.f))
        s->active &= ~(1u << PERC);
    return y * .72f;
}

INLINE float fade_in(unsigned age)
{
    return age < RETRIGGER ? (float)age * (1.f / RETRIGGER) : 1.f;
}

static float tom_sample(const MicroTables *tables, Micro *s, unsigned voice, unsigned age)
{
    Tom *t = &s->tom[voice - LOW_TOM];
    float y = sine(tables, t->phase) * t->energy;
    t->phase += phase_word((tables->tom_frequency[voice - LOW_TOM] + t->bend) * (1.f / DRUM_RATE));
    t->bend *= .99480521f;
    t->energy *= tables->tom_decay[voice - LOW_TOM];
    if (t->energy < .00004f) s->active &= ~(1u << voice);
    return y * .14f * fade_in(age);
}

static float cymbal_sample(const MicroTables *tables, Micro *s, unsigned voice, unsigned age)
{
    // At 24 kHz: hats are centered at 8 kHz, Q 4. Crash is a wider 5.7 kHz band.
    Cymbal *c = &s->cymbal[voice - CLOSED_HAT];
    float amp = c->energy;
    c->energy *= tables->cymbal_decay[voice - CLOSED_HAT];
    if (c->choke > 0.f) {
        amp *= c->choke;
        c->choke -= 1.f / 96;
        if (c->choke <= 0.f) c->energy = 0.f;
    }
    float noise = bandpass(&c->filter, voice == CRASH ? &tables->crash_filter : &tables->hat_filter, white(s));
    if (c->energy < .00006f) s->active &= ~(1u << voice);
    return noise * amp * fade_in(age);
}

static void trigger(const MicroTables *tables, Micro *s, unsigned voice, unsigned velocity)
{
    Voice *v = &s->voice[voice];
    v->carry = s->active & (1u << voice) ? v->last : 0.f;
    v->velocity = tables->velocities[velocity];
    v->age = 0;
    s->active |= 1u << voice;
    switch (voice) {
    case KICK:
        s->kick.envelope = (Envelope){0};
        s->kick.phase = 0;
        s->kick.bend1 = 66.075012f;
        s->kick.bend2 = 80.f;
        break;
    case SNARE:
        s->snare.envelope = (Envelope){0};
        s->snare.pitch = s->snare_pitch;
        for (unsigned i = 0; i < SNARE_MODES; ++i) {
            s->snare.phase[i] = tables->snare_mode_phase[i];
            s->snare.increment[i] = phase_word(tables->snare_mode_hz[i] *
                tables->semitone_ratio[s->snare_pitch] / DRUM_RATE);
        }
        for (unsigned i = 0; i < SNARE_BANDS; ++i) s->snare.filter[i] = (Filter){0};
        break;
    case PERC:
        s->perc.envelope = (Envelope){0};
        s->perc.phase = 0;
        s->perc.bend = tables->perc_bend;
        break;
    case LOW_TOM:
    case HIGH_TOM:
        s->tom[voice - LOW_TOM].bend = voice == LOW_TOM ? 46.f : 74.f;
        s->tom[voice - LOW_TOM].energy = 1.f;
        s->tom[voice - LOW_TOM].phase = 0;
        break;
    default: {
        s->cymbal[voice - CLOSED_HAT] = (Cymbal){.energy = tables->cymbal_gain[voice - CLOSED_HAT]};
        if (voice == CLOSED_HAT && (s->active & (1u << OPEN_HAT))) {
            Cymbal *open = &s->cymbal[OPEN_HAT - CLOSED_HAT];
            if (open->choke <= 0.f) open->choke = 1.f;
        }
        break;
    }
    }
}

static uint32_t step_phase(const Meter *m, unsigned step, unsigned swing)
{
    if (step == m->steps_per_bar) return step * STEP_PHASE;
    unsigned offset = step, i = 0;
    while (m->groups[i] && offset >= m->groups[i]) offset -= m->groups[i++];
    unsigned group = m->groups[i];
    uint32_t phase = step * STEP_PHASE;
    if (m->triplet) {
        unsigned part = offset & 3;
        phase += (part == 3 ? 1 : part) * (STEP_PHASE / 3);
    }
    // Delay only the second sixteenth of a complete pair within a grouping.
    if ((offset & 1) && offset < group)
        phase += swing * (m->triplet ? STEP_PHASE / 800 : STEP_PHASE / 200);
    return phase;
}

static void schedule(const MicroTables *tables, Micro *s)
{
    Transport *t = &s->transport;
    const FactoryPattern *p = &tables->factory_patterns[t->active];
    if (t->step == p->meter.steps_per_bar) {
        t->phase -= t->next;
        t->step = 0;
        if (t->active != t->selected) {
            t->active = t->selected;
            p = &tables->factory_patterns[t->active];
            t->bar = 0;
        } else if (++t->bar == p->meter.bars) t->bar = 0;
    }
    uint16_t hits = tables->factory_hits[p->offset + t->bar * p->meter.steps_per_bar + t->step];
    // Trigger open first, so a simultaneous closed hit takes precedence.
    if (hits & (3u << (OPEN_HAT * 2))) trigger(tables, s, OPEN_HAT, (hits >> (OPEN_HAT * 2)) & 3);
    hits &= ~(3u << (OPEN_HAT * 2));
    for (unsigned v = 0; hits; ++v, hits >>= 2)
        if (hits & 3) trigger(tables, s, v, hits & 3);
    t->next = step_phase(&p->meter, ++t->step, t->swing);
}

INLINE float mix_voice(const MicroTables *tables, Micro *s, unsigned i)
{
    if (!(s->active & (1u << i))) return 0.f;
    Voice *v = &s->voice[i];
    unsigned age = v->age++;
    float y;
    switch (i) {
    case KICK: y = kick_sample(tables, s, age); break;
    case SNARE: y = snare_sample(tables, s, age); break;
    case PERC: y = perc_sample(tables, s, age); break;
    case LOW_TOM:
    case HIGH_TOM: y = tom_sample(tables, s, i, age); break;
    default: y = cymbal_sample(tables, s, i, age); break;
    }
    y *= v->velocity;
    if (age < RETRIGGER) y += v->carry * (1.f - fade_in(age));
    v->last = y;
    return y;
}

static float drum_sample(const MicroTables *tables, Micro *s)
{
    float sum = mix_voice(tables, s, KICK);
    sum += mix_voice(tables, s, SNARE);
    sum += mix_voice(tables, s, PERC);
    sum += mix_voice(tables, s, LOW_TOM);
    sum += mix_voice(tables, s, HIGH_TOM);
    sum += mix_voice(tables, s, CLOSED_HAT);
    sum += mix_voice(tables, s, OPEN_HAT);
    sum += mix_voice(tables, s, CRASH);
    return sum;
}

static void transport_control(Micro *s, const uint8_t *p, float level)
{
    Transport *t = &s->transport;
    unsigned contacts = p[START_STOP] | (p[PREV_BEAT] << 1) | (p[NEXT_BEAT] << 2);
    uint8_t presses = llfx_foot_presses(p, LLFX_FOOT_UP), cancel = p[LLFX_HOLD_CANCEL];
    unsigned next = s->running;
    // The host snapshot is read-only. Keep a pending selection across blocks
    // until the selector itself changes. Never fire a stored button level.
    if (!s->initialized || p[PATTERN] != s->pattern_value) {
        s->pattern_value = p[PATTERN];
        t->selected = p[PATTERN] - 1;
        if (t->selected >= 20) t->selected = 0;
    }
    if (!s->initialized) {
        s->rng = 0xa5295ba7u;
        s->gain = level;
        s->initialized = 1;
    } else if (cancel == s->cancel) {
        unsigned down = contacts & ~s->contacts;
        if ((down & 6) == 2) t->selected = t->selected ? t->selected - 1 : 19;
        if ((down & 6) == 4) t->selected = t->selected == 19 ? 0 : t->selected + 1;
        // A mapped parameter and FOOT CC can refer to the same contact.
        if ((down & 1) || (p[BUTTON] && s->button && ((presses - s->presses) & 1)))
            next ^= 1;
    }
    s->contacts = contacts;
    s->presses = presses;
    s->cancel = cancel;
    s->button = p[BUTTON];
    t->swing = p[SWING];
    if (next && !s->running) {
        t->active = t->selected;
        t->phase = t->next = t->step = t->bar = 0;
    }
    s->running = next;
}

static void sound_controls(const MicroTables *tables, Micro *s, const uint8_t *p)
{
    s->kick_pitch = tables->semitone_ratio[p[BD_PITCH]];
    s->snare_pitch = p[SD_PITCH];
    if (s->kick_decay != p[BD_DECAY]) {
        s->kick_decay = p[BD_DECAY];
        s->kick_speed = 100.f / s->kick_decay;
    }
    if (s->snare_decay != p[SD_DECAY]) {
        s->snare_decay = p[SD_DECAY];
        s->snare_speed = 100.f / s->snare_decay;
    }
}

void llfx_process(void *state, const uint8_t *p, int32_t *stereo, unsigned frames)
{
    Micro *s = state;
    float level = p[LEVEL] * (LLFX_FS * .008f);
    transport_control(s, p, level);
    if (!s->running && !s->active && s->previous == 0.f) {
        s->gain = level;
        s->half = (s->half + frames) & 1;
        return;
    }
    const MicroTables *tables = micro_tables();
    sound_controls(tables, s, p);
    unsigned increment = 2 * llfx_master_bpm(p);
    Transport *t = &s->transport;
    if (s->half) {
        int32_t wet = (int32_t)s->previous;
        stereo[0] += wet;
        stereo[1] += wet;
    }
    unsigned half = s->half, i = half * 2;
    for (; i < frames * 2; i += 4) {
        if (s->running) {
            if (t->phase >= t->next) schedule(tables, s);
            t->phase += increment;
        }
        s->gain += (level - s->gain) * .015625f;
        float current = drum_sample(tables, s) * s->gain;
        int32_t wet = (int32_t)(.5f * (s->previous + current));
        stereo[i] += wet;
        stereo[i + 1] += wet;
        if (i + 2 < frames * 2) {
            wet = (int32_t)current;
            stereo[i + 2] += wet;
            stereo[i + 3] += wet;
        }
        s->previous = current;
    }
    s->half = (half + frames) & 1;
}
