// SPDX-License-Identifier: GPL-3.0-only
// Loop-point and wrapping read-phase design adapted from Emilie Gillet's
// Clouds LoopingSamplePlayer (2014, MIT). See LICENSES/Clouds-MIT.txt.
#include "levels.h"

enum { MODE, LATCH, SYNC, GRAIN, FRAME, RANDOM, SHAPE, DENSITY,
       DEGRADE, DESTROY, CHAOS, MUTE, WET, VOLUME, CLICKS, DRY };
// The default 32 ms grain fits entirely in PCM16. Eight extra four-frame
// cells protect both interpolation neighbours across the 512 ms wrap.
enum { NEAR = 32*48, HISTORY = 512*48, PAGE = 16, POINTS = HISTORY/4+8,
       BANK = NEAR*2, WORDS = (BANK + POINTS/8*9 + PAGE-1)/PAGE*PAGE,
       GROUPS = (WORDS/PAGE + 31)/32 };
#define INLINE static inline __attribute__((always_inline))

typedef struct { int sum, alternating, magnitude; } Band;

typedef struct {
    int16_t live[WORDS], frozen[WORDS];
    uint32_t root, pages[GROUPS];
    unsigned head, anchor, pcm_head, pcm_anchor, active, binding;
    unsigned boundary, fade_left, fade_length;
    int last_wet[2];
    unsigned count, length, span, phase, skipped;
    int speed;
    uint8_t presses[2], cancel;
    uint32_t grain_rng, chaos_rng, density_rng;
    Band group4[2];
    int fade_from[2];
    int held[2];
    unsigned hold, frame_left, shape;
    float grain_error, frame_error, frame_period, shape_gain;
    LlfxLevels levels;
} Machine;
_Static_assert(LLFX_SAMPLE_RATE == 48000, "requires 48 kHz");
_Static_assert(GROUPS <= 32, "page groups must fit in the root bitmap");
_Static_assert(PAGE >= 9 && POINTS % 8 == 0, "compressed group spans at most two pages");
_Static_assert(BANK % PAGE == 0 && PAGE % 2 == 0, "PCM pages hold complete stereo pairs");
_Static_assert(sizeof(Machine) <= 40272, "LLFX state too small");

INLINE unsigned noise(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state >> 16;
}

// The recorder has 24 relative grain sizes including 1/64 and 1/128.
INLINE unsigned grain_ticks(unsigned index)
{
    unsigned octave=index/3;
    return index==23 ? 1152 : index==0 ? 4 : index%3==0 ? 9u<<(octave-1) :
           (index%3==1 ? 6u : 8u)<<octave;
}

INLINE unsigned free_period(unsigned index,unsigned frame)
{
    // Slots 16..23 keep their Sync ratios and fill the last 128 ms
    // of the free scale. A Sync-only GRID slot displays the free minimum.
    if (frame && index >= 16) return index < 24 ? (index+9)*16*48 : 48;
    unsigned samples=index<2 ? 6u<<index : (index&1 ? 36u : 24u)<<((index-2)/2);
    return samples<<(frame ? 3 : 0);
}

INLINE unsigned frame_index(unsigned index)
{
    return index<24 ? index : index==29 ? 6 : index-24;
}

INLINE float grid_frames(const uint8_t *port)
{
    float grid=llfx_sync_frames(port,0.f);
    unsigned index=llfx_parameter_data(port)[FRAME];
    if (index<24) return grid;
    return grid*(index==24 || index==25 || index==27 ? .25f : .5f);
}

INLINE unsigned next_length(float samples, float *error)
{
    unsigned n = (unsigned)samples;
    *error += samples - n;
    if (*error >= 1.f) { *error -= 1.f; ++n; }
    return n;
}

INLINE unsigned radius(unsigned amount) { return (amount * 23 + 99) / 100; }

INLINE unsigned random_grain(Machine *s, const uint8_t *p)
{
    unsigned i = p[GRAIN], amount = p[RANDOM];
    if (!amount || noise(&s->grain_rng) * 100u >= (amount << 16)) return i;
    unsigned r = radius(amount);
    unsigned lo = i > r ? i-r : 0, hi = i+r < 23 ? i+r : 23;
    // Draw from the neighbours, excluding the unchanged choice.
    unsigned pick = lo + ((noise(&s->grain_rng) * (hi-lo)) >> 16);
    return pick + (pick >= i);
}

// Longer history uses an 8-bit sign/exponent/mantissa per lane. The recent
// ring keeps signed PCM16. No codec, hold or filtering touches the dry lane.
INLINE unsigned pack8(int pcm)
{
    unsigned mag = pcm < 0 ? (unsigned)(-pcm) : (unsigned)pcm;
    unsigned biased = (mag >> 10) + 32;
    unsigned exp = 26u - __builtin_clz(biased);
    if (exp > 7) exp = 7;
    unsigned rounded = (biased + (1u << exp)) >> (exp + 1);
    if (rounded == 32 && exp < 7) { ++exp; rounded = 16; }
    unsigned mant = rounded - 16;
    if (mant > 15) mant = 15;
    return (pcm < 0 ? 128u : 0u) | (exp << 4) | mant;
}

INLINE int unpack8(unsigned code)
{
    unsigned exp = (code >> 4) & 7;
    // Scale the eight exponent bands to the complete 24-bit input range.
    int v = (int)((((code & 15) + 16) << (exp + 1)) - 32) * 1024;
    return code & 128 ? -v : v;
}

INLINE unsigned packed(int l, int r) { return pack8(l) | (pack8(r) << 8); }

INLINE unsigned saved(const Machine *s, unsigned word)
{
    unsigned page = word / PAGE, group = page / 32;
    // Stale page bits only count if their group belongs to this capture.
    return ((s->root >> group) & (s->pages[group] >> (page % 32))) & 1u;
}

// Shared by the two recorder formats and destructive playback.
static __attribute__((noinline)) void preserve(Machine *s, unsigned word)
{
    unsigned page = word / PAGE, group = page / 32, flag = 1u << group;
    if (!(s->root & flag)) {
        s->root |= flag;
        s->pages[group] = 0;
    } else if (s->pages[group] & (1u << (page % 32))) return;
    s->pages[group] |= 1u << (page % 32);
    unsigned first = page * PAGE;
    const int16_t *src = s->live + first;
    for (unsigned i = 0; i < PAGE; ++i) s->frozen[first+i] = src[i];
}

INLINE int load_frozen(const Machine *s, unsigned word)
{
    return (saved(s,word) ? s->frozen : s->live)[word];
}

// The cell average describes baseband audio. For a predominantly alternating
// input use its signed alternating average instead, retaining native polarity
// on reconstruction. Choose independently for each channel.
INLINE unsigned encode_band(const Band *b, unsigned shift, unsigned *high)
{
    int a = __builtin_abs(b->alternating);
    *high = a > __builtin_abs(b->sum) && a > b->magnitude/2;
    return pack8((*high ? b->alternating : b->sum) >> shift);
}

INLINE void write_point(Machine *s, unsigned point, const Band bands[2])
{
    unsigned left_high, right_high;
    unsigned l = encode_band(&bands[0],2,&left_high);
    unsigned r = encode_band(&bands[1],2,&right_high);
    unsigned group = BANK + (point >> 3)*9, bit = point & 7;
    unsigned flags = (uint16_t)s->live[group+8];
    flags = (flags & ~(0x101u << bit)) | ((left_high | (right_high << 8)) << bit);
    // A group of eight pairs plus flags touches at most two pages.
    // Save both ends on entry, including captures midway through a group.
    if (s->active && (!bit || point == (s->anchor >> 2))) {
        preserve(s,group+bit);
        preserve(s,group+8);
    }
    s->live[group+bit] = l | (r << 8);
    s->live[group+8] = flags;
}

INLINE void record(Machine *s, int l, int r)
{
    // Only the destructive sampler uses PCM24/16 history. Preserve the
    // graph input for the independent dry and live paths.
    l = l >= LLFX_FS ? LLFX_FS-1 : l < -LLFX_FS ? -LLFX_FS : l;
    r = r >= LLFX_FS ? LLFX_FS-1 : r < -LLFX_FS ? -LLFX_FS : r;
    unsigned pos=s->pcm_head, m=s->head;
    // Sequential writes only enter a new page at its first pair, except
    // for the capture sample itself, which can fall anywhere in a page.
    if (s->active && (!(pos % (PAGE/2)) || pos == s->pcm_anchor))
        preserve(s,2*pos);
    s->live[2*pos] = l >> 8;
    s->live[2*pos+1] = r >> 8;
    for (unsigned ch=0; ch<2; ++ch) {
        int v = ch ? r : l;
        Band *b = &s->group4[ch];
        b->sum += v;
        b->alternating += (m & 1) ? -v : v;
        b->magnitude += __builtin_abs(v);
    }
    if ((m & 3) == 3) {
        write_point(s,m >> 2,s->group4);
        for (unsigned ch=0; ch<2; ++ch) s->group4[ch] = (Band){0};
    }
    s->pcm_head = pos+1 == NEAR ? 0 : pos+1;
    s->head = m+1 == POINTS*4 ? 0 : m+1;
}

INLINE void set_shape(Machine *s, unsigned shape)
{
    s->shape = shape;
    if (shape) s->shape_gain = 200.f / (shape * (float)(s->length-1));
}

INLINE void repeat(Machine *s, const uint8_t *p, float grid)
{
    unsigned grain=random_grain(s,p);
    float samples=grid ? grid*grain_ticks(grain)/grain_ticks(frame_index(p[FRAME])) : free_period(grain,0);
    s->length = next_length(samples,&s->grain_error);
    set_shape(s,p[SHAPE]);
    // Halve long divisions until the source fits. Envelope and scheduler
    // still run for the complete musical division.
    unsigned fragment = s->length;
    while (fragment > HISTORY) fragment = (fragment+1)/2;
    s->span = 2*fragment;
    s->speed = 2;
    s->phase = s->skipped = s->count = 0;
    if (p[CHAOS] && noise(&s->chaos_rng)*100u < ((unsigned)p[CHAOS] << 16)) {
        unsigned bits = noise(&s->chaos_rng);
        int speed = (bits & 4) ? ((bits & 8) ? 1 : 4) : 2;
        s->speed = (bits & 1) ? -speed : speed;
        s->phase = (bits & 2) ? (unsigned)((noise(&s->chaos_rng) * (1.f/65536.f)) * s->span) :
                   s->speed < 0 ? s->span-2 : 0;
        s->skipped = (bits & 0x70) == 0;
    }
}

INLINE void capture(Machine *s)
{
    s->anchor = s->head;
    s->pcm_anchor = s->pcm_head;
    s->root = 0;
    s->active = 1;
    s->grain_error = .5f;
    s->count = s->length;
}

INLINE int erode(int value, unsigned destroy)
{
    // Requantize and feed the loss back into the snapshot on every pass.
    unsigned mag = value < 0 ? -value : value;
    unsigned loss = ((mag >> 8) * destroy) + (1u << (4 + destroy/10));
    if (loss >= mag) return 0;
    mag = (mag-loss) & ~((1u << (8 + destroy/12))-1);
    return value < 0 ? -(int)mag : (int)mag;
}

INLINE void read_point(const Machine *s, unsigned point, unsigned odd, int v[2])
{
    unsigned group = BANK + (point >> 3)*9, bit = point & 7;
    unsigned pair = (uint16_t)load_frozen(s,group+bit);
    unsigned flags = odd ? (uint16_t)load_frozen(s,group+8) >> bit : 0;
    int l=unpack8(pair & 255), r=unpack8(pair >> 8);
    v[0] = flags & 1 ? -l : l;
    v[1] = flags & 256 ? -r : r;
}

// Reconstruct a native sample from three neighbouring four-frame means.
INLINE int reconstruct(int a, int b, int c, float t)
{
    if (a == b || b == c) return b;
    float second = (a-2*b+c)*.5f, first = (c-a)*.5f;
    float v = (b-(15.f/192.f)*second) + t*(first+t*second);
    return v >= 8388607.f ? 8388607 : v <= -8388608.f ? -8388608 : (int)v;
}

INLINE void playback(Machine *s, const uint8_t *p, int wet[2])
{
    unsigned age = (s->span - s->phase + 1) >> 1;
    int next = (int)s->phase + s->speed;
    int step = (next >> 1) - (int)(s->phase >> 1);
    int l, r;
    if (age <= NEAR) {
        unsigned pos = s->pcm_anchor+NEAR-age;
        if (pos >= NEAR) pos -= NEAR;
        unsigned word = pos*2;
        const int16_t *src = (saved(s,word) ? s->frozen : s->live) + word;
        l = src[0]*256; r = src[1]*256;
        if (p[DESTROY] && (step || s->count+1 == s->length)) {
            preserve(s,word);
            s->frozen[word] = erode(l,p[DESTROY]) >> 8;
            s->frozen[word+1] = erode(r,p[DESTROY]) >> 8;
        }
    } else {
        unsigned pos = s->anchor+POINTS*4-age;
        if (pos >= POINTS*4) pos -= POINTS*4;
        unsigned k = pos >> 2, sub = pos & 3;
        int a[2], b[2], c[2];
        read_point(s,k ? k-1 : POINTS-1,pos&1,a);
        read_point(s,k,pos&1,b);
        read_point(s,k+1 == POINTS ? 0 : k+1,pos&1,c);
        float t = (sub+.5f)*.25f - .5f;
        l = reconstruct(a[0],b[0],c[0],t);
        r = reconstruct(a[1],b[1],c[1],t);
        if (p[DESTROY] && ((unsigned)((int)sub+step) >= 4 || s->count+1 == s->length)) {
            unsigned word = BANK + (k >> 3)*9 + (k & 7);
            unsigned pair = (uint16_t)load_frozen(s,word);
            preserve(s,word);
            s->frozen[word] = packed(erode(unpack8(pair & 255),p[DESTROY]),
                                     erode(unpack8(pair >> 8),p[DESTROY]));
        }
    }
    s->boundary = next < 0 || next >= (int)s->span;
    if (next < 0) next += s->span;
    if (next >= (int)s->span) next -= s->span;
    s->phase = (unsigned)next;
    if (s->skipped) { wet[0] = wet[1] = 0; return; }
    if (p[SHAPE]) {
        unsigned remaining = s->length-1-s->count;
        unsigned edge = remaining < s->count ? remaining : s->count;
        float gain = edge * s->shape_gain;
        if (gain < 1.f) {
            gain *= gain*(3.f-2.f*gain);
            l = (int)(l*gain); r = (int)(r*gain);
        }
    }
    wet[0] = l; wet[1] = r;
}

// Preserve the original 0..100 preset values. The twelve appended steps
// are dB above unity; gain is applied after the dry/wet mix.
INLINE float output_gain(unsigned value)
{
    if (value <= 100) return value*.01f;
    unsigned db=value-100;
    float gain = db & 1 ? 1.12201845f : 1.f;
    if (db & 2) gain *= 1.25892541f;
    if (db & 4) gain *= 1.58489319f;
    if (db & 8) gain *= 2.51188643f;
    return gain;
}

void llfx_process(void *state, const uint8_t *port, int32_t *pcm, unsigned frames)
{
    Machine *s = state;
    const uint8_t *p = llfx_parameter_data(port);
    float grid = grid_frames(port);
    unsigned binding = p[LATCH] ? 1 + p[LATCH]*2 + p[MODE] : 1;
    unsigned foot = LLFX_FOOT_UP;
    uint8_t presses = llfx_foot_presses(port,foot);
    unsigned was_active = s->active;
    unsigned changed = binding != s->binding;
    unsigned rebound = changed && s->binding;
    unsigned events = (uint8_t)(presses-s->presses[foot]);
    if (changed) {
        if (!s->binding) {
            s->density_rng = 0x189ac71du;
            s->chaos_rng = 0xc651ab3bu;
        }
        s->active = s->frame_left = 0;
        s->frame_period = 0.f;
        s->binding = binding;
    }
    unsigned trigger = 0;
    if (p[LATCH]) {
        unsigned on = p[MODE] ? s->active ^ (events & 1u) :
                                llfx_foot_held(port,foot);
        if ((rebound || s->cancel!=port[LLFX_HOLD_CANCEL]) && p[MODE]) on=0;
        trigger = on && (!s->active || events);
        if (!on) s->active = 0;
    } else {
        float frame = grid ? grid : (float)free_period(p[FRAME],1);
        if (frame != s->frame_period) {
            // Keep the elapsed fraction when tempo or Frame changes mid-frame.
            s->frame_error = .5f;
            s->frame_left = s->frame_period ?
                (unsigned)(s->frame_left * (frame/s->frame_period) + .5f) : next_length(frame,&s->frame_error);
            s->frame_period = frame;
        }
    }
    s->cancel=port[LLFX_HOLD_CANCEL];
    s->presses[0] = llfx_foot_presses(port,0);
    s->presses[1] = llfx_foot_presses(port,1);
    if (s->active && s->shape != p[SHAPE]) set_shape(s,p[SHAPE]);
    llfx_levels_set(&s->levels, p[DRY], p[WET]);
    float volume = output_gain(p[VOLUME]);
    unsigned latch_mute = p[LATCH] && p[MODE] && p[MUTE];
    unsigned hold_length = 1 + p[DEGRADE]*p[DEGRADE]/300;
    unsigned crush = (p[DEGRADE]*21 + 99)/100;
    int mask = -(int)(1u << crush);
    for (unsigned i = 0; i < frames; ++i, pcm += 2) {
        if (!p[LATCH]) {
            if (!s->frame_left) {
                s->frame_left = next_length(s->frame_period,&s->frame_error);
                if (p[DENSITY] && noise(&s->density_rng)*100u < ((unsigned)p[DENSITY] << 16))
                    trigger = 1;
                else s->active = 0;
            }
            --s->frame_left;
        }
        unsigned seam = trigger || was_active != s->active || (s->active && s->boundary);
        if (trigger) {
            capture(s);
            trigger = 0;
        }
        int wet[2] = {pcm[0],pcm[1]};
        if (s->active) {
            if (s->count == s->length) { repeat(s,p,grid); seam = 1; }
            playback(s,p,wet);
            ++s->count;
        }
        was_active = s->active;
        // Clicks On (zero in legacy presets) keeps the original hard splice.
        // Smooth only source transitions, before the intentional bitcrusher.
        if (p[CLICKS]) {
            if (seam) {
                unsigned n = s->span/8;
                s->fade_length = s->fade_left = n < 2 ? 2 : n > 48 ? 48 : n;
                s->fade_from[0] = s->last_wet[0];
                s->fade_from[1] = s->last_wet[1];
            }
            if (s->fade_left) {
                float blend = s->fade_left/(float)s->fade_length;
                for (unsigned ch=0; ch<2; ++ch)
                    wet[ch] += (int)((s->fade_from[ch]-wet[ch])*blend);
                --s->fade_left;
            }
        } else s->fade_left = 0;
        s->last_wet[0] = wet[0];
        s->last_wet[1] = wet[1];
        record(s,pcm[0],pcm[1]);
        if (p[DEGRADE]) {
            if (!s->hold || s->hold > hold_length) {
                s->held[0] = wet[0] & mask; s->held[1] = wet[1] & mask;
                s->hold = hold_length;
            }
            --s->hold; wet[0] = s->held[0]; wet[1] = s->held[1];
        } else s->hold = 0;
        llfx_levels_tick(&s->levels);
        float dry = latch_mute && s->active ? 0.f : s->levels.dry;
        for (unsigned ch = 0; ch < 2; ++ch) {
            float out = volume * (dry*pcm[ch] + s->levels.wet*wet[ch]);
            pcm[ch] = llfx_audio_sample(out);
        }
    }
}
