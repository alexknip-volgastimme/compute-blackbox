// SPDX-License-Identifier: GPL-3.0-only
#include "llfx.h"

enum { FRAMES_PER_MS = LLFX_SAMPLE_RATE / 1000, MAX_FRAME = 200 * FRAMES_PER_MS,
       SEAM_FRAMES = 32, ATTACK_SEAM_FRAMES = 8, PCM16_SCALE = 2048 };

typedef struct {
    unsigned frame, chance, triplets;
    float period, pan_depth;
} Controls;

typedef struct {
    int16_t audio[MAX_FRAME][2];
    unsigned cycle_left, length, index, fade_left;
    uint32_t rate_rng, pan_rng;
    float fraction, pan, pan_target, pan_step, inverse_fade;
    float mix, mix_step;
    float from[2];
    int32_t last_dry[2], last_wet[2];
    uint8_t initialized, has_output, recording, replaying;
    uint8_t running, momentary, presses, cancel, blocked;
    uint8_t mix_value, mix_left;
} Framerate;

_Static_assert(LLFX_SAMPLE_RATE == 48000, "native frame clock");
_Static_assert(sizeof(Framerate) == 38488, "FRAMERATE state budget");

static uint32_t draw(uint32_t *rng)
{
    *rng = *rng * 1664525u + 1013904223u;
    return *rng;
}

static unsigned cycle_duration(Framerate *s, const Controls *c)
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

static void start_cycle(Framerate *s, const Controls *c)
{
    s->cycle_left = cycle_duration(s, c);
    s->length = c->frame;
    s->index = 0;
    s->recording = s->cycle_left > s->length;
    s->replaying = 0;
}

static unsigned seam_length(const Framerate *s, unsigned limit)
{
    unsigned span = s->length < s->cycle_left ? s->length : s->cycle_left;
    span /= 8;
    if (!span) return 1;
    return span < limit ? span : limit;
}

// At center preserve both channels. Toward an edge, transfer the opposite
// channel into a convex mono sum while attenuating its original lane.
static void pan_pair(float pan, float *left, float *right)
{
    if (pan > 0.f) {
        *right += (*left - *right) * (.5f * pan);
        *left *= 1.f - pan;
    } else if (pan < 0.f) {
        *left += (*right - *left) * (-.5f * pan);
        *right *= 1.f + pan;
    }
}

static void start_seam(Framerate *s, const Controls *c, unsigned length, unsigned active)
{
    float pan = 0.f;
    if (active && c->pan_depth > 0.f) {
        int32_t noise = (int32_t)(draw(&s->pan_rng) >> 16) - 32768;
        pan = (noise < 0 ? noise * (1.f / 32768.f) : noise * (1.f / 32767.f)) * c->pan_depth;
    }

    s->pan_target = pan;
    s->inverse_fade = 1.f / length;
    s->pan_step = (pan - s->pan) * s->inverse_fade;
    s->fade_left = length;
    s->from[0] = (float)s->last_wet[0];
    s->from[1] = (float)s->last_wet[1];
    if (!s->replaying) {
        // Fade the previous wet contribution over live audio. The live
        // waveform, including a new attack, passes from its first sample.
        float left = (float)s->last_dry[0], right = (float)s->last_dry[1];
        pan_pair(active ? s->pan : 0.f, &left, &right);
        s->from[0] -= left;
        s->from[1] -= right;
    }
    if (!s->has_output) s->from[0] = s->from[1] = 0.f;
    if (!s->replaying && s->pan_step == 0.f && s->from[0] == 0.f && s->from[1] == 0.f)
        s->fade_left = 0;
}

static int16_t encode(int32_t sample)
{
    // Use all three guard bits in the signed PCM graph.
    int32_t word = (sample + PCM16_SCALE / 2) >> 11;
    return word > INT16_MAX ? INT16_MAX : (int16_t)word;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Framerate *s = state;
    unsigned momentary = llfx_bits(p, 46, 1);
    uint8_t presses = llfx_foot_presses(p, LLFX_FOOT_UP);
    unsigned held = llfx_foot_held(p, LLFX_FOOT_UP);
    unsigned fresh = !s->initialized;
    unsigned reset = p[LLFX_RESET];
    unsigned pressed = !fresh && !reset && s->cancel == p[LLFX_HOLD_CANCEL] && presses != s->presses;
    if (fresh) {
        s->rate_rng = 0xc651ab3bu;
        s->pan_rng = 0x189ac71du;
        s->initialized = 1;
    }
    if (!fresh && (reset || s->cancel != p[LLFX_HOLD_CANCEL])) s->blocked = held;
    if (!held || pressed) s->blocked = 0;
    unsigned active = !momentary || (held && !s->blocked);
    unsigned restart = fresh || reset || !s->running || s->momentary != momentary || (momentary && pressed);
    s->momentary = momentary;
    s->presses = presses;
    s->cancel = p[LLFX_HOLD_CANCEL];

    unsigned rate_ms = llfx_bits(p, 8, 10);
    unsigned frame_ms = llfx_bits(p, 0, 8);
    if (frame_ms < 10) frame_ms = 10;
    if (frame_ms > 200) frame_ms = 200;
    if (rate_ms < 20) rate_ms = 20;
    if (rate_ms > 1000) rate_ms = 1000;
    const Controls c = {
        .frame = frame_ms * FRAMES_PER_MS,
        .period = llfx_sync_frames(p, (float)(rate_ms * FRAMES_PER_MS)),
        .chance = llfx_bits(p, 18, 7),
        .pan_depth = llfx_bits(p, 32, 7) * .01f,
        .triplets = llfx_bits(p, 40, 1),
    };
    unsigned attack = llfx_bits(p, 39, 1) ? p[LLFX_INPUT_ATTACK] : 0;
    if (attack == 255) attack = 0;

    if (!active && s->running) {
        s->cycle_left = 0;
        s->replaying = 0;
        start_seam(s, &c, SEAM_FRAMES, 0);
    }
    s->running = active;
    unsigned mix_value = llfx_bits(p, 25, 7);
    float mix_target = mix_value * .01f;
    if (fresh || (!active && !s->fade_left)) {
        s->mix = mix_target;
        s->mix_left = 0;
    } else if (mix_value != s->mix_value) {
        s->mix_step = (mix_target - s->mix) * (1.f / SEAM_FRAMES);
        s->mix_left = SEAM_FRAMES;
    }
    s->mix_value = mix_value;
    if (!active && !s->fade_left && frames) {
        s->last_dry[0] = s->last_wet[0] = pcm[2 * frames - 2];
        s->last_dry[1] = s->last_wet[1] = pcm[2 * frames - 1];
        s->has_output = 1;
        return;
    }
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        unsigned retrig = attack == i + 1;
        if (active && (restart || retrig || !s->cycle_left)) {
            if (restart || retrig) s->fraction = .5f;
            start_cycle(s, &c);
            start_seam(s, &c, seam_length(s, retrig ? ATTACK_SEAM_FRAMES : SEAM_FRAMES), 1);
            restart = 0;
        } else if (active && s->index == s->length) {
            s->index = 0;
            s->recording = 0;
            s->replaying = 1;
            start_seam(s, &c, seam_length(s, SEAM_FRAMES), 1);
        }

        int32_t left = pcm[0], right = pcm[1];
        s->last_dry[0] = left;
        s->last_dry[1] = right;
        if (active) {
            if (s->recording) {
                s->audio[s->index][0] = encode(left);
                s->audio[s->index][1] = encode(right);
                ++s->index;
            } else if (s->replaying) {
                left = s->audio[s->index][0] * PCM16_SCALE;
                right = s->audio[s->index][1] * PCM16_SCALE;
                ++s->index;
            }
            --s->cycle_left;
        }

        if ((active && s->pan != 0.f) || s->fade_left) {
            float l = (float)left, r = (float)right;
            if (active) pan_pair(s->pan, &l, &r);
            if (s->fade_left) {
                float a = s->fade_left * s->inverse_fade;
                l += (s->from[0] - (s->replaying ? l : 0.f)) * a;
                r += (s->from[1] - (s->replaying ? r : 0.f)) * a;
                s->pan += s->pan_step;
                if (!--s->fade_left) s->pan = s->pan_target;
            }
            left = llfx_audio_sample(l);
            right = llfx_audio_sample(r);
        }
        float mix = s->mix;
        if (mix == 1.f) {
            pcm[0] = left;
            pcm[1] = right;
        } else if (mix > 0.f && (left != pcm[0] || right != pcm[1])) {
            pcm[0] = llfx_audio_sample(pcm[0] + (left - pcm[0]) * mix);
            pcm[1] = llfx_audio_sample(pcm[1] + (right - pcm[1]) * mix);
        }
        if (s->mix_left) {
            s->mix += s->mix_step;
            if (!--s->mix_left) s->mix = mix_target;
        }
        s->last_wet[0] = left;
        s->last_wet[1] = right;
        s->has_output = 1;
    }
}
