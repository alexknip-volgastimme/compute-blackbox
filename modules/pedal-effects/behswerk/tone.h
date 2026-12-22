// SPDX-License-Identifier: AGPL-3.0-only
// V1 Early E7, reduced from NoAmp Low Rider DI's V1EarlyToneStackStage.
#pragma once

#define CAP_G(c) (96000.f * (c))

static inline float pot_resistance(float position)
{
    float r = position * 100000.f;
    return r < .5f ? .5f : r;
}

static inline float series(float g, float r)
{
    return g / (1.f + g * r);
}

#define BASS_WIPER_G (1.f / 10000.f)
#define TREBLE_WIPER_G (1.f / 3300.f)

typedef struct {
    float left, right, in_left, step_left, step_right;
} ToneBranch;

typedef struct {
    ToneBranch bass, treble;
    float a, b, c, d, bass_cap_left, bass_cap_right;
    float input, feedback, bass_l, bass_r, treble_l, treble_r;
} Tone;

// For each wiper, replace the two legs by their Thevenin sources. Capacitor
// history offsets their voltages. The Bass caps shunt the two pot segments.
// The Treble caps are in series with the segments and with R51 on the left.
static ToneBranch tone_branch(float lg, float rg, float wg, float left_step, float right_step)
{
    float sum = 1.f / (lg + rg + wg);
    return (ToneBranch){lg * sum, rg * sum, lg, left_step, right_step};
}

static void set_tone(Tone *s, float bass, float treble)
{
    const float bc = CAP_G(22e-9f), tc = CAP_G(10e-9f);
    float la = bc + 1.f / pot_resistance(1.f - bass);
    float lb = bc + 1.f / pot_resistance(bass);
    float lg = series(la, 10000.f), rg = series(lb, 10000.f);
    s->bass = tone_branch(lg, rg, BASS_WIPER_G, 2.f * lg / la, 2.f * rg / lb);
    s->bass_cap_left = bc / la;
    s->bass_cap_right = bc / lb;
    lg = series(tc, 10000.f + pot_resistance(1.f - treble));
    rg = series(tc, pot_resistance(treble));
    s->treble = tone_branch(lg, rg, TREBLE_WIPER_G, 2.f * lg / tc, 2.f * rg / tc);

    // KCL at the C25 output and the op amp's virtual ground leaves a 2x2
    // system. Factor it only when a pot changes. Histories stay in volts.
    ToneBranch t = s->treble, b = s->bass;
    float a = CAP_G(2.2e-6f) + t.in_left * (1.f - t.left) + b.in_left * (1.f - b.left);
    float off = t.in_left * t.right + b.in_left * b.right;
    float c = TREBLE_WIPER_G * t.left + BASS_WIPER_G * b.left;
    float d = CAP_G(22e-12f) + .000001f + TREBLE_WIPER_G * t.right + BASS_WIPER_G * b.right;
    float inv = 1.f / (a * d + off * c);
    s->a = d * inv;
    s->b = off * inv;
    s->c = -c * inv;
    s->d = a * inv;
}

static inline float tone_tick(Tone *s, float x)
{
    const ToneBranch *b = &s->bass, *t = &s->treble;
    float bl = s->bass_cap_left * s->bass_l, br = s->bass_cap_right * s->bass_r;
    float tl = s->treble_l, tr = s->treble_r;
    float bo = b->left * bl + b->right * br;
    float to = t->left * tl + t->right * tr;
    float in = CAP_G(2.2e-6f) * (x - s->input)
             + t->in_left * (tl - to) + b->in_left * (bl - bo);
    float fb = CAP_G(22e-12f) * s->feedback + TREBLE_WIPER_G * to + BASS_WIPER_G * bo;
    float vi = s->a * in + s->b * fb;
    float vo = s->c * in + s->d * fb;
    float bw = b->left * vi + b->right * vo - bo;
    float tw = t->left * vi + t->right * vo - to;

    s->input = 2.f * (x - vi) - s->input;
    s->feedback = 2.f * vo - s->feedback;
    // The shunt caps see the current through the 10k resistors plus the
    // pot's parallel conductance. Store the normalized trapezoidal history.
    s->bass_l += b->step_left * (vi - bw - bl) + 2.f * (bl - s->bass_l);
    s->bass_r += b->step_right * (vo - bw - br) + 2.f * (br - s->bass_r);
    s->treble_l += t->step_left * (vi - tw - tl);
    s->treble_r += t->step_right * (vo - tw - tr);
    return vo;
}
