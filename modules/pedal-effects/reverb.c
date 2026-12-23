// SPDX-License-Identifier: GPL-3.0-only
#include "dsp.h"
#include "levels.h"

enum {
    RATE = 24000, LINES = 8, SHORT = 512, LONG = 1024,
    PRE = 3072, DIFF = 128, FADE = 1024, MOD_TICK = 32, MOD_VOICES = 2
};

typedef struct { float in[4], out[4], low; } Channel;

typedef struct {
    uint16_t line[LINES], early[2][3], diffuser[2][2];
    float early_gain[3], diffusion, hf_loss, early_level, late_level;
} Room;

#ifdef __PI32V2__
#define ROOM_DATA __attribute__((used, section(".text")))
// CABINET's PC-relative lookup keeps the table inside the synchronous LLFX image.
__asm__(".text\n.balign 4\n.Lrooms_offset:\n.long rooms - .Lrooms_offset\n"
        ".local reverb_rooms\nreverb_rooms:\n"
        "r2 = rets\nnop\ncall .Lrooms_pc\n.Lrooms_pc:\nr0 = rets\nr0 += -12\n"
        "r1 = [r0+0]\nr0 += r1\nrets = r2\nrts\n");
extern const Room *reverb_rooms(void);
#else
#define ROOM_DATA
#endif

static const Room rooms[] ROOM_DATA = {
    // AMBIENCE: close, distinct reflections and a lightly diffused return.
    {{101,139,173,211,257,311,379,433}, {{53,137,229},{71,109,263}},
     {{19,43},{23,53}}, {.53f,.23f,-.15f}, .24f, 1.10f, .85f, .18f},
    // ROOM: asymmetric walls and a more audible late field.
    {{167,211,263,307,373,443,523,613}, {{87,211,357},{111,181,409}},
     {{29,61},{41,79}}, {.44f,.27f,-.18f}, .43f, 1.18f, .76f, .22f},
    // CHAMBER: close clusters, strong diffusion, and a live return.
    {{191,227,271,313,379,457,509,587}, {{121,157,287},{139,193,331}},
     {{41,79},{53,89}}, {.37f,-.23f,.24f}, .68f, .86f, .68f, .25f},
    // HALL: staggered paths and a gradual build-up into a darker late field.
    {{239,281,317,347,433,541,617,719}, {{187,339,487},{223,287,463}},
     {{47,83},{61,91}}, {.33f,.23f,-.18f}, .59f, 1.36f, .62f, .27f},
    // PLATE: a diffuse onset, rich short paths, and very little HF loss.
    {{137,181,223,269,331,409,487,569}, {{39,97,207},{59,113,181}},
     {{37,71},{43,83}}, {.24f,-.24f,.22f}, .75f, .43f, .55f, .29f}
};

#ifndef __PI32V2__
INLINE const Room *reverb_rooms(void) { return rooms; }
#endif

typedef struct {
    unsigned line[LINES], pre, early[2][3], diffuser[2][2];
    float low_gain[LINES], direct_gain[LINES];
    float early_gain[3], diffusion, late, send;
    float wet, dry, width, cut, depth, rate;
} Tuning;

typedef struct {
    unsigned key[3], clock, pre_pos, age, fade;
    uint16_t ready, active, move_lines, move_early;
    unsigned mod_ticks, mod_active;
    float pole[LINES], phase[2], movement[MOD_VOICES], step[MOD_VOICES];
    Channel ch[2];
    Tuning tuning[2];
} Controls;

typedef struct {
    Controls c;
    uint16_t pre[2][PRE];
    float ap[2][2][DIFF];
    float short_line[4][SHORT], long_line[4][LONG];
} Reverb;
_Static_assert(sizeof(Reverb) == 39460, "REVERB state size");

// The two polyphase allpass branches used by SCHWARZLOCH. Reverse the
// commutator for synthesis. Only the wet path passes through these filters.
INLINE float section(float *z, float x, float g)
{
    float y = *z + g * x;
    *z = x - g * y;
    return y;
}

INLINE float slow(float *z, float x)
{
    return section(z + 1, section(z, x, .075617f), .5337595f);
}

INLINE float fast(float *z, float x)
{
    return section(z + 1, section(z, x, .2729425f), .8290067f);
}

INLINE float down(Channel *c, int32_t even, int32_t odd)
{
    return .5f * (fast(c->in + 2, (float)even) + slow(c->in, (float)odd));
}

// The pre-delay stores rounded bfloat16. It is traversed once, while the
// recirculating tank and its diffusers retain full float precision.
INLINE uint16_t pack(float x)
{
    union { float f; uint32_t u; } v = {.f = x};
    return (v.u + 0x7fffu + ((v.u >> 16) & 1u)) >> 16;
}

INLINE float unpack(uint16_t x)
{
    union { uint32_t u; float f; } v = {.u = (uint32_t)x << 16};
    return v.f;
}

INLINE float lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

INLINE float morph(float a, float b, float fade)
{
    return fade ? lerp(a, b, fade) : a;
}

INLINE float history(const Reverb *s, unsigned ch, unsigned lag, unsigned age)
{
    unsigned i = s->c.pre_pos + PRE - lag;
    return lag <= age ? unpack(s->pre[ch][i >= PRE ? i - PRE : i]) : 0.f;
}

INLINE float delayed(const Reverb *s, unsigned ch, unsigned lag, float in, unsigned age)
{
    return lag ? history(s, ch, lag, age) : in;
}

INLINE float reflection(const Reverb *s, const Tuning *t, unsigned ch, unsigned age)
{
    const unsigned *lag = t->early[ch];
    return t->early_gain[0] * history(s, ch, lag[0], age)
         + t->early_gain[1] * history(s, ch ^ 1, lag[1], age)
         + t->early_gain[2] * history(s, ch, lag[2], age);
}

INLINE float tap(const float *line, unsigned mask, unsigned clock, unsigned age, unsigned lag)
{
    return lag <= age ? line[(clock - lag) & mask] : 0.f;
}

INLINE float diffuse(Reverb *s, unsigned ch, unsigned stage, unsigned a, unsigned b,
                     float fade, float g, float x, unsigned age)
{
    float *line = s->ap[ch][stage];
    unsigned clock = s->c.clock;
    float y = tap(line, DIFF - 1, clock, age, a);
    if (fade && a != b) y = lerp(y, tap(line, DIFF - 1, clock, age, b), fade);
    float w = x - g * y;
    line[clock & (DIFF - 1)] = w;
    return y + g * w;
}

static __attribute__((noinline)) void configure(Reverb *s, const uint8_t *p, uint32_t first,
                                                 uint32_t second, uint32_t third)
{
    Controls *c = &s->c;
    Tuning *t = &c->tuning[c->active ^ c->ready];
    const Tuning *old = &c->tuning[c->active];
    const Room *room = &reverb_rooms()[p[3]];
    float scale = .65f + .0068f * p[5];
    float decay = .1f * p[1];
    float exponent = -9.9657843f / (RATE * decay);
    float dark = 1.f - .01f * p[6];
    float hf_loss = room->hf_loss * (.10f + 1.26f * dark) + .72f * dark * dark * dark;
    float cut = (float)(p[7] | ((unsigned)p[8] << 8));
    t->pre = 24u * p[4];
    t->diffusion = room->diffusion;
    t->late = room->late_level;
    t->send = .50f / (1.f + .14f * decay);
    t->wet = llfx_level_gain(p[0]);
    t->dry = llfx_level_gain(p[11] & 127);
    t->width = .01f * p[9];
    t->cut = 1.f - exp2_control(-.0003776967f * cut);
    t->depth = .32f * p[2];
    t->rate = .1f * (MOD_TICK / (float)RATE) * p[10];
    c->move_lines = 0;
    c->move_early = c->ready && (t->pre != old->pre || p[3] != c->key[0] >> 24 ||
                                p[5] != ((c->key[1] >> 8) & 255u));
    for (unsigned i = 0; i < LINES; ++i) {
        // g = 10^(-3 * delay / RT60); equal decay at different SIZE settings.
        unsigned len = (unsigned)(room->line[i] * scale + .5f);
        float power = len * exponent;
        float gain = exp2_control(power);
        t->direct_gain[i] = gain * exp2_control(power * hf_loss);
        t->low_gain[i] = gain - t->direct_gain[i];
        t->line[i] = len;
        c->move_lines |= (c->ready && len != old->line[i]) << i;
    }
    for (unsigned i = 0; i < 3; ++i)
        t->early_gain[i] = room->early_level * room->early_gain[i];
    for (unsigned ch = 0; ch < 2; ++ch) {
        for (unsigned i = 0; i < 3; ++i)
            t->early[ch][i] = t->pre + (unsigned)(room->early[ch][i] * scale);
        for (unsigned i = 0; i < 2; ++i)
            t->diffuser[ch][i] = (unsigned)(room->diffuser[ch][i] * scale);
    }
    c->key[0] = first;
    c->key[1] = second;
    c->key[2] = third;
    c->fade = c->ready ? 1 : 0;
    if (!c->ready) {
        c->age = PRE; // A new instance has zeroed history.
        c->phase[1] = .37f;
        c->ready = 1;
    }
}

INLINE float sine(float phase)
{
    float x = lfo_sin(phase);
    return x + .225f * (x * __builtin_fabsf(x) - x);
}

static __attribute__((noinline)) void modulate(Controls *c, float depth, float rate)
{
    c->mod_ticks = MOD_TICK;
    c->mod_active = depth != 0.f;
    c->phase[0] = wrap1(c->phase[0] + rate);
    c->phase[1] = wrap1(c->phase[1] + .813f * rate);
    for (unsigned i = 0; i < MOD_VOICES; ++i) {
        float phase = c->phase[i];
        float offset = c->movement[i];
        c->step[i] = (depth * sine(phase) - offset) * (1.f / MOD_TICK);
        c->mod_active |= __builtin_fabsf(offset) > .0001f;
    }
    if (!c->mod_active)
        for (unsigned i = 0; i < MOD_VOICES; ++i) c->movement[i] = 0.f;
}

INLINE float moving_tap(const float *line, unsigned mask, unsigned clock, unsigned age,
                        unsigned lag, float offset)
{
    // Bias by the maximum excursion to floor the signed offset.
    float position = offset + 32.f;
    int n = (int)position;
    lag = lag + (unsigned)n - 32u;
    return lerp(tap(line, mask, clock, age, lag), tap(line, mask, clock, age, lag + 1),
                position - n);
}

INLINE float read_line(Reverb *s, const Tuning *a, const Tuning *b,
                       const float *line, unsigned mask, unsigned i, float fade, unsigned age)
{
    Controls *c = &s->c;
    unsigned clock = c->clock;
    float x;
    // Modulate one short line and one long line.
    if ((i & 3) == 1 && c->mod_active) {
        unsigned voice = i >> 2;
        float offset = c->movement[voice] + c->step[voice];
        c->movement[voice] = offset;
        x = moving_tap(line, mask, clock, age, a->line[i], offset);
        if (fade && (c->move_lines & (1u << i)))
            x = lerp(x, moving_tap(line, mask, clock, age, b->line[i], offset), fade);
    } else {
        x = tap(line, mask, clock, age, a->line[i]);
        if (fade && (c->move_lines & (1u << i)))
            x = lerp(x, tap(line, mask, clock, age, b->line[i]), fade);
    }
    return x;
}

INLINE float damp(Controls *c, const Tuning *a, const Tuning *b, unsigned i, float x, float fade)
{
    float lp = c->pole[i] + .62f * (x - c->pole[i]);
    c->pole[i] = lp;
    float low = a->low_gain[i], direct = a->direct_gain[i];
    if (fade) {
        low = lerp(low, b->low_gain[i], fade);
        direct = lerp(direct, b->direct_gain[i], fade);
    }
    return low * lp + direct * x;
}

INLINE void mix_pair(int32_t *pcm, Channel *c, float wet, float gain, float dry)
{
    float a = slow(c->out, wet), b = fast(c->out + 2, wet);
    if (gain != 0.f || dry != 1.f) {
        pcm[0] = pcm24(dry * pcm[0] + gain * a);
        pcm[2] = pcm24(dry * pcm[2] + gain * b);
    }
}

// Only an edit or a discontinuity needs the tap crossfades and history checks.
INLINE void render(Reverb *s, int32_t *pcm, unsigned frames, unsigned steady)
{
    Controls *c = &s->c;
    const Tuning *a = &c->tuning[c->active], *b = &c->tuning[c->active ^ 1];
    for (; frames; frames -= 2, pcm += 4) {
        float fade = steady ? 0.f : (1.f / FADE) * c->fade;
        unsigned age = steady ? UINT32_MAX : c->age;
        float l = down(&c->ch[0], pcm[0], pcm[2]);
        float r = down(&c->ch[1], pcm[1], pcm[3]);
        s->pre[0][c->pre_pos] = pack(l);
        s->pre[1][c->pre_pos] = pack(r);
        float in_l = delayed(s, 0, a->pre, l, age), in_r = delayed(s, 1, a->pre, r, age);
        float early_l = reflection(s, a, 0, age), early_r = reflection(s, a, 1, age);
        if (fade && c->move_early) {
            in_l = lerp(in_l, delayed(s, 0, b->pre, l, age), fade);
            in_r = lerp(in_r, delayed(s, 1, b->pre, r, age), fade);
            early_l = lerp(early_l, reflection(s, b, 0, age), fade);
            early_r = lerp(early_r, reflection(s, b, 1, age), fade);
        }
        float g = morph(a->diffusion, b->diffusion, fade);
        for (unsigned j = 0; j < 2; ++j) {
            in_l = diffuse(s, 0, j, a->diffuser[0][j], b->diffuser[0][j], fade, g, in_l, age);
            in_r = diffuse(s, 1, j, a->diffuser[1][j], b->diffuser[1][j], fade, g, in_r, age);
        }
        if (c->mod_ticks) --c->mod_ticks;
        if (!c->mod_ticks && (a->depth || (fade && b->depth) || c->mod_active))
            modulate(c, morph(a->depth, b->depth, fade), morph(a->rate, b->rate, fade));

        float y[LINES], w[LINES];
        if (steady) {
            // Fixed masks keep the steady reads cheap. Parameter edits use the loop below.
#define ARM(i, line, capacity) \
        y[i] = read_line(s, a, b, line, capacity - 1, i, fade, age); \
        w[i] = damp(c, a, b, i, y[i], fade)
            ARM(0, s->short_line[0], SHORT);
            ARM(1, s->short_line[1], SHORT);
            ARM(2, s->short_line[2], SHORT);
            ARM(3, s->short_line[3], SHORT);
            ARM(4, s->long_line[0], LONG);
            ARM(5, s->long_line[1], LONG);
            ARM(6, s->long_line[2], LONG);
            ARM(7, s->long_line[3], LONG);
#undef ARM
        } else {
            for (unsigned k = 0; k < LINES; ++k) {
                const float *line = k < 4 ? s->short_line[k] : s->long_line[k - 4];
                unsigned mask = k < 4 ? SHORT - 1 : LONG - 1;
                y[k] = read_line(s, a, b, line, mask, k, fade, age);
                w[k] = damp(c, a, b, k, y[k], fade);
            }
        }
        // Orthonormal 8x8 Hadamard with signed rows and two independent
        // excitation vectors. Different orthogonal projections read the tail.
        float s0 = w[0] + w[1], d0 = w[0] - w[1], s1 = w[2] + w[3], d1 = w[2] - w[3];
        float s2 = w[4] + w[5], d2 = w[4] - w[5], s3 = w[6] + w[7], d3 = w[6] - w[7];
        float u0 = s0 + s1, v0 = s2 + s3, u1 = s0 - s1, v1 = s2 - s3;
        float u2 = d0 + d1, v2 = d2 + d3, u3 = d0 - d1, v3 = d2 - d3;
        unsigned i = c->clock & (SHORT - 1), j = c->clock & (LONG - 1);
        const float h = .3535533906f;
        float send = morph(a->send, b->send, fade);
        l = in_l * send;
        r = in_r * send;
        s->short_line[0][i] = l + h * (u0 + v0);
        s->short_line[1][i] = r - h * (u2 + v2);
        s->short_line[2][i] = -l - h * (u1 + v1);
        s->short_line[3][i] = r + h * (u3 + v3);
        s->long_line[0][j] = r + h * (u0 - v0);
        s->long_line[1][j] = -l - h * (u2 - v2);
        s->long_line[2][j] = -r + h * (u1 - v1);
        s->long_line[3][j] = l - h * (u3 - v3);

        float late = morph(a->late, b->late, fade);
        float common = y[0] + y[3] - y[6] - y[7];
        float side = y[1] - y[2] - y[4] + y[5];
        float wet_l = early_l + late * (common + side);
        float wet_r = early_r + late * (common - side);
        float cut = morph(a->cut, b->cut, fade);
        c->ch[0].low += cut * (wet_l - c->ch[0].low);
        c->ch[1].low += cut * (wet_r - c->ch[1].low);
        wet_l -= c->ch[0].low;
        wet_r -= c->ch[1].low;
        float mid = .5f * (wet_l + wet_r);
        side = .5f * morph(a->width, b->width, fade) * (wet_l - wet_r);
        float wet = morph(a->wet, b->wet, fade);
        float dry = morph(a->dry, b->dry, fade);
        mix_pair(pcm, &c->ch[0], mid + side, wet, dry);
        mix_pair(pcm + 1, &c->ch[1], mid - side, wet, dry);

        ++c->clock;
        if (++c->pre_pos == PRE) c->pre_pos = 0;
        if (!steady && c->age < PRE) ++c->age;
        if (!steady && c->fade && ++c->fade > FADE) {
            c->fade = 0;
            c->active ^= 1;
            a = b;
            b = &c->tuning[c->active ^ 1];
        }
    }
}

static __attribute__((noinline)) void render_transition(Reverb *s, int32_t *pcm, unsigned frames)
{
    render(s, pcm, frames, 0);
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Reverb *s = state;
    Controls *c = &s->c;
    if (p[LLFX_RESET] && c->ready) {
        // The host scrubs detached instances off the IRQ. Also honor a
        // discontinuity with live state by invalidating taps and filters.
        c->age = c->mod_ticks = c->mod_active = 0;
        for (unsigned i = 0; i < LINES; ++i) c->pole[i] = 0.f;
        for (unsigned i = 0; i < MOD_VOICES; ++i) c->movement[i] = c->step[i] = 0.f;
        for (unsigned ch = 0; ch < 2; ++ch) {
            for (unsigned i = 0; i < 4; ++i) c->ch[ch].in[i] = c->ch[ch].out[i] = 0.f;
            c->ch[ch].low = 0.f;
        }
    }
    uint32_t first = llfx_clock_word(p, 0), second = llfx_clock_word(p, 4);
    uint32_t third = llfx_clock_word(p, 8) & 0x7fffffffu;
    if (!c->fade && (!c->ready || c->key[0] != first || c->key[1] != second || c->key[2] != third))
        configure(s, p, first, second, third);

    if (c->fade || c->age < PRE)
        render_transition(s, pcm, frames);
    else
        render(s, pcm, frames, 1);
}
