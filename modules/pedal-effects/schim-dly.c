// SPDX-License-Identifier: GPL-3.0-or-later
#define PITCH_SEARCH_FRAMES 256
#include "pitch-grains.h"
#include "levels.h"

// PALINDROM DLY v3 halfband and RAW attack.
// TIME only clocks the PCM16 echo. A separate live SOLA voice runs at
// 24 kHz even during the first echo interval and across reverse turns.
enum {
    WET_RATE = 24000, MIN_TIME = 240, MAX_TIME = 28800,
    ECHO = MAX_TIME + 2, SPATIAL = 256, EDGE = 48,
    HISTORY = 1280, WIDTH = 880,
    QUIET_SAMPLES = 3360, QUIET_LEVEL = 12000, ATTACK_LEVEL = 24000
};

typedef struct {
    float even[2], odd[2];
} Halfband;

typedef struct {
    uint32_t controls[2], sync;
    unsigned phase, quiet, peak, raw_first;
    float wet_peak;
    unsigned period, target, recorded, triggered, pitch; // period is zero until configured
    unsigned cursor, valid;
    float ratio, ratio_target, amount, bass;
    Grain heads;
    int start, write, direction, read;
    unsigned remaining, continuous;
    unsigned spatial_pos, edge_pos, fade_pos, fade_left;
    float feedback, feedback_target, input_first, next[2], dc_in, dc_out;
    Halfband down, up[2];
    Filter lp[3];
    Poles poles[3];
    LlfxLevels levels;
} Engine;

typedef struct {
    Engine e;
    float spatial[SPATIAL];
    float edge[2 * EDGE];
    float history[HISTORY + WINDOW];
    int16_t pcm[ECHO];
} Schim;

_Static_assert(WIDTH + OFFSET + WINDOW + 4 + OFFSET / 8 + 20 <= HISTORY, "SOLA anchors");
_Static_assert(sizeof(Schim) == 64736, "SCHIM manifest state size");

INLINE float clamp(float x, float lo, float hi)
{
    return __builtin_fminf(__builtin_fmaxf(x, lo), hi);
}

INLINE float follow(float value, float target, float rate)
{
    if (value == target) return target;
    float difference = target - value;
    return __builtin_fabsf(difference) < .00001f ? target : value + rate * difference;
}

INLINE float sine(float phase)
{
    float y = lfo_sin(phase);
    return y + .225f * (y * __builtin_fabsf(y) - y);
}

INLINE float allpass(float x, float *z, float a)
{
    float y = *z + a * x;
    *z = x - a * y;
    return y;
}

// Same two-branch halfband as the NIETZSCHE DLY input. Use both phases
// separately for reconstruction, where the zero-stuffed input needs 2x gain.
INLINE float even(Halfband *h, float x)
{
    x = allpass(x, &h->even[0], .07986637f);
    return allpass(x, &h->even[1], .54532358f);
}

INLINE float odd(Halfband *h, float x)
{
    x = allpass(x, &h->odd[0], .28382924f);
    return allpass(x, &h->odd[1], .83441187f);
}

INLINE unsigned raw_peak(const int32_t *raw, unsigned i)
{
    int32_t l = llfx_raw_input_sample(raw, i, 0);
    int32_t r = llfx_raw_input_sample(raw, i, 1);
    unsigned a = l < 0 ? -l : l, b = r < 0 ? -r : r;
    return a > b ? a : b;
}

INLINE int attack(Engine *e, unsigned peak)
{
    if (e->quiet == QUIET_SAMPLES) {
        if (peak < ATTACK_LEVEL) return 0;
        e->quiet = 0;
        e->peak = peak;
        return 1;
    }
    // A roughly 10 ms peak release bridges cycles of a sustained low note.
    e->peak -= e->peak >> 8;
    if (peak > e->peak) e->peak = peak;
    if (e->peak >= QUIET_LEVEL) e->quiet = 0;
    else if (e->quiet < QUIET_SAMPLES) ++e->quiet;
    return 0;
}

// Limit only the pitch feed. The plain echo keeps its bandwidth.
INLINE Poles lowpass(float sn, float cs, float damping)
{
    float a = sn * damping;
    float norm = 1.f / (1.f + a);
    return (Poles){.5f * (1.f - cs) * norm, -2.f * cs * norm, (1.f - a) * norm};
}

static void tune_filter(Engine *e, float rate)
{
    float phase = (7600.f / WET_RATE) / __builtin_fmaxf(1.f, rate);
    float sn = sine(phase), cs = sine(phase + .25f);
    e->poles[0] = lowpass(sn, cs, .96592583f);
    e->poles[1] = lowpass(sn, cs, .70710678f);
    e->poles[2] = lowpass(sn, cs, .25881905f);
}

INLINE float tap(const Schim *s, unsigned w, float delay)
{
    unsigned n = (unsigned)delay;
    if (n >= s->e.valid) return 0.f;
    unsigned i = w + HISTORY - n;
    if (i >= HISTORY) i -= HISTORY;
    float a = s->history[i];
    float b = n + 1 < s->e.valid ? s->history[i ? i - 1 : HISTORY - 1] : 0.f;
    return a + (delay - n) * (b - a);
}

// Read valid taps immediately. Only the correlation search needs a full
// history. Never wait for TIME, re-arm on a note, or seek at an echo edge.
INLINE float shimmer(Schim *s, float x)
{
    Engine *e = &s->e;
    e->amount = follow(e->amount, e->pitch == 24 ? 0.f : 1.f, .006f);
    if (!e->amount) {
        if (e->valid) {
            e->valid = e->heads.step = e->heads.pending = 0;
            e->bass = 0.f;
            for (unsigned i = 0; i < 3; ++i) e->lp[i] = (Filter){0};
        }
        return 0.f;
    }
    // Track the glide, not the knob. Switching IIR poles directly on
    // alternate blocks can amplify even a single impulse indefinitely.
    if (!(e->cursor & 15) && e->ratio != e->ratio_target)
        tune_filter(e, e->ratio);
    e->bass += .012f * (x - e->bass);
    x = filter(e->lp, e->poles[0], x - e->bass, 2.f);
    x = filter(e->lp + 1, e->poles[1], x, 2.f);
    x = filter(e->lp + 2, e->poles[2], x, 2.f);
    unsigned w = e->cursor;
    s->history[w] = x;
    if (w < WINDOW) s->history[w + HISTORY] = x;
    e->cursor = w + 1 == HISTORY ? 0 : w + 1;
    if (e->valid < HISTORY) ++e->valid;
    if (e->ratio != e->ratio_target) {
        float delta = e->ratio_target - e->ratio;
        if (__builtin_fabsf(delta) < .0001f) {
            e->ratio = e->ratio_target;
            tune_filter(e, e->ratio);
        } else e->ratio += .004f * delta;
    }
    PitchHeads h = pitch_heads_ring(&e->heads, e->valid == HISTORY ? s->history : 0,
                                    HISTORY, w, WIDTH, (1.f - e->ratio) / WIDTH);
    float a = tap(s, w, h.first), b = tap(s, w, h.second);
    return e->amount * (b + h.gain * (a - b));
}

INLINE int wrap(int i)
{
    if (i < 0) return i + ECHO;
    return i >= ECHO ? i - ECHO : i;
}

INLINE void fade(Engine *e)
{
    e->fade_pos = e->edge_pos;
    e->fade_left = EDGE;
}

static void launch(Engine *e, unsigned reverse)
{
    // Always consume a full capture at unity speed. Reading before
    // writing lets both directions share the same 1.2 second ring.
    unsigned span = e->recorded;
    e->recorded = e->triggered = 0;
    e->period = e->target;
    e->remaining = span;
    e->read = e->start;
    if (reverse) {
        e->read = wrap(e->read + e->direction * ((int)span - 1));
        e->direction = -e->direction;
    }
    e->write = e->start = wrap(e->read + e->direction * (int)span);
    unsigned straight = !reverse && span == e->period;
    if (!straight || !e->continuous) fade(e);
    e->continuous = straight;
}

INLINE float playback(Schim *s)
{
    Engine *e = &s->e;
    float x = 0.f;
    if (e->remaining) {
        x = s->pcm[e->read] * (1.f / 8192.f);
        e->read = wrap(e->read + e->direction);
        --e->remaining;
    }
    // Smooth only the reversing signal, before it recirculates. The
    // outgoing 2 ms and the new capture occupy disjoint halves here.
    if (e->fade_left) {
        float t = (EDGE - e->fade_left--) * (1.f / EDGE);
        if (!e->fade_pos) e->fade_pos = 2 * EDGE;
        float last = s->edge[--e->fade_pos];
        x = last + t * t * (3.f - 2.f * t) * (x - last);
    }
    s->edge[e->edge_pos] = x;
    if (++e->edge_pos == 2 * EDGE) e->edge_pos = 0;
    return x;
}

INLINE void record(Schim *s, float x, int active)
{
    Engine *e = &s->e;
    x = clamp(x * 8192.f, -32767.f, 32767.f);
    if (active) x += x < 0.f ? -.5f : .5f;
    s->pcm[e->write] = (int16_t)x;
    e->write = wrap(e->write + e->direction);
    ++e->recorded;
}

// Pan the echo and live pitch in opposite directions. A moving short tap
// keeps single notes wide as the pan crosses centre. Both contributions
// cancel in mono and stay out of the feedback loop.
INLINE void stereo(Schim *s, float echo, float pitch, float pair[2])
{
    unsigned pos = s->e.spatial_pos++;
    float mid = echo + pitch;
    s->spatial[pos & (SPATIAL - 1)] = mid;
    // At 24 kHz one cycle takes 2.73 s. The tap travels 6–10.5 ms.
    float ramp = (pos & 65535u) * (1.f / 16384.f) - 2.f;
    float pan = __builtin_fabsf(ramp) - 1.f;
    float delay = 198.f + 54.f * ramp * (pan - 1.f);
    unsigned n = (unsigned)delay;
    float a = s->spatial[(pos - n) & (SPATIAL - 1)];
    float b = s->spatial[(pos - n - 1) & (SPATIAL - 1)];
    float spread = a + (delay - n) * (b - a);
    float side = .38f * pan * (echo - pitch) + .62f * spread;
    pair[0] = mid + side;
    pair[1] = mid - side;
}

static void configure(Engine *e, const uint8_t *p, uint32_t sync)
{
    float time = llfx_sync_frames(p, 48.f * llfx_bits(p, 0, 16));
    e->target = (unsigned)(clamp(.5f * time, MIN_TIME, MAX_TIME) + .5f);
    llfx_levels_set(&e->levels, p[6], p[5]);
    e->feedback_target = clamp(p[4], 0.f, 100.f) * .01f;
    unsigned pitch = p[2] > 48 ? 48 : p[2];
    if (!e->period || e->pitch != pitch) {
        e->pitch = pitch;
        e->ratio_target = exp2_control(((int)pitch - 24) * (1.f / 12.f));
    }
    if (!e->period) {
        e->period = e->target;
        e->quiet = QUIET_SAMPLES;
        e->direction = 1;
        e->continuous = 1;
        e->feedback = e->feedback_target;
        e->ratio = e->ratio_target;
        tune_filter(e, e->ratio);
        e->amount = pitch == 24 ? 0.f : 1.f;
    }
    e->controls[0] = llfx_clock_word(p, 0);
    e->controls[1] = llfx_clock_word(p, 4);
    e->sync = sync;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Schim *s = state;
    Engine *e = &s->e;
    if (p[LLFX_RESET] && e->period) {
        // Invalidate the recording and reader without clearing the long ring.
        typedef unsigned __attribute__((may_alias)) Word;
        volatile Word *words = (volatile Word *)s;
        for (unsigned i = 0; i < __builtin_offsetof(Schim, history) / sizeof(Word); ++i)
            words[i] = 0;
    }
    uint32_t sync = llfx_clock_word(p, LLFX_SYNC_FRAMES);
    if (!e->period || e->sync != sync ||
        e->controls[0] != llfx_clock_word(p, 0) || e->controls[1] != llfx_clock_word(p, 4))
        configure(e, p, sync);
    const int32_t *raw = llfx_raw_input(p);
    float feedback = raw ? e->feedback_target : __builtin_fminf(e->feedback_target, .55f);
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        float mid = (float)llfx_mono(pcm) * (1.f / LLFX_FS);
        float pair[2];
        if (!e->phase) {
            pair[0] = e->next[0];
            pair[1] = e->next[1];
            e->input_first = mid;
            e->raw_first = raw ? raw_peak(raw, i) : 0;
        } else {
            unsigned peak = raw ? raw_peak(raw, i) : 0;
            if (e->raw_first > peak) peak = e->raw_first;
            // RAW re-aligns reverse captures only. A forward delay never
            // discards the previous phrase when the next note arrives.
            if (attack(e, peak) && p[7] && p[3]) {
                if (e->triggered && e->recorded) launch(e, p[3]);
                e->recorded = 0;
                e->start = e->write;
                e->triggered = 1;
                e->continuous = 0;
            }
            float input = .5f * (even(&e->down, mid) + odd(&e->down, e->input_first));
            unsigned playing = e->remaining;
            float wet = playback(s);
            e->feedback = follow(e->feedback, feedback, .003f);
            float clipped = clamp(wet * e->feedback * .99f, -1.75f, 2.f);
            // 45 Hz high-pass in the regeneration path.
            float fb = .99415f * (clipped - e->dc_in) + .9883f * e->dc_out;
            e->dc_in = clipped;
            e->dc_out = fb;
            // One transposer serves the live note and its returns. Blend
            // inside a single bounded feedback path, with no second loop.
            float source = input + fb;
            float voice = shimmer(s, source);
            float send = source * (1.f - .40f * e->amount) + .36f * voice;
            // Leave no rounding gain in a decaying, unexcited PCM16 loop.
            record(s, send, __builtin_fabsf(input) >= 1.f / 16384.f);
            stereo(s, wet, .72f * voice, pair);
            if (e->recorded == e->period) launch(e, p[3]);
            else if (playing && !e->remaining) fade(e);
            for (unsigned ch = 0; ch < 2; ++ch) {
                e->next[ch] = odd(&e->up[ch], pair[ch]);
                pair[ch] = even(&e->up[ch], pair[ch]);
            }
        }
        e->phase ^= 1;
        llfx_levels_tick(&e->levels);
        // Linked return trim after reconstruction. Let loud overlapping
        // voices recover together (100 ms) without changing regeneration.
        float peak = __builtin_fmaxf(__builtin_fabsf(pair[0]), __builtin_fabsf(pair[1]));
        e->wet_peak = __builtin_fmaxf(peak, .999792f * e->wet_peak);
        float trim = e->wet_peak > 1.1f ? .968f / e->wet_peak : .88f;
        float dry = e->levels.dry, wet = e->levels.wet * LLFX_FS * trim;
        if (dry == 1.f && wet == 0.f) continue;
        pcm[0] = pcm24(dry * pcm[0] + wet * pair[0]);
        pcm[1] = pcm24(dry * pcm[1] + wet * pair[1]);
    }
}
