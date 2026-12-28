// SPDX-License-Identifier: GPL-3.0-only
// FRAMESYNTH v2. FRAMERATE v2 clock, MIDIMASCHINE raw monophonic detector.
#include "llfx.h"
#include "midimaschine/pitch.h"
#define INLINE static inline
#include "../ettorebox/math.h"

enum { FOLLOW, FRAME, TRANSPOSE, QUANTIZE, RATE, DECAY = 6, HOLD,
       RANDOM, OFFSET, MIX, FLAGS };
enum { PCM = 9600, LIMIT = 4 * PCM, SEAM = 48, SCALE = 2048, FRACTION_BITS = 15, ONE = 1u << FRACTION_BITS };
_Static_assert(LLFX_SAMPLE_RATE == 48000, "native frame clock");

typedef struct {
    unsigned chance, triplets;
    float period;
} Controls;

// Every stored code represents one 48 kHz sample. Only manual windows
// longer than 200 ms need delta coding (up to 800 ms at -24 st).
typedef union {
    int16_t pcm[PCM];
    uint8_t delta[LIMIT / 2];
} Audio;

typedef struct {
    int value, step;
} Predictor;

typedef struct {
    unsigned slot, valid, packed;
    unsigned phase, held, origin;
    float last, from, inverse;
    unsigned seam;
    Predictor decoder;
    int next, first, peak;
} Voice;

typedef struct {
    // Two playback heads and a recording area. Rotate ownership at commit,
    // never copy a frame or overwrite the outgoing voice during DECAY.
    Audio audio[3];
    Voice voice[2];
    unsigned active, pending, duration, remaining, index, slot, packed;
    unsigned fade, delay;
    float weight, slope;
    unsigned previous, crossing, steepest;
    Predictor encoder;
    int first, peak;
} Channel;

typedef struct {
    Channel ch[2];
    PitchDetector detector;
    uint32_t rate_rng;
    unsigned cycle_left, votes, stale, controls;
    unsigned loop;
    float fraction, candidate, note, period, mix, target, delta, level;
    unsigned mix_left;
    uint8_t initialized, running, momentary, presses, cancel, blocked;
} Framesynth;
_Static_assert(sizeof(Framesynth) == 118220, "manifest state size");

static uint32_t draw(uint32_t *rng)
{
    *rng = *rng * 1664525u + 1013904223u;
    return *rng;
}

static unsigned cycle_duration(Framesynth *s, const Controls *c)
{
    float period = c->period;
    if (c->chance && (c->chance == 100 ||
            (draw(&s->rate_rng) >> 16) * 100u < c->chance * 65536u)) {
        unsigned choice = draw(&s->rate_rng) >> (c->triplets ? 29 : 30);
        unsigned exponent = choice & 3u;
        if (choice >= 4) period *= (float)(1u << exponent) * (1.f / 3.f);
        else period *= (float)(1u << (exponent + (exponent >= 2))) * .25f;
    }

    // Carry fractional frames across real cycle boundaries, including randomized ones.
    unsigned frames = (unsigned)period;
    s->fraction += period - (float)frames;
    if (s->fraction >= 1.f) {
        s->fraction -= 1.f;
        ++frames;
    }
    return frames ? frames : 1;
}

// Transpose and quantization change only the wrap point. Manual mode
// starts without a pitch lock and never borrows the tracker's frequency.
static void configure(Framesynth *s, const uint8_t *p)
{
    s->controls = llfx_clock_word(p, 0);
    float shift = (int)p[TRANSPOSE] - 24;
    float length;
    if (!p[FOLLOW]) {
        length = (48.f * p[FRAME]) * eb_expf(-shift * (LN2_F / 12.f));
    } else if (s->period) {
        float note = s->note;
        note += ((int)(note + .5f) - note) * (.01f * p[QUANTIZE]);
        length = (48000.f / 440.f) * eb_expf((69.f - note - shift) * (LN2_F / 12.f));
    } else {
        return; // Keep a valid manual loop until the first raw lock.
    }
    s->loop = (unsigned)(ONE * smaller(LIMIT, larger(8.f, length)) + .5f);
}

static unsigned observe(Framesynth *s, Pitch pitch, unsigned follow)
{
    // Reject aperiodic observations. Reconfirm a jump before updating the
    // loop period. Keep the last good pitch through breath, noise and rests.
    float threshold = s->period && s->stale < 4800 ? .0008f : .006f;
    if (!pitch.period || pitch.confidence < .78f || s->level < threshold) {
        s->votes = 0;
        return 0;
    }
    float note = 69.f + (12.f * LOG2E_F) * eb_logf((DET_RATE / 440.f) / pitch.period);
    float distance = absv(note - s->note);
    if (!s->period || distance > .72f || s->stale > 4800) {
        if (absv(note - s->candidate) > .55f) s->votes = 0;
        s->candidate = note;
        unsigned need = pitch.confidence < .85f ? 4 : (distance > 5.f ? 3 : 2);
        if (++s->votes < need) return 0;
        // An attack can precede either channel's swap. Keep its old note
        // separately, even if a new lock arrives before capture completes.
        for (unsigned j = 0; j < 2; ++j) {
            Channel *c = s->ch + j;
            if (follow && c->voice[c->active].valid) c->previous = s->loop;
        }
        s->note = note;
    } else {
        s->note += .45f * (note - s->note);
    }
    s->votes = s->stale = 0;
    s->period = (48000.f / 440.f) * eb_expf((69.f - s->note) * (LN2_F / 12.f));
    return 1;
}

// Symmetric four-bit adaptive differential PCM. The first value is stored
// literally. A 1x read needs just one new prediction per sample. Reset the
// predictor at the loop boundary, including when a shorter period is set.
INLINE int predict(Predictor *d, unsigned code)
{
    int m = code & 7;
    int delta = ((2*m+1) * d->step) >> 3;
    int y = d->value + (code & 8 ? -delta : delta);
    d->value = y < -32768 ? -32768 : y > 32767 ? 32767 : y;
    int step = (d->step * (m < 4 ? 230 : 307 + (m-4)*64)) >> 8;
    d->step = step < 4 ? 4 : step > 32768 ? 32768 : step;
    return d->value;
}

INLINE int16_t encode(int32_t sample)
{
    int word = (sample + SCALE/2) >> 11;
    return word > INT16_MAX ? INT16_MAX : (int16_t)word;
}

static void record(Channel *c, int16_t sample)
{
    Audio *audio = &c->audio[c->slot];
    unsigned i = c->index++;
    if (!c->packed) {
        audio->pcm[i] = sample;
        if (i && sample > 0 && audio->pcm[i-1] <= 0) {
            unsigned rise = sample - audio->pcm[i-1];
            if (rise > c->steepest) {
                c->steepest = rise;
                c->crossing = i;
            }
        }
        return;
    }
    int magnitude = sample < 0 ? -sample : sample;
    if (!i || magnitude > c->peak) c->peak = magnitude;
    Predictor *d = &c->encoder;
    if (!i) {
        c->first = d->value = sample;
        d->step = 128;
        return;
    }
    int diff = sample - d->value;
    unsigned m = (unsigned)((diff < 0 ? -diff : diff) * 4) / (unsigned)d->step;
    unsigned code = (m > 7 ? 7 : m) | (diff < 0 ? 8 : 0);
    predict(d, code);
    if (i & 1) audio->delta[i/2] = code;
    else audio->delta[i/2-1] |= code << 4;
}

static void capture(Channel *c, unsigned loop)
{
    unsigned n = (loop + ONE - 1) >> FRACTION_BITS;
    c->steepest = c->crossing = 0;
    c->duration = c->pending;
    c->packed = n > PCM;
    c->remaining = n;
    c->index = c->pending = 0;
    // End the old transition continuously if the next frame arrives early.
    if (c->fade > n) {
        c->fade = n;
        c->slope = c->weight / n;
    }
}

static void replace(Channel *c, unsigned loop, unsigned decay, const Channel *left)
{
    Voice *old = &c->voice[c->active];
    old->held = c->previous ? c->previous : loop;
    c->previous = 0;
    c->active ^= 1;
    Voice *v = &c->voice[c->active];
    unsigned free_slot = v->slot;
    v->slot = c->slot;
    c->slot = free_slot;
    v->valid = c->index;
    v->packed = c->packed;
    v->phase = 0;
    v->seam = 0;
    v->first = c->first;
    v->peak = c->peak;
    v->origin = c->crossing;
    // For sustained tones align coincident crossings once at the swap.
    // The sample increment remains unity for the entire new traversal.
    if (left && left->weight == 1.f && left->fade)
        v->origin = left->voice[left->active].origin;
    if (decay && old->valid && !v->packed && !old->packed) {
        int start = (int)(old->phase + v->origin*ONE) - (int)(old->origin*ONE);
        if (start < 0) start += (int)loop;
        if (start >= (int)loop) start -= (int)loop;
        if (start >= 0 && (unsigned)start < loop && (unsigned)start < v->valid*ONE)
            v->phase = start;
    }
    unsigned fade = old->valid ? (unsigned)(c->duration * (.01f * decay) + .5f) : 0;
    c->fade = fade < SEAM ? SEAM : fade;
    c->weight = 1.f;
    c->slope = 1.f / c->fade;
}

INLINE int decode(const Audio *audio, Predictor *decoder, unsigned i)
{
    unsigned byte = audio->delta[i/2];
    return predict(decoder, (i & 1) ? byte >> 4 : byte & 15);
}

static float play(Channel *c, Voice *v, unsigned loop, int16_t live)
{
    Audio *audio = &c->audio[v->slot];
    // Continue the captured timeline behind the read head. In FOLLOW the
    // maximum transposed bass period fits entirely in the PCM region.
    // A manual change across the storage limit takes effect on the next
    // RATE capture. Never index a sample until it has actually been written.
    if (!v->packed && v->valid < PCM) audio->pcm[v->valid++] = live;
    if (loop > v->valid * ONE) loop = v->valid * ONE;
    unsigned pos = v->phase;
    if (pos >= loop) {
        pos -= loop;
        if (pos >= ONE) pos = 0; // abrupt shortening past the read head
        unsigned span = loop >> (FRACTION_BITS + 3);
        if (span < 2) span = 2;
        if (span > 32) span = 32;
        v->from = v->last;
        v->seam = span;
        v->inverse = 1.f / span;
    }
    unsigned i = pos >> FRACTION_BITS;
    int a, b;
    if (v->packed) {
        if (!i) {
            v->decoder.value = v->first;
            v->decoder.step = 128;
            a = v->first;
        } else a = v->next;
        b = v->next = i+1 < v->valid ? decode(audio, &v->decoder, i) : a;
    } else {
        a = audio->pcm[i];
        b = i+1 < v->valid ? audio->pcm[i+1] : a;
    }
    // Constant offset within each traversal. Only a wrap can change it.
    float fraction = (pos & (ONE-1)) * (1.f / ONE);
    float y = a + fraction * (b - a);
    // Bound predictor overshoot without changing the decoding history.
    if (v->packed) y = smaller(v->peak, larger(-v->peak, y));
    y *= SCALE;
    v->phase = pos + ONE;
    if (v->seam) {
        y += (v->from - y) * (v->seam * v->inverse);
        --v->seam;
    }
    v->last = y;
    return y;
}

static float process_channel(Channel *c, const Framesynth *s, const uint8_t *p, int32_t dry)
{
    unsigned loop = s->loop;
    if (c->delay) --c->delay;
    else if (c->pending) {
        if (c->remaining || !loop) c->pending = 0;
        else capture(c, loop);
    }
    int16_t sample = encode(dry);
    float wet = dry;
    Voice *v = &c->voice[c->active];
    if (v->valid && loop) {
        wet = play(c, v, loop, sample);
        if (c->fade) {
            Voice *tail = &c->voice[!c->active];
            float from = tail->valid ? play(c, tail, p[HOLD] ? tail->held : loop, sample) : dry;
            wet += (from - wet) * c->weight;
            c->weight = --c->fade * c->slope;
        }
    }
    if (c->remaining) {
        record(c, sample);
        if (!--c->remaining) {
            const Channel *left = !p[OFFSET] && c != s->ch ? s->ch : 0;
            replace(c, loop, p[DECAY], left);
        }
    }
    return wet;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Framesynth *s = state;
    const int32_t *raw = llfx_raw_input(p);
    unsigned momentary = p[FLAGS] >> 7;
    uint8_t presses = llfx_foot_presses(p, LLFX_FOOT_UP);
    unsigned held = llfx_foot_held(p, LLFX_FOOT_UP);
    unsigned fresh = !s->initialized;
    unsigned reset = p[LLFX_RESET];
    unsigned pressed = !fresh && !reset && s->cancel == p[LLFX_HOLD_CANCEL] && presses != s->presses;
    if (fresh) {
        s->rate_rng = 0xc651ab3bu;
        s->initialized = 1;
    }
    if (!fresh && (reset || s->cancel != p[LLFX_HOLD_CANCEL])) s->blocked = held;
    if (!held || pressed) s->blocked = 0;
    unsigned active = !momentary || (held && !s->blocked);
    unsigned restart = fresh || reset || !s->running || s->momentary != momentary || (momentary && pressed);
    s->momentary = momentary;
    s->presses = presses;
    s->cancel = p[LLFX_HOLD_CANCEL];
    s->running = active;
    if (reset) {
        forget_pitch(&s->detector);
        s->votes = s->stale = 0;
        s->level = s->period = 0;
        s->loop = 0;
    }
    if (active && restart && (fresh || reset || !s->mix)) {
        s->cycle_left = 0;
        s->fraction = .5f;
        for (unsigned j = 0; j < 2; ++j) {
            Channel *c = s->ch + j;
            c->voice[0].valid = c->voice[1].valid = 0;
            c->voice[0].slot = 0;
            c->voice[1].slot = 1;
            c->slot = 2;
            c->remaining = c->fade = c->pending = c->delay = 0;
            c->previous = 0;
        }
    }
    unsigned changed = fresh || reset || s->controls != llfx_clock_word(p, 0);
    const Controls ctl = {
        .period = llfx_sync_frames(p, 48.f * llfx_bits(p, RATE * 8, 16)),
        .chance = p[RANDOM], .triplets = (p[FLAGS] >> 1) & 1
    };
    unsigned attack = (p[FLAGS] & 1) ? p[LLFX_INPUT_ATTACK] : 0;
    float target = active ? .01f * p[MIX] : 0.f;
    if (fresh) s->mix = target;
    if (s->target != target) {
        s->target = target;
        s->mix_left = SEAM;
        s->delta = (target - s->mix) * (1.f / SEAM);
    }
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        if (raw) {
            float x = (llfx_raw_input_sample(raw,i,0) + llfx_raw_input_sample(raw,i,1)) *
                      (1.f / (2 * LLFX_FS));
            if (!s->period && s->level < .006f && absv(x) >= .006f) {
                forget_pitch(&s->detector);
                s->votes = 0;
            }
            s->level = larger(absv(x), s->level * .9998f);
            Pitch pitch;
            if (s->stale < 48000) ++s->stale;
            if (detect(&s->detector, x, 1, &pitch)) changed |= observe(s, pitch, p[FOLLOW]) && p[FOLLOW];
        }
        if (changed) {
            configure(s, p);
            changed = 0;
        }
        unsigned rephase = restart || attack == i + 1;
        if (active && s->loop && (rephase || !s->cycle_left)) {
            if (rephase) s->fraction = .5f;
            restart = 0;
            s->cycle_left = cycle_duration(s, &ctl);
            for (unsigned j = 0; j < 2; ++j) {
                Channel *c = s->ch + j;
                // On an explicit attack discard only the unfinished write.
                // Regular ticks never truncate a capture longer than RATE.
                if (rephase) c->remaining = 0;
                c->pending = s->cycle_left;
                c->delay = j ? (unsigned)(s->cycle_left * (.005f * p[OFFSET]) + .5f) : 0;
            }
        }
        if (active && s->cycle_left) --s->cycle_left;
        if (active || s->mix_left) {
            for (unsigned j = 0; j < 2; ++j) {
                float dry = pcm[j];
                float wet = process_channel(&s->ch[j], s, p, pcm[j]);
                if (s->mix && dry != wet) pcm[j] = llfx_audio_sample(dry + (wet - dry) * s->mix);
            }
            if (s->mix_left) {
                s->mix += s->delta;
                if (!--s->mix_left) s->mix = s->target;
            }
        }
    }
}
