// SPDX-License-Identifier: GPL-3.0-only
#include "../dsp.h"

enum { RATE = 48000, MS = 48, CAPACITY = 200 * MS, MIN_CAPTURE = 5 * MS,
       GRAIN_SETTLE = 15 * MS, TRANSITION = 24, SLICE = 8, GRAIN = 1, IDLE = 0, RECORDING, READY, WAIT_CAPTURE };
#define ENGINE(p) llfx_bits(p, 0, 1)
#define CAPTURE(p) llfx_bits(p, 1, 8)
#define WINDOW_RAND(p) llfx_bits(p, 9, 7)
#define STRETCH(p) llfx_bits(p, 16, 8)
#define XFADE(p) llfx_bits(p, 24, 6)
#define MIX(p) llfx_bits(p, 30, 7)
#define SPREAD(p) llfx_bits(p, 37, 7)
#define INITIAL_ATK(p) llfx_bits(p, 44, 7)
#define AMP_ATTACK(p) llfx_bits(p, 51, 13)
#define AMP_RELEASE(p) llfx_bits(p, 64, 14)
#define GRAIN_SIZE(p) llfx_bits(p, 78, 8)
#define DETUNE(p) llfx_bits(p, 86, 7)
#define HOLD_MODE(p) llfx_bits(p, 93, 1)
#define RETRIG_RATE(p) llfx_bits(p, 94, 7)
#define SYNC(p) llfx_bits(p, 101, 5)
#define FOOT_MODE(p) llfx_bits(p, 106, 1)
#define PEDAL_HOLD(p) llfx_bits(p, 107, 1)
#define SENS(p) llfx_bits(p, 108, 7)
#define SIZE_RAND(p) llfx_bits(p, 123, 7)
#define STRETCH_RAND(p) llfx_bits(p, 130, 7)
#define POLY(p) llfx_bits(p, 122, 1)
#define CHANGE_FADE(p) llfx_bits(p, 115, 7)

typedef struct {
    float value, target, step;
    unsigned left;
} Ramp;

typedef struct {
    Ramp amp;
    unsigned releasing, late_attack;
} Envelope;

typedef struct {
    float pos, speed, pan;
} Head;

typedef struct {
    Head head[4];
    struct { unsigned left; float step; } fade[4];
    unsigned voices, release_frames;
    float scan, blend, blend_step;
    float scan_step, stretch_draw;
    unsigned engine, bank, length, newest, overlap, hop, loop_window;
} Player;

typedef struct { float mid, side; } Output;

typedef struct {
    int16_t pcm[2][CAPACITY];
    Envelope envelope[2];
    Player player[2];
    Ramp dry, wet, swap;
    Ramp restart_blend;
    Output anchor, last_primary;
    unsigned polyphonic, tail;
    uint32_t random;
    uint8_t values[20];
    uint8_t press, cancel, latch, bypassed;
    unsigned active, primary, latest, valid, size[2];
    unsigned capture, capture_delay, writing, count, limit;
    unsigned gap, quiet, armed, gate;
    int32_t input_peak;
    unsigned amp_attack, amp_release;
    unsigned capture_frames, swap_frames, grain_frames;
    unsigned engine, next_trig, foot_mode, foot_enabled, retrig_mode;
    float threshold, fast, slow, gate_peak;
    float recent_crest, crest_window;
    unsigned crest_slices;
    float attack_gain, mix, loop_fade, scan_step, window_random, spread;
    float detune, grain_variation, stretch_random;
    float retrig_step, retrig_phase;
} Streckwerk;

_Static_assert(sizeof(Streckwerk) == 39012, "manifest state size");

INLINE unsigned max_u(unsigned a, unsigned b) { return a > b ? a : b; }
INLINE unsigned min_u(unsigned a, unsigned b) { return a < b ? a : b; }
INLINE float min_f(float a, float b) { return a < b ? a : b; }
INLINE float max_f(float a, float b) { return a > b ? a : b; }

INLINE void ramp_to(Ramp *r, float target, unsigned frames)
{
    if (r->target == target) return;
    r->target = target;
    r->left = frames;
    r->step = (target - r->value) / frames;
}

INLINE float ramp_tick(Ramp *r)
{
    if (r->left) r->value = --r->left ? r->value + r->step : r->target;
    return r->value;
}

// Positive finite arguments only. Normalize the mantissa and approximate
// log2 without a libm dependency; these calculations run at control changes
// and grain/retrigger boundaries, never at audio sample rate.
INLINE float log2_positive(float value)
{
    union { float value; uint32_t bits; } x = {value};
    int exponent = (int)((x.bits >> 23) & 255u) - 127;
    x.bits = (x.bits & 0x7fffffu) | 0x3f800000u;
    float y = (x.value - 1.f) / (x.value + 1.f);
    float y2 = y * y;
    return exponent + 2.88539008f * y *
        (1.f + y2 * (1.f / 3 + y2 * (1.f / 5 + y2 * (1.f / 7 + y2 / 9))));
}

INLINE float logarithmic_draw(float base, float low, float high, float depth, float u)
{
    if (!depth || low == high) return base;
    float center = log2_positive(base);
    float lo = center + depth * (log2_positive(low) - center);
    float hi = center + depth * (log2_positive(high) - center);
    return max_f(low, min_f(high, exp2_control(lo + (hi - lo) * u)));
}

INLINE float grain_scan_step(const Streckwerk *s, float draw)
{
    // INF is a true freeze. A disabled random control retains live STRETCH.
    if (!s->scan_step || !s->stretch_random || draw < 0.f) return s->scan_step;
    float stretch = 1.f / s->scan_step;
    return 1.f / logarithmic_draw(stretch, 1.f, 128.f, s->stretch_random, draw);
}

static __attribute__((noinline)) void configure(Streckwerk *s, const uint8_t *p)
{
    unsigned rate = RETRIG_RATE(p), stretch = STRETCH(p);
    s->engine = ENGINE(p);
    s->polyphonic = POLY(p);
    s->next_trig = HOLD_MODE(p);
    s->foot_mode = FOOT_MODE(p);
    s->foot_enabled = PEDAL_HOLD(p);
    s->capture_frames = MS * max_u(20, min_u(200, CAPTURE(p)));
    s->swap_frames = max_u(TRANSITION, MS * CHANGE_FADE(p));
    s->grain_frames = MS * GRAIN_SIZE(p);
    s->grain_variation = SIZE_RAND(p) * .01f;
    s->amp_attack = max_u(TRANSITION, MS * AMP_ATTACK(p));
    s->amp_release = max_u(TRANSITION, MS * AMP_RELEASE(p));
    s->attack_gain = INITIAL_ATK(p) * .01f;
    s->mix = MIX(p) * .01f;
    unsigned fade = XFADE(p);
    s->loop_fade = (fade <= 50 ? fade : min_u(75, 50 + 2 * (fade - 50))) * .01f;
    s->scan_step = stretch == 129 ? 0.f : 1.f / max_u(1, min_u(128, stretch));
    s->stretch_random = STRETCH_RAND(p) * .01f;
    // Reuse the same draw on live control changes; only a restart draws again.
    for (unsigned i = 0; i < 2; ++i)
        if (s->player[i].engine == GRAIN)
            s->player[i].scan_step = grain_scan_step(s, s->player[i].stretch_draw);
    s->window_random = WINDOW_RAND(p) * .01f;
    s->detune = DETUNE(p) * (1.f / 1200);
    s->spread = SPREAD(p) * .01f;
    // The full scale of SENS moves the absolute onset threshold by 40 dB.
    s->threshold = 330.f * exp2_control(SENS(p) * (-6.64385619f / 100));
    s->retrig_mode = rate == 1;
    s->retrig_step = rate >= 2 ? (.5f / RATE) *
        exp2_control((rate - 2) * (8.64385619f / 120)) : 0.f;
    if (!rate) s->retrig_phase = 0.f;
}

INLINE float random_unit(Streckwerk *s)
{
    uint32_t x = s->random;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s->random = x;
    return (x >> 8) * (1.f / 16777216);
}

INLINE void pan_head(Streckwerk *s, Head *h)
{
    h->pan = s->spread ? (2.f * random_unit(s) - 1.f) * s->spread : 0.f;
}

// Draw one source window per LOOP player start (new capture or RETRIG).
// Scale the lower limit with the actual captured material: long captures
// must not collapse to tiny repeats, even at 100% depth. No short-window bias.
INLINE unsigned window_length(Streckwerk *s, unsigned available)
{
    if (!s->window_random || available <= MIN_CAPTURE) return available;
    unsigned floor = max_u(MIN_CAPTURE, (available + 1) / 2);
    unsigned range = (unsigned)((available - floor) * s->window_random);
    if (!range) return available;
    return available - range + (unsigned)(range * random_unit(s));
}

INLINE void start_head(Streckwerk *s, Head *h, float pos)
{
    h->pos = pos;
    h->speed = s->detune ? exp2_control(random_unit(s) * s->detune) : 1.f;
    pan_head(s, h);
}

// Each new repeat fades into the sum of the repeats already playing.
// Its attack ends on the previous repeat's last frame, even at different pitches.
static __attribute__((noinline)) void loop_head(Streckwerk *s, Player *p)
{
    unsigned attack = p->release_frames;
    p->newest = (p->newest + 1) & 3;
    p->voices = attack ? p->voices + 1 : 1;
    Head *h = &p->head[p->newest];
    start_head(s, h, 0.f);
    unsigned duration = (unsigned)(p->loop_window / h->speed);
    unsigned fade = (unsigned)(duration * s->loop_fade);
    // Keep legacy overlap spacing for a full capture. A shortened source
    // window stays fixed until RETRIG, with duration adjusted for head pitch.
    unsigned spacing = p->loop_window < p->length ? duration : p->length;
    p->hop = max_u(duration - fade, (spacing + 3) / 4);
    p->release_frames = duration - p->hop;
    // The incoming transition cannot outlive this repeat. With four live
    // heads, at least one transition must also finish before the next onset.
    attack = min_u(attack, duration);
    if (p->voices == 4 && p->fade[(p->newest + 2) & 3].left > p->hop &&
        p->fade[(p->newest + 3) & 3].left > p->hop)
        attack = min_u(attack, p->hop);
    p->fade[p->newest].left = attack;
    p->fade[p->newest].step = attack ? 1.f / attack : 0.f;
}

// Choose a complete, contiguous window. Wrap the scan cursor between
// grains, where the outgoing head already supplies a crossfade.
INLINE void start_grain(Streckwerk *s, Player *p)
{
    Head *h = &p->head[p->newest];
    start_head(s, h, 0.f);
    unsigned limit = (unsigned)(p->length / h->speed);
    unsigned span = min_u(s->grain_frames, limit);
    if (s->grain_variation) {
        unsigned lo = min_u(MIN_CAPTURE, limit);
        unsigned hi = min_u(CAPACITY, limit);
        span = (unsigned)(logarithmic_draw(span, lo, hi, s->grain_variation,
                                          random_unit(s)) + .5f);
        span = max_u(lo, min_u(hi, span));
    }
    // SIZE RAND is the only grain-duration randomizer. WINDOW RAND is LOOP-only.
    unsigned window = span;
    float travel = p->length - window * h->speed;
    if (travel < 1.f) p->scan = 0.f;
    else if (p->scan >= travel) p->scan -= (unsigned)(p->scan / travel) * travel;
    h->pos = max_f(0.f, p->scan);
    p->release_frames = min_u(2 * MS, window / 5);
    p->hop = window - p->release_frames;
}

static __attribute__((noinline)) void start_player(Streckwerk *s, Player *p,
                                             unsigned bank, unsigned engine, unsigned length)
{
    p->bank = bank;
    p->length = length;
    p->engine = engine;
    p->newest = 0;
    p->scan = p->blend = p->blend_step = 0.f;
    p->overlap = 0;
    if (engine == GRAIN) {
        p->stretch_draw = s->stretch_random && s->scan_step ? random_unit(s) : -1.f;
        p->scan_step = grain_scan_step(s, p->stretch_draw);
        start_grain(s, p);
    } else {
        p->loop_window = window_length(s, length);
        p->release_frames = 0;
        loop_head(s, p);
    }
}

INLINE float interpolate(const int16_t *pcm, float pos, unsigned size)
{
    unsigned i = (unsigned)pos;
    unsigned j = i + 1;
    float a = pcm[i], b = j < size ? pcm[j] : a;
    return a + (pos - i) * (b - a);
}

INLINE void mix_heads(Output *out, float a, float ap, float b, float bp, float blend)
{
    a *= 1.f - blend;
    b *= blend;
    out->mid = a + b;
    out->side = a * ap + b * bp;
}

static __attribute__((noinline)) void grain_tick(Streckwerk *s, Player *p,
                                                Output *out)
{
    unsigned size = p->length;
    const int16_t *pcm = s->pcm[p->bank];
    if (!p->hop) {
        p->newest ^= 1;
        unsigned fade = p->release_frames;
        start_grain(s, p);
        fade = min_u(fade, p->hop);
        p->blend = 0.f;
        p->blend_step = 1.f / fade;
        p->overlap = fade;
    }
    Head *head = &p->head[p->newest];
    float sample = interpolate(pcm, min_f(head->pos, size - 1.f), size);
    if (p->overlap) {
        Head *old = &p->head[p->newest ^ 1];
        float previous = interpolate(pcm, min_f(old->pos, size - 1.f), size);
        mix_heads(out, previous, old->pan, sample, head->pan, p->blend);
        --p->overlap;
        old->pos += old->speed;
        p->blend = min_f(1.f, p->blend + p->blend_step);
    } else {
        out->mid = sample;
        out->side = sample * head->pan;
    }
    head->pos += head->speed;
    p->scan += p->scan_step;
    --p->hop;
}

static __attribute__((noinline)) void loop_tick(Streckwerk *s, Player *p,
                                               Output *out)
{
    if (!p->hop) loop_head(s, p);
    --p->hop;
    unsigned count = p->voices;
    unsigned index = (p->newest + 5 - count) & 3;
    const int16_t *pcm = s->pcm[p->bank];
    for (unsigned i = 0; i < count; ++i, index = (index + 1) & 3) {
        Head *h = &p->head[index];
        float sample = interpolate(pcm, min_f(h->pos, p->length - 1.f), p->length);
        h->pos += h->speed;
        float side = sample * h->pan;
        if (!i) {
            out->mid = sample;
            out->side = side;
            continue;
        }
        float t = 1.f - p->fade[index].left * p->fade[index].step;
        float gain = t * t * (3.f - 2.f * t);
        out->mid += (sample - out->mid) * gain;
        out->side += (side - out->side) * gain;
        if (!--p->fade[index].left) p->voices = count - i;
    }
}

INLINE void start_envelope(Streckwerk *s, Envelope *e)
{
    e->amp.value = e->amp.target = 0.f;
    e->amp.left = 0;
    e->releasing = 0;
    // A note that ended during capture still gets an audible start.
    e->late_attack = !s->gate && !s->next_trig;
    ramp_to(&e->amp, 1.f, e->late_attack ? min_u(s->amp_attack, 20 * MS) : s->amp_attack);
}

static __attribute__((noinline)) void articulate(Streckwerk *s, Envelope *e)
{
    if (!e->releasing) {
        e->releasing = 1;
        ramp_to(&e->amp, 0.f, s->amp_release);
    } else {
        e->releasing = 0;
        ramp_to(&e->amp, 1.f, s->amp_attack);
    }
}

INLINE void envelope_gate(Streckwerk *s, Envelope *e)
{
    if ((!e->releasing && !s->gate && !s->next_trig &&
         (!e->late_attack || !e->amp.left)) ||
        (e->releasing && s->next_trig))
        articulate(s, e);
}

static __attribute__((noinline)) void select_player(Streckwerk *s, unsigned bank,
                                                   unsigned fade, unsigned length)
{
    if (s->tail && bank == s->player[s->primary].bank) {
        // Both readers are occupied. Splice a playback restart from the last
        // rendered primary sample without borrowing the releasing reader.
        s->anchor = s->active ? s->last_primary : (Output){0.f, 0.f};
        start_player(s, &s->player[s->primary], bank, s->engine, length);
        s->restart_blend = (Ramp){0};
        ramp_to(&s->restart_blend, 1.f, min_u(fade, MS));
        s->active = 1;
        return;
    }
    s->restart_blend.left = 0;
    s->primary ^= 1;
    start_player(s, &s->player[s->primary], bank, s->engine, length);
    s->swap.value = s->swap.target = 1.f;
    s->swap.left = 0;
    if (s->active) {
        s->swap.value = s->swap.target = 0.f;
        ramp_to(&s->swap, 1.f, fade);
    }
    s->active = 1;
}

INLINE void finish_capture(Streckwerk *s)
{
    s->capture = IDLE;
    if (s->count < MIN_CAPTURE) return;
    unsigned bank = s->writing;
    s->size[bank] = s->count;
    s->latest = bank;
    s->valid = 1;
    start_envelope(s, &s->envelope[bank]);
    unsigned overlap = s->polyphonic && s->active;
    select_player(s, bank, s->swap_frames, s->count);
    if (overlap) {
        Envelope *old = &s->envelope[bank ^ 1];
        if (!old->releasing) articulate(s, old);
        s->tail = 1;
        s->swap.left = 0;
    }
    s->retrig_phase = 0.f;
}

INLINE unsigned detect(Streckwerk *s, float peak)
{
    // Compare crests with a longer-term crest reference. A reference based
    // on rectified waveform mean mistakes beating strings for fresh picks.
    unsigned previously_open = s->gate;
    // Keep a crest from before the pick: comparing with the instantaneous
    // peak would reject attacks that build over several detector slices.
    if (!s->crest_slices) {
        s->recent_crest = max_f(s->crest_window, .92f * s->recent_crest);
        s->crest_window = 0.f;
        s->crest_slices = 12 * MS / SLICE;
    }
    --s->crest_slices;
    s->crest_window = max_f(peak, s->crest_window);
    s->fast = max_f(peak, s->fast * .99308f);  // 24 ms peak release
    s->slow += (s->fast - s->slow) * .00416f;  // 40 ms crest reference
    s->gate_peak = max_f(peak, s->gate_peak * .98925086f);
    float threshold = s->threshold;
    if (s->gate_peak >= threshold) {
        s->gate = 1;
        s->quiet = 0;
    } else if (s->gate && s->gate_peak < threshold * .55f) {
        s->quiet += SLICE;
        if (s->quiet >= 12 * MS) s->gate = 0;
    } else {
        s->quiet = 0;
    }
    s->gap -= min_u(SLICE, s->gap);
    if (!s->gate || s->fast < 1.15f * s->slow) s->armed = 1;
    unsigned opening = !previously_open && s->gate;
    if (!s->gate || s->gap || (!opening && (!s->armed ||
        peak < max_f(threshold, 1.75f * s->slow) || peak < 1.16f * s->recent_crest))) return 0;
    s->armed = 0;
    s->gap = 70 * MS;
    return 1;
}

INLINE void foot_control(Streckwerk *s, const uint8_t *port, unsigned reset)
{
    unsigned press = llfx_foot_presses(port, LLFX_FOOT_UP);
    unsigned cancel = port[LLFX_HOLD_CANCEL];
    if (reset || cancel != s->cancel || !s->foot_enabled || !s->foot_mode) {
        s->latch = 0;
    } else {
        s->latch ^= (press ^ s->press) & 1;
    }
    s->cancel = cancel;
    s->press = press;
    unsigned on = s->foot_mode ? s->latch : llfx_foot_held(port, LLFX_FOOT_UP);
    s->bypassed = s->foot_enabled && !on;
}

INLINE void render(Streckwerk *s, Player *p, Output *out)
{
    if (p->engine == GRAIN) grain_tick(s, p, out);
    else loop_tick(s, p, out);
}

INLINE void dry_target(Streckwerk *s)
{
    float target = s->bypassed ? 1.f : s->active && !s->capture ? 1.f - s->mix : s->attack_gain;
    ramp_to(&s->dry, target, TRANSITION);
}

// A span without a splice, wrap or gain change keeps the read positions
// and gains local. Capture and bank crossfades use the sample path.
static __attribute__((noinline)) void read_span(const int16_t *src, Head *head, Head *old,
                                                Player *p, float volume,
                                                float dry, int32_t *pcm, unsigned frames)
{
    float l = volume * (1.f + head->pan), r = volume * (1.f - head->pan);
    float pos = head->pos;
    if (old) {
        float old_l = volume * (1.f + old->pan), old_r = volume * (1.f - old->pan);
        float previous = old->pos, blend = p->blend, step = p->blend_step;
        for (unsigned i = 0; i < frames; ++i, pcm += 2) {
            unsigned at = (unsigned)pos, last = (unsigned)previous;
            float a = src[at], b = src[last];
            a += (pos - at) * (src[at+1] - a);
            b += (previous - last) * (src[last+1] - b);
            a *= blend;
            b *= 1.f - blend;
            float left = a * l + b * old_l, right = a * r + b * old_r;
            if (dry) {
                left += pcm[0] * dry;
                right += pcm[1] * dry;
            }
            pcm[0] = llfx_audio_sample(left);
            pcm[1] = llfx_audio_sample(right);
            pos += head->speed;
            previous += old->speed;
            blend = min_f(1.f, blend + step);
        }
        p->blend = blend;
        old->pos = previous;
    } else {
        for (unsigned i = 0; i < frames; ++i, pcm += 2) {
            unsigned at = (unsigned)pos;
            float a = src[at], b = src[at + 1];
            float sample = a + (pos - at) * (b - a);
            float left = sample * l, right = sample * r;
            if (dry) {
                left += pcm[0] * dry;
                right += pcm[1] * dry;
            }
            pcm[0] = llfx_audio_sample(left);
            pcm[1] = llfx_audio_sample(right);
            pos += head->speed;
        }
    }
    head->pos = pos;
}

INLINE unsigned render_span(Streckwerk *s, Player *p, Envelope *e, float volume,
                            int32_t *pcm, unsigned frames)
{
    Head *head = &p->head[p->newest], *old = 0;
    float size = p->length, distance = head->speed * frames;
    // Leave a margin of one sample for the interpolator and accumulated
    // rounding error in the read positions and boundary comparisons.
    if (head->pos + distance >= size - 1.f) return 0;
    if (p->engine == GRAIN) {
        if (p->hop < frames) return 0;
        if (p->overlap) {
            old = &p->head[p->newest ^ 1];
            if (p->overlap < frames || old->pos + old->speed * frames >= size - 1.f) return 0;
            p->overlap -= frames;
        }
        p->hop -= frames;
        float scan = p->scan;
        for (unsigned j = 0; j < frames; ++j)
            scan += p->scan_step;
        p->scan = scan;
    } else {
        if (p->voices != 1 || p->hop < frames) return 0;
        p->hop -= frames;
    }
    read_span(s->pcm[p->bank], head, old, p, volume * e->amp.value,
              s->dry.value, pcm, frames);
    return 1;
}

static __attribute__((noinline)) void process_slice(Streckwerk *s, int32_t *pcm,
                                                    const int32_t *raw, unsigned frames, float retrig)
{
    // One timing quantum across all DMA sizes. Detect the preceding quantum,
    // so the dry path is causal and every capture starts at the same sample.
    unsigned onset = detect(s, raw ? s->input_peak * (1.f / 2048) : 0.f);
    int32_t peak = 0;
    for (unsigned j = 0; raw && j < 2*frames; ++j) {
        int32_t magnitude = __builtin_abs(llfx_raw_input_sample(raw, j >> 1, j & 1));
        if (peak < magnitude) peak = magnitude;
    }
    s->input_peak = peak;
    if (s->tail && (!s->polyphonic || (onset && !s->capture))) {
        // Retire the older voice before writing into its PCM bank.
        Ramp *amp = &s->envelope[s->latest ^ 1].amp;
        if (amp->left > 2 * MS) {
            amp->left = 2 * MS;
            amp->step = -amp->value / amp->left;
        }
    }
    if (onset && !s->capture && (!s->swap.left ||
        (s->polyphonic && s->player[0].bank == s->player[1].bank))) {
        s->writing = s->valid ? s->latest ^ 1 : 0;
        s->capture_delay = s->engine == GRAIN ? GRAIN_SETTLE : 0;
        s->capture = s->capture_delay || s->tail ? WAIT_CAPTURE : RECORDING;
        s->limit = s->capture_frames;
        s->count = 0;
    }
    Player *newest = &s->player[s->primary];
    Envelope *e = &s->envelope[newest->bank];
    Envelope *previous = &s->envelope[s->player[s->primary ^ 1].bank];
    if (s->active) {
        envelope_gate(s, e);
        if (s->swap.left && previous != e) {
            envelope_gate(s, previous);
        }
    }
    dry_target(s);
    float wet_settled = 2048.f * s->wet.target;
    if (!s->capture && !s->tail && !s->restart_blend.left && !s->dry.left && !s->wet.left) {
        if (!s->active && s->dry.value == 1.f) return;
        if (s->active && !s->swap.left && !retrig && newest->engine == s->engine &&
            !e->amp.left && e->amp.value &&
            render_span(s, newest, e, wet_settled, pcm, frames)) return;
    }

    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        if (s->capture == WAIT_CAPTURE) {
            if (!s->gate) s->capture = IDLE;
            else if (s->capture_delay) --s->capture_delay;
            else if (!s->tail) s->capture = RECORDING;
        }
        if (s->capture == RECORDING) {
            s->pcm[s->writing][s->count++] = (int16_t)(llfx_mono(pcm) >> 11);
            if (s->count == s->limit || !s->gate) s->capture = READY;
        }
        if (s->capture == READY && !s->swap.left) {
            finish_capture(s);
            newest = &s->player[s->primary];
            previous = &s->envelope[s->player[s->primary ^ 1].bank];
            e = &s->envelope[newest->bank];
            dry_target(s);
        }

        Output out = {0.f, 0.f};
        if (s->active) {
            unsigned restart = 0;
            if (retrig) {
                s->retrig_phase += retrig;
                if (s->retrig_phase >= 1.f) {
                    s->retrig_phase -= 1.f;
                    restart = 1;
                }
            }
            if (!s->swap.left && (restart || newest->engine != s->engine)) {
                unsigned fade = newest->engine != s->engine ? 96 : 48;
                if (restart && newest->engine == s->engine && s->engine != GRAIN) {
                    float span = min_f(newest->length, 1.f / retrig);
                    fade = max_u(1, (unsigned)(span * s->loop_fade));
                }
                select_player(s, newest->bank, fade, newest->length);
                newest = &s->player[s->primary];
                previous = e;
            }
            float amp = ramp_tick(&e->amp);
            render(s, newest, &out);
            if (s->restart_blend.left) {
                float blend = ramp_tick(&s->restart_blend);
                out.mid = s->anchor.mid + blend * (out.mid - s->anchor.mid);
                out.side = s->anchor.side + blend * (out.side - s->anchor.side);
            }
            if (s->tail) s->last_primary = out;
            if (s->swap.left) {
                Player *old = &s->player[s->primary ^ 1];
                float previous_amp = amp;
                if (previous != e) {
                    previous_amp = ramp_tick(&previous->amp);
                }
                Output past;
                render(s, old, &past);
                float blend = s->swap.value;
                ramp_tick(&s->swap);
                float a = blend * amp, b = (1.f - blend) * previous_amp;
                out.mid = out.mid * a + past.mid * b;
                out.side = out.side * a + past.side * b;
            } else {
                out.mid *= amp;
                out.side *= amp;
                if (e->releasing && !amp) {
                    s->active = 0;
                    dry_target(s);
                }
            }
        }

        if (s->tail) {
            Player *tail = &s->player[s->primary ^ 1];
            float gain = ramp_tick(&s->envelope[tail->bank].amp);
            if (gain > 0.f) {
                Output voice;
                render(s, tail, &voice);
                out.mid += gain * voice.mid;
                out.side += gain * voice.side;
            } else s->tail = 0;
        }

        float dry = ramp_tick(&s->dry);
        float wet = s->wet.left ? 2048.f * ramp_tick(&s->wet) : wet_settled;
        if (dry == 1.f && ((!s->active && !s->tail) || !wet)) continue;
        float left = wet * (out.mid + out.side), right = wet * (out.mid - out.side);
        if (dry) {
            left += pcm[0] * dry;
            right += pcm[1] * dry;
        }
        pcm[0] = llfx_audio_sample(left);
        pcm[1] = llfx_audio_sample(right);
    }
}

void llfx_process(void *state, const uint8_t *port, int32_t *pcm, unsigned frames)
{
    Streckwerk *s = state;
    const uint8_t *p = llfx_parameter_data(port);
    unsigned first = !s->random, changed = first;
    unsigned foot_changed = FOOT_MODE(p) != s->foot_mode || PEDAL_HOLD(p) != s->foot_enabled;
    for (unsigned i = 0; i < sizeof s->values; i += 4) {
        // The last load also includes unused snapshot padding.
        uint32_t a, b;
        __builtin_memcpy(&a, s->values + i, 4);
        __builtin_memcpy(&b, p + i, 4);
        changed |= a ^ b;
        __builtin_memcpy(s->values + i, &b, 4);
    }
    if (changed) configure(s, p);
    unsigned was_bypassed = s->bypassed;
    foot_control(s, port, first || foot_changed);
    if (first) {
        s->random = 0xc07d1e97u;
        s->armed = 1;
        s->dry.value = s->dry.target = s->bypassed ? 1.f : s->attack_gain;
        s->wet.value = s->wet.target = s->bypassed ? 0.f : s->mix;
    }
    if (was_bypassed) {
        // Finish the 24-frame fade even on a very fast MIDI re-press.
        if (s->wet.left || s->dry.left) s->bypassed = 1;
        else if (s->bypassed) return;
    } else if (s->bypassed) {
        // Re-arm detection for a note already sounding on the next press.
        s->capture = IDLE;
        s->gap = s->gate = s->input_peak = 0;
        s->fast = s->slow = s->gate_peak = 0.f;
        s->recent_crest = s->crest_window = 0.f;
        s->crest_slices = 0;
    }
    const int32_t *raw = s->bypassed ? 0 : llfx_raw_input(port);
    float retrig = s->retrig_mode ? llfx_sync_hz(port, 0.f) * (1.f / RATE) : s->retrig_step;
    ramp_to(&s->wet, s->bypassed ? 0.f : s->mix, TRANSITION);
    for (unsigned i = 0; i < frames; i += SLICE)
        process_slice(s, pcm + 2*i, raw ? raw + 2*i : 0, min_u(SLICE, frames-i), retrig);
    if (s->bypassed && !s->wet.left && !s->dry.left) {
        s->active = s->tail = s->valid = 0;
        s->swap.left = s->restart_blend.left = 0;
    }
}
