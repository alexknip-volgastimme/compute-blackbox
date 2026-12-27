// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

enum { TICK = 32, FADE_TICKS = 18 };
enum { TREMOLO, PAN, HARMONIC };
enum { SINE, TRIANGLE, SQUARE, BIAS, PHOTO };
enum { RATE, DEPTH, WAVE, MODE, WIDTH };

typedef struct {
    float left, right, split;
} Gain;

typedef struct {
    Gain gain, next, step, fade_from;
    float low[2];
    float phase, advance;
    unsigned tick, fade, key, harmonic;
} Tremolo;

_Static_assert(sizeof(Tremolo) == 80, "manifest state size");

INLINE float smooth(float t) { return t*t*(3.f-2.f*t); }

INLINE float envelope(unsigned wave, float phase)
{
    if (wave == BIAS) {
        // A rounded dip with a quicker fall than recovery.
        return phase < .42f ? 1.f-smooth(phase*(1.f/.42f))
                            : smooth((phase-.42f)*(1.f/.58f));
    }
    if (wave == PHOTO) {
        // A short optical dip, a longer recovery, and a bright plateau.
        if (phase < .46f || phase >= .90f) return 1.f;
        if (phase < .56f) return 1.f-smooth((phase-.46f)*10.f);
        return smooth((phase-.56f)*(1.f/.34f));
    }
    if (wave == SINE) return .5f+.5f*lfo_sin(wrap1(phase+.25f));
    float triangle = phase < .5f ? 1.f-2.f*phase : 2.f*phase-1.f;
    if (wave != SQUARE) return triangle;
    if (triangle <= .44f) return 0.f;
    if (triangle >= .56f) return 1.f;
    return smooth((triangle-.44f)*(1.f/.12f));
}

INLINE unsigned bounded(unsigned x, unsigned lo, unsigned hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

INLINE float amplitude(float u, float depth)
{
    // Lift the middle of the envelope while retaining its extremes.
    // The peak stays at unity, including with a hot signal on the LLFX bus.
    return 1.f-depth*(1.f-u)*(1.f-.4f*u);
}

INLINE Gain target(unsigned mode, unsigned wave, float phase, float depth, float width)
{
    if (depth == 0.f) return (Gain){1.f, 1.f, 0.f};
    float u = envelope(wave, phase);
    if (mode == HARMONIC) {
        // Opposite gain slopes on LP and its exact complement x-LP.
        // With the 750 Hz pole below, even the worst HF transient has
        // a gain bound of 2*(1-.0935)*.55 < 1 at full depth.
        float low = 1.f-depth*(1.f-u);
        float high = 1.f-depth*(.45f+.55f*u);
        return (Gain){high, high, low-high};
    }
    float left = amplitude(u, depth);
    float right = mode == PAN && width != 0.f
        ? amplitude(envelope(wave, wrap1(phase+width)), depth) : left;
    return (Gain){left, right, 0.f};
}

INLINE void tick(Tremolo *s, const uint8_t *p)
{
    const uint8_t *values = llfx_parameter_data(p);
    unsigned rate = bounded(values[RATE], 1, 150);
    unsigned depth = bounded(values[DEPTH], 0, 100);
    unsigned wave = bounded(values[WAVE], SINE, PHOTO);
    unsigned mode = bounded(values[MODE], TREMOLO, HARMONIC);
    unsigned width = mode == PAN ? bounded(values[WIDTH], 0, 100) : 0;
    // The free range ends at 15 Hz. Allow the full native division range
    // (up to 1/32T at 250 BPM) when following the host tempo.
    float hz = llfx_sync_hz(p, .1f*rate);
    if (hz > 50.f) hz = 50.f;

    unsigned key = 1u | (depth << 1) | (wave << 8) | (mode << 11) | (width << 13);
    Gain current = {s->next.left, s->next.right, s->next.split};
    if (s->key == 0) {
        s->phase = 0.f;
        s->advance = hz*(TICK/48000.f);
        current = target(mode, wave, 0.f, depth*.01f, width*.005f);
    } else if (s->key != key) {
        s->fade_from.left = current.left;
        s->fade_from.right = current.right;
        s->fade_from.split = current.split;
        s->fade = FADE_TICKS;
    }
    s->key = key;
    s->advance += .125f*(hz*(TICK/48000.f)-s->advance);
    s->phase = wrap1(s->phase+s->advance);
    Gain next = target(mode, wave, s->phase, depth*.01f, width*.005f);
    if (s->fade) {
        float remaining = (--s->fade)*(1.f/FADE_TICKS);
        next.left += remaining*(s->fade_from.left-next.left);
        next.right += remaining*(s->fade_from.right-next.right);
        next.split += remaining*(s->fade_from.split-next.split);
    }
    s->gain = current;
    s->next = next;
    s->step = (Gain){(next.left-current.left)*(1.f/TICK),
                     (next.right-current.right)*(1.f/TICK),
                     (next.split-current.split)*(1.f/TICK)};

    unsigned harmonic = (mode == HARMONIC && depth != 0) ||
                        current.split != 0.f || next.split != 0.f;
    if (harmonic && !s->harmonic) s->low[0] = s->low[1] = 0.f;
    s->harmonic = harmonic;
    s->tick = TICK;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Tremolo *s = state;
    if (p[LLFX_RESET]) {
        s->tick = s->fade = s->key = s->harmonic = 0;
    }
    while (frames) {
        if (!s->tick) tick(s, p);
        unsigned count = frames < s->tick ? frames : s->tick;
        Gain g = s->gain, step = s->step;
        // Anchor each ramp to its tick so rounding cannot accumulate at unity.
        float offset = (float)(TICK-s->tick);
        if (s->harmonic) {
            float left = s->low[0], right = s->low[1];
            for (unsigned i = 0; i < count; ++i, pcm += 2, offset += 1.f) {
                float x = (float)pcm[0], y = (float)pcm[1];
                left += .09350954f*(x-left);
                right += .09350954f*(y-right);
                float split = g.split+offset*step.split;
                pcm[0] = pcm24((g.left+offset*step.left)*x+split*left);
                pcm[1] = pcm24((g.right+offset*step.right)*y+split*right);
            }
            s->low[0] = left;
            s->low[1] = right;
        } else if (g.left != 1.f || g.right != 1.f || step.left != 0.f || step.right != 0.f) {
            for (unsigned i = 0; i < count; ++i, pcm += 2, offset += 1.f) {
                pcm[0] = pcm24((g.left+offset*step.left)*(float)pcm[0]);
                pcm[1] = pcm24((g.right+offset*step.right)*(float)pcm[1]);
            }
        } else {
            // Preserve integer PCM and all guard bits at settled DEPTH 0.
            pcm += 2*count;
        }
        s->tick -= count;
        frames -= count;
    }
}
