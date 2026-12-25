// SPDX-License-Identifier: GPL-3.0-or-later
// The shared history and processing budget also cover the original bass voice.
#define PITCH_SEARCH_FRAMES 1600
#include "pitch-grains.h"
#include "pitch-ramp.h"
#include "attack.h"

enum { SHIFT, ATTACK, VOLUME, MIX, DETUNE, MODE,
       SHORT = 512, LONG = 1524, MIN_LAG = 80, MAX_LAG = 1200, SPACING = 160, LEAD = 344 };
_Static_assert(3 + LONG + OFFSET + WINDOW + OFFSET/8 + 20 < RING, "SOLA history");
_Static_assert(3 + MAX_LAG + SPACING + WINDOW + LEAD < RING, "guitar history");

// Accumulate in groups of eight. Each end is independently mirrored, so
// even the separated guitar windows need only the original 64-sample guard.
INLINE void pairs(Grain *g, const float *ring, unsigned back, int stride)
{
    const float *a = correlation_end(ring,RING,g->ref-back);
    const float *b = correlation_end(ring,RING,g->candidate-g->scan-back);
    float dot = g->dot, energy = g->energy;
#ifdef __clang__
#pragma clang loop unroll(full)
#endif
    for (int i=0; i<8; ++i) {
        float x = b[-i*stride];
        dot += a[-i*stride]*x;
        energy += x*x;
    }
    g->dot = dot;
    g->energy = energy;
}

// Same v1 candidate sequence and accumulation order for bass/up. Guitar
// compares two separated windows and spends just eight pairs per frame.
// 141 coarse lags x 2 + at most 15 fine x 4 = 342 frames, below LEAD.
static __attribute__((noinline)) void search(Grain *g, const float *ring, int guitar)
{
    unsigned budget = guitar ? 1 : g->step == 8 ? 3 : 2;
    unsigned coarse = g->step == 8, wide = coarse && guitar;
    while (budget--) {
        if (!g->half) {
            g->dot = 0.f;
            g->energy = 1.e-9f;
        }
        if (wide) pairs(g,ring,g->half*SPACING,8);
        else if (coarse) pairs(g,ring,g->half*32,4);
        else pairs(g,ring,g->half*16,2);
        if (++g->half == (coarse ? 2u : 4u)) {
            // At most a 0.3% score preference for the longer forward
            // jump. A good match still wins over an unrelated recent one.
            float energy = g->energy;
            if (wide) energy *= 1.f - .0000025f*g->scan;
            finish_candidate(g,(Correlation){g->dot,energy});
            g->half = 0;
            if (g->step != 8) break;
        }
    }
}

INLINE void advance(Grain *g, const History *h, unsigned w, float inc, int guitar)
{
    float phase = g->phase, a = wrap1(phase+inc);
    if ((phase < .5f) != (a < .5f)) {
        unsigned next = __builtin_fabsf(phase-a) <= .5f;
        if (guitar) {
            // Only skip audio that has already arrived. If the
            // period doesn't fit yet, continue the live tap exactly. A
            // short recurrence may fit several times. Four doublings
            // suffice in steady state (min fine lag 73, max delay 1462).
            unsigned delay = SHORT/2 + (unsigned)g->offset[!next];
            if (g->pending && !g->step) {
                unsigned jump = g->best;
                for (unsigned k=0; k<4 && jump*2<=delay; ++k) jump *= 2;
                if (jump <= delay) delay -= jump;
            }
            g->offset[next] = delay > OFFSET ? 0.f : (float)delay;
        } else if (g->pending && !g->step) g->offset[next] = g->best;
        g->step = g->pending = 0;
    }
    if (!g->pending && inc != 0.f) {
        float half = a >= .5f ? a-.5f : a;
        float left = inc > 0.f ? .5f-half : half;
        if (left <= (guitar ? (float)LEAD : OFFSET/8+20.f)*__builtin_fabsf(inc)) {
            unsigned next = inc > 0.f ? a < .5f : a >= .5f;
            // For drops estimate a recurrence at the writer. Exclude the
            // zero-lag peak. Bass/up align the incoming head to its partner.
            g->ref = w-3;
            if (!guitar) g->ref -= LONG/2 + (unsigned)g->offset[!next];
            g->candidate = w-3-(inc < 0.f ? LONG : 0);
            g->half = 0;
            g->step = 8;
            g->pending = 1;
            g->best = g->scan = guitar ? MIN_LAG : 0;
            g->limit = guitar ? MAX_LAG : OFFSET;
            g->best_score = -1.e30f;
        }
    }
    if (g->step) search(g,h->ring,guitar);
    g->phase = a;
}

INLINE float read_pair(const Grain *g, const History *h, unsigned w, float width, float gain)
{
    float first = 3.f + g->phase*width + g->offset[0];
    float second = 3.f + wrap1(g->phase+.5f)*width + g->offset[1];
    if (width == SHORT && (gain == 1.f || first == second)) return pitch_read(h,w,first);
    return pitch_read(h,w,first)*gain + pitch_read(h,w,second)*(1.f-gain);
}

typedef struct {
    Filter hp;
    float fast, slow, decay;
    unsigned cooldown;
    uint8_t armed, active;
} Pick;

typedef struct {
    History history;
    Grain grain;
    Ramp ratio, mix, level, attack;
    Pick pick;
    unsigned key, quiet;
    uint8_t starting, settled, blend;
} Transpose;
_Static_assert(sizeof(Transpose)==16812, "manifest state size");

// RAW precedes the gate. Detect the original DI, but extract its high
// band from the admitted input. Even an upstream tail during a closed
// gate must not provide a path for otherwise muted RAW audio.
INLINE float restore(Pick *s, const int32_t *raw, unsigned i, const int32_t *pcm, float input)
{
    s->active = 1;
    int32_t di[2];
    if (raw) {
        di[0] = llfx_raw_input_sample(raw,i,0);
        di[1] = llfx_raw_input_sample(raw,i,1);
        pcm = di;
    }
    if (llfx_attack(pcm,&s->fast,&s->slow,&s->cooldown,&s->armed)) {
        s->armed = 0;
        s->cooldown = LLFX_ATTACK_COOLDOWN;
        s->decay = 1.f;
    }
    // Butterworth HP, 2.2 kHz. A 3 ms fall bounds the burst even if
    // the string keeps getting louder. The envelope difference closes
    // the channel completely on sustain.
    float hi = filter(&s->hp,(Poles){.81561132f,-1.59692944f,.66551583f},input,-2.f);
    float excess = s->fast - 1.25f*s->slow;
    if (s->decay < .001f) return 0.f;
    s->decay *= .99308f;
    if (excess <= 0.f) return 0.f;
    float limit = 2.f*__builtin_fabsf(input);
    hi = hi > limit ? limit : hi < -limit ? -limit : hi;
    return hi*s->decay*(excess/(s->fast+12000.f));
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Transpose *restrict s = state;
    History *h = &s->history;
    unsigned key = 1 + p[SHIFT] + (p[DETUNE]<<8) + (p[VOLUME]<<16);
    unsigned ramp = s->key ? 64 : 0;
    if (key != s->key) {
        int cents = ((int)p[SHIFT]-12)*100 + (int)p[DETUNE]-100;
        ramp_to(&s->ratio,exp2_control(cents*(1.f/1200.f)),ramp);
        ramp_to(&s->level,exp2_control(((int)p[VOLUME]-12)*.166096405f),ramp);
        if (!s->key) {
            s->pick.armed = 1;
            s->quiet = RING;
        }
        s->key = key;
    }
    ramp_to(&s->mix,s->ratio.target == 1.f ? 0.f : p[MIX]*.01f,ramp);
    ramp_to(&s->attack,p[ATTACK]*.01f,ramp);
    Grain *g = &s->grain;
    int guitar = !p[MODE] && s->ratio.target < 1.f;
    unsigned target = guitar ? 64 : 0;
    if (!ramp || !s->mix.value) s->blend = target;
    const int32_t *raw = llfx_raw_input(p);
    float ratio = s->ratio.value, mix = s->mix.value;
    float level = s->level.value, amount = s->attack.value;
    int changing = s->ratio.left | s->mix.left | s->level.left | s->attack.left;
    for (unsigned i=0; i<frames; ++i, pcm+=2) {
        unsigned w = h->write;
        float x = llfx_mono(pcm)*(1.f/LLFX_FS);
        h->ring[w] = x;
        if (w < WINDOW) h->ring[RING+w] = x;
        h->write = (w+1)&MASK;

        if (changing) {
            ratio = tick(&s->ratio);
            mix = tick(&s->mix);
            level = tick(&s->level);
            amount = tick(&s->attack);
        }
        // A short mute is safe only when BOTH reads have passed the
        // previous sustain, and the wet signal has also settled for 1 ms.
        if (__builtin_fabsf(x) < 1.f/8192.f) {
            if (s->quiet < RING) ++s->quiet;
        } else if (s->quiet) {
            if (s->quiet == RING) s->pick.armed = 1;
            int muted = guitar && s->quiet >= 480 && s->settled >= 48 &&
                        s->blend == 64 && __builtin_fabsf(x) >= .001f &&
                        g->phase*SHORT + g->offset[0] + 5.f < s->quiet &&
                        wrap1(g->phase+.5f)*SHORT + g->offset[1] + 5.f < s->quiet;
            if ((muted || s->quiet == RING) && ratio < 1.f && mix > 0.f) {
                s->grain.phase = 0.f;
                s->grain.offset[0] = s->grain.offset[1] = 0.f;
                s->grain.pending = s->grain.step = 0;
                s->starting = 64;
            }
            s->quiet = s->settled = 0;
        }
        // Never resume a frozen burst after dry, unison or ATTACK off.
        if (s->pick.active && (mix == 0.f || amount == 0.f)) {
            s->pick.active = 0;
            s->pick.decay = s->pick.fast = s->pick.slow = 0.f;
            s->pick.hp.z1 = s->pick.hp.z2 = 0.f;
            s->pick.cooldown = s->pick.armed = 0;
        }
        if (mix == 0.f) {
            s->starting = 0;
            s->grain.pending = s->grain.step = 0;
            // Keep the history fresh, preserve both dry channels exactly.
            if (level != 1.f) {
                pcm[0] = pcm24(level*pcm[0]);
                pcm[1] = pcm24(level*pcm[1]);
            }
            continue;
        }
        // Hold phase while crossfading two tap spacings on the same
        // head pair. A reversed edit retraces the fade. No second search.
        float inc = (1.f-ratio)*(guitar ? 1.f/SHORT : 1.f/LONG);
        if (s->blend != target) {
            s->blend += guitar ? 1 : -1;
            g->pending = g->step = 0;
            inc = 0.f;
        }
        // For a downshift the first tap recedes from the writer at
        // 1-ratio. It reaches unity weight exactly at the first normal
        // SOLA splice. On reversal fade to the ordinary pair before wrap.
        if (s->starting && (s->starting < 64 || inc < 0.f)) {
            --s->starting;
            inc = 0.f;
        }
        advance(g,h,w,inc,guitar);
        float gain = 4.f*g->phase*(1.f-g->phase);
        gain *= gain;
        if (s->starting) {
            if (g->phase >= .5f) s->starting = 0;
            else gain += (1.f-gain)*(s->starting*(1.f/64.f));
        }
        float wet = read_pair(g,h,w,guitar ? SHORT : LONG,gain);
        if (s->blend != target) {
            float other = read_pair(g,h,w,guitar ? LONG : SHORT,gain);
            wet += (other-wet)*((guitar ? 64-s->blend : s->blend)*(1.f/64.f));
        }
        if (s->quiet) {
            if (__builtin_fabsf(wet) >= 1.f/8192.f) s->settled = 0;
            else if (s->settled < 48) ++s->settled;
        }
        if (amount > 0.f)
            wet += amount*restore(&s->pick,raw,i,pcm,x);
        if (mix == 1.f) {
            pcm[0] = pcm[1] = pcm24(level*(wet*LLFX_FS));
            continue;
        }
        wet *= mix*LLFX_FS;
        float dry = 1.f-mix;
        int32_t l = pcm[0], r = pcm[1];
        pcm[0] = pcm24(level*(dry*l+wet));
        pcm[1] = l==r ? pcm[0] : pcm24(level*(dry*r+wet));
    }
}
