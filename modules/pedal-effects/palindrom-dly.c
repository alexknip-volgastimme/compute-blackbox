// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"
#include "levels.h"

enum {
    WET_RATE = 24000, MIN_TIME = 240, MAX_TIME = 28800,
    BLOCK = 64, PENDING = 16, BLOCKS = MAX_TIME / BLOCK + PENDING,
    EDGE = 256, SPATIAL = 256, MOD_TICK = 16,
    QUIET_SAMPLES = 3360, QUIET_LEVEL = 12000, ATTACK_LEVEL = 24000
};

typedef struct {
    uint16_t block, used, length;
} Window;

typedef struct {
    float even[2], odd[2];
} Halfband;

typedef struct {
    float z, gain, target, blend;
    unsigned enabled;
} Cut;

typedef struct {
    float phase, rate, depth, target;
    float first, second, next;
    float center, spread, center_step, spread_step;
    uint32_t seed;
    unsigned shape, tick;
} Mod;

typedef struct {
    uint32_t controls[4], sync;
    unsigned ready, phase, period, target, quiet, peak, raw_first;
    unsigned next_block, free_block, pending_read, pending_write;
    unsigned left, duration, stride, remainder;
    float inv_duration;
    Window record, play, pending[PENDING];
    unsigned edge_pos, fade_from, fade_left, fade_length;
    float fade_inv;
    unsigned spatial_pos;
    float wet_gain, wet_target, dry_gain, dry_target, feedback, feedback_target, width, width_target;
    float input_first, odd_left, odd_right, dc_in, dc_out;
    Halfband down, up_left, up_right;
    Cut low, high;
    Mod mod;
} Engine;

typedef struct {
    Engine e;
    float edge[EDGE], spatial[SPATIAL];
    uint16_t previous[BLOCKS + 1];
    int16_t pcm[BLOCKS][BLOCK];
} Palindrom;

// A qualified attack can add one pending window per quiet interval. Each
// pending window, the active reader and the writer can each own one partial
// block. This leaves space for the extra lookahead sample during resizing.
_Static_assert(PENDING > MAX_TIME / QUIET_SAMPLES + 4, "PALINDROM pool reserve");
_Static_assert(sizeof(Palindrom) == 63044, "PALINDROM manifest state size");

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

INLINE float noise(Mod *m)
{
    uint32_t x = m->seed;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    m->seed = x;
    return (float)(x & 65535u) * (2.f / 65535.f) - 1.f;
}

INLINE float motion(const Mod *m, float p)
{
    if (m->shape == 2) {
        // POLY24's cubic interpolation with zero slope at both ends.
        float a = m->first, b = m->second;
        if (p >= 1.f) { p -= 1.f; a = b; b = m->next; }
        return a + (b - a) * p * p * (3.f - 2.f * p);
    }
    if (p >= 1.f) p -= 1.f;
    return m->shape == 1 ? 1.f - 4.f * __builtin_fabsf(p - .5f) : sine(p);
}

static void mod_tick(Mod *m)
{
    m->depth = follow(m->depth, m->target, .125f);
    if (m->depth > 0.f) {
        m->phase += m->rate;
        if (m->phase >= 1.f) {
            m->phase -= 1.f;
            m->first = m->second;
            m->second = m->next;
            m->next = noise(m);
        }
    }
    float a = m->depth > 0.f ? motion(m, m->phase) : 0.f;
    float b = m->depth > 0.f ? motion(m, m->phase + .25f) : 0.f;
    m->center_step = (m->depth * (54.f + 50.f * a) - m->center) * (1.f / MOD_TICK);
    m->spread_step = (m->depth * 24.f * b - m->spread) * (1.f / MOD_TICK);
    m->tick = MOD_TICK;
}

INLINE float spatial_tap(const Palindrom *s, unsigned pos, float delay)
{
    unsigned d = (unsigned)delay;
    float a = s->spatial[(pos - d) & (SPATIAL - 1)];
    float b = s->spatial[(pos - d - 1) & (SPATIAL - 1)];
    return a + (delay - d) * (b - a);
}

INLINE void stereo(Palindrom *s, float x, float *left, float *right)
{
    Engine *e = &s->e;
    Mod *m = &e->mod;
    unsigned pos = e->spatial_pos;
    s->spatial[pos] = x;
    e->spatial_pos = (pos + 1) & (SPATIAL - 1);

    float center = x;
    if (m->target != 0.f || m->depth != 0.f || m->tick) {
        if (!m->tick) mod_tick(m);
        --m->tick;
        m->center += m->center_step;
        m->spread += m->spread_step;
        // Clear residue at the end of the last depth ramp.
        if (!m->tick && m->depth == 0.f) m->center = m->spread = 0.f;
        center = spatial_tap(s, pos, __builtin_fmaxf(0.f, m->center));
    }

    float side = 0.f;
    if (e->width != 0.f) {
        float a = spatial_tap(s, pos, m->center + 30.f + m->spread);
        float b = spatial_tap(s, pos, m->center + 138.f - m->spread);
        side = .36f * e->width * (a - b);
    }
    *left = center + side;
    *right = center - side;
}

INLINE float cut(Cut *c, float x, int highpass)
{
    if (c->blend == 0.f) { c->z = x; return x; }
    float v = c->gain * (x - c->z);
    float y = c->z + v;
    c->z = y + v;
    return highpass ? x - c->blend * y : x + c->blend * (y - x);
}

INLINE float gain_for(unsigned hz)
{
    float phase = hz * (.5f / WET_RATE);
    float sn = sine(phase), cs = sine(phase + .25f);
    return sn / (sn + cs);
}

INLINE void set_cut(Cut *c, unsigned hz)
{
    c->enabled = hz != 0;
    if (hz) c->target = gain_for(hz);
}

// The capture stack owns new blocks. The playback stack returns each
// block only after its last sample (including its interpolation tap) is read.
INLINE void write_sample(Palindrom *s, float value, int active)
{
    Engine *e = &s->e;
    Window *w = &e->record;
    if (w->used == BLOCK || !w->block) {
        unsigned b = e->free_block;
        if (b) e->free_block = s->previous[b];
        else b = ++e->next_block;
        s->previous[b] = w->block;
        w->block = b;
        w->used = 0;
    }
    float x = clamp(value * 8192.f, -32767.f, 32767.f);
    // Round active recordings. Truncate detached tails so a repeat below
    // one PCM16 step cannot round back up and pin the host's silence timer.
    if (active) x += x < 0.f ? -.5f : .5f;
    s->pcm[w->block - 1][w->used++] = (int16_t)x;
    ++w->length;
}

INLINE void consume(Palindrom *s, Window *w)
{
    --w->length;
    if (--w->used == 0) {
        unsigned b = w->block;
        w->block = s->previous[b];
        w->used = w->block ? BLOCK : 0;
        s->previous[b] = s->e.free_block;
        s->e.free_block = b;
    }
}

INLINE float read_sample(Palindrom *s)
{
    Engine *e = &s->e;
    Window *w = &e->play;
    if (!w->block) return 0.f; // First recording has a silent playback clock.
    float x = s->pcm[w->block - 1][w->used - 1];
    if (e->stride == e->duration) {
        consume(s, w);
    } else {
        if (e->remainder && w->length > 1) {
            float next = w->used > 1 ? s->pcm[w->block - 1][w->used - 2] :
                         s->pcm[s->previous[w->block] - 1][BLOCK - 1];
            x += (e->remainder * e->inv_duration) * (next - x);
        }
        // The period changes by at most 1/4 per window. The integer phase
        // therefore advances by at most two samples and drains the stack exactly.
        unsigned advance = e->remainder + e->stride;
        if (advance >= e->duration) {
            advance -= e->duration;
            consume(s, w);
            if (advance >= e->duration) {
                advance -= e->duration;
                consume(s, w);
            }
        }
        e->remainder = advance;
    }
    return x * (1.f / 8192.f);
}

INLINE void close_recording(Engine *e)
{
    Window *w = &e->pending[e->pending_write];
    w->block = e->record.block;
    w->used = e->record.used;
    w->length = e->record.length;
    e->pending_write = (e->pending_write + 1) & (PENDING - 1);
    e->record.block = e->record.used = e->record.length = 0;
}

static void next_playback(Engine *e)
{
    unsigned previous_duration = e->duration;
    unsigned duration;
    if (e->record.length == e->period) {
        // Outstanding playback durations sum to the period at every attack.
        // Consequently a complete recording coincides with an empty queue.
        close_recording(e);
        unsigned step = e->period >> 2;
        unsigned lo = e->period - step, hi = e->period + step;
        e->period = e->target < lo ? lo : e->target > hi ? hi : e->target;
        duration = e->period;
    } else {
        duration = e->pending[e->pending_read].length;
    }
    const Window *w = &e->pending[e->pending_read];
    e->play.block = w->block;
    e->play.used = w->used;
    e->play.length = w->length;
    e->pending_read = (e->pending_read + 1) & (PENDING - 1);
    e->left = e->duration = duration;
    e->stride = e->play.length;
    e->remainder = 0;
    if (e->stride != duration) e->inv_duration = 1.f / duration;

    unsigned fade = (duration < previous_duration ? duration : previous_duration) >> 3;
    if (fade < 12) fade = 12;
    if (fade > 96) fade = 96;
    e->fade_length = e->fade_left = fade;
    e->fade_inv = 1.f / fade;
    e->fade_from = e->edge_pos - 1;
}

INLINE float crossfade(Palindrom *s, float x)
{
    Engine *e = &s->e;
    if (e->fade_left) {
        // The outgoing edge folds back for a few samples. Reuse only wet
        // output already heard. The feedback loop gets the untouched reversal.
        unsigned elapsed = e->fade_length - e->fade_left--;
        float t = elapsed * e->fade_inv;
        t = t * t * (3.f - 2.f * t);
        float last = s->edge[(e->fade_from - elapsed) & (EDGE - 1)];
        x = last + t * (x - last);
    }
    s->edge[e->edge_pos] = x;
    e->edge_pos = (e->edge_pos + 1) & (EDGE - 1);
    return x;
}

static void configure(Engine *e, const uint8_t *p, uint32_t sync)
{
    float time = llfx_sync_frames(p, 48.f * llfx_bits(p, 0, 16));
    e->target = (unsigned)(clamp(.5f * time, MIN_TIME, MAX_TIME) + .5f);
    e->wet_target = llfx_level_gain(p[5]);
    e->dry_target = llfx_level_gain(p[6]);
    e->feedback_target = clamp(p[2], 0.f, 100.f) * .01f;
    e->width_target = clamp(p[4], 0.f, 100.f) * .01f;
    unsigned rate = p[7] < 140 ? p[7] : 140;
    float hz = rate <= 50 ? .05f * exp2_control(rate * .0561470984f) :
                          .35f * exp2_control((rate - 50) * .0537389030f);
    e->mod.rate = hz * (MOD_TICK / (float)WET_RATE);
    e->mod.target = clamp(p[8], 0.f, 100.f) * .01f;
    e->mod.shape = p[9];
    unsigned low = llfx_bits(p, 80, 16), high = llfx_bits(p, 96, 16);
    set_cut(&e->low, low <= 1000 ? low : 1000);
    set_cut(&e->high, high <= 11000 ? (high >= 500 ? high : 500) : 0);

    if (!e->ready) {
        e->period = e->duration = e->left = e->target;
        e->quiet = QUIET_SAMPLES;
        e->wet_gain = e->wet_target;
        e->dry_gain = e->dry_target;
        e->feedback = e->feedback_target;
        e->width = e->width_target;
        e->low.gain = e->low.target;
        e->high.gain = e->high.target;
        e->low.blend = e->low.enabled;
        e->high.blend = e->high.enabled;
        e->mod.depth = e->mod.target;
        e->mod.seed = 0x5da83f29u;
        e->mod.first = noise(&e->mod);
        e->mod.second = noise(&e->mod);
        e->mod.next = noise(&e->mod);
        e->ready = 1;
    }
    for (unsigned i = 0; i < 4; ++i) e->controls[i] = llfx_clock_word(p, 4 * i);
    e->sync = sync;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Palindrom *s = state;
    Engine *e = &s->e;
    if (p[LLFX_RESET] && e->ready) {
        // Reset ownership in constant time, even at maximum TIME.
        // Spatial and edge history sit outside the allocator.
        volatile unsigned char *bytes = (volatile unsigned char *)e;
        for (unsigned i = 0; i < sizeof(*e); ++i) bytes[i] = 0;
        for (unsigned i = 0; i < SPATIAL; ++i) s->spatial[i] = 0.f;
    }
    uint32_t sync = llfx_clock_word(p, LLFX_SYNC_FRAMES);
    if (!e->ready || e->sync != sync ||
        e->controls[0] != llfx_clock_word(p, 0) || e->controls[1] != llfx_clock_word(p, 4) ||
        e->controls[2] != llfx_clock_word(p, 8) || e->controls[3] != llfx_clock_word(p, 12))
        configure(e, p, sync);
    const int32_t *raw = llfx_raw_input(p);
    unsigned retrig = p[3];
    // A detached tail gets silence from the host. Let it decay even if the
    // active preset was recirculating at unity with both filters bypassed.
    float feedback = raw ? e->feedback_target : __builtin_fminf(e->feedback_target, .55f);

    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        float mid = (float)llfx_mono(pcm) * (1.f / LLFX_FS);
        float l = e->odd_left, r = e->odd_right;
        if (!e->phase) {
            e->input_first = mid;
            e->raw_first = raw ? raw_peak(raw, i) : 0;
        } else {
            // Track quiet time across mode toggles and short detached tails.
            // Arming on every toggle could queue unbounded prefix windows.
            unsigned peak = raw ? raw_peak(raw, i) : 0;
            if (e->raw_first > peak) peak = e->raw_first;
            // During a time glide let each recording finish so repeated
            // attacks cannot indefinitely postpone the next length.
            if (attack(e, peak) && retrig && e->period == e->target && e->record.length)
                close_recording(e);
            float input = .5f * (even(&e->down, mid) + odd(&e->down, e->input_first));
            float wet = read_sample(s);
            e->feedback = follow(e->feedback, feedback, .003f);
            float clipped = clamp(wet * e->feedback, -1.75f, 2.f);
            float fb = .9995f * (clipped - e->dc_in) + .999f * e->dc_out;
            e->dc_in = clipped;
            e->dc_out = fb;
            e->low.gain = follow(e->low.gain, e->low.target, .003f);
            e->high.gain = follow(e->high.gain, e->high.target, .003f);
            e->low.blend = follow(e->low.blend, e->low.enabled, .003f);
            e->high.blend = follow(e->high.blend, e->high.enabled, .003f);
            write_sample(s, cut(&e->high, cut(&e->low, input + fb, 1), 0), raw != 0);

            e->width = follow(e->width, e->width_target, .003f);
            e->wet_gain = follow(e->wet_gain, e->wet_target, .003f);
            e->dry_gain = follow(e->dry_gain, e->dry_target, .003f);
            stereo(s, crossfade(s, wet), &l, &r);
            if (--e->left == 0) next_playback(e);
            if (e->width == 0.f) {
                // Keep both reconstruction filters in phase for WIDTH edits.
                e->odd_left = e->odd_right = odd(&e->up_left, l);
                l = r = even(&e->up_left, l);
                e->up_right.even[0] = e->up_left.even[0];
                e->up_right.even[1] = e->up_left.even[1];
                e->up_right.odd[0] = e->up_left.odd[0];
                e->up_right.odd[1] = e->up_left.odd[1];
            } else {
                e->odd_left = odd(&e->up_left, l);
                e->odd_right = odd(&e->up_right, r);
                l = even(&e->up_left, l);
                r = even(&e->up_right, r);
            }
        }
        e->phase ^= 1;
        if (e->wet_gain != 0.f || e->dry_gain != 1.f) {
            float dry = e->dry_gain, wet = e->wet_gain * LLFX_FS;
            pcm[0] = pcm24(dry * pcm[0] + wet * l);
            pcm[1] = pcm24(dry * pcm[1] + wet * r);
        }
    }
}
