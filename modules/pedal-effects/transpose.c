// SPDX-License-Identifier: GPL-3.0-or-later
// The shared history and processing budget also cover the original bass voice.
#define PITCH_SEARCH_FRAMES 1600
#include "pitch-grains.h"
#include "pitch-ramp.h"
#include "attack.h"

enum { SHIFT, ATTACK, VOLUME, MIX, DETUNE, MODE,
       LONG = 1524, TAP_LIMIT = 2048, MIN_LAG = 224, MAX_LAG = OFFSET,
       SPACING = 160, STRIDE = 12, FIRST_SCAN = 160, REFRESH = 112,
       LEAD = 4*((MAX_LAG-MIN_LAG)/STRIDE+2) + 4*15 + 1 };
_Static_assert(3 + LONG + TAP_LIMIT + WINDOW + OFFSET/8 + 20 < RING, "SOLA history");
_Static_assert(3 + MAX_LAG + 3*SPACING + WINDOW + LEAD < RING, "guitar history");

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

// Keep the BASS/up search order. GUITAR uses four separated windows:
// one reference, 115 coarse lags and 15 fine lags, four frames each.
// Eight pairs per frame plus one slope estimate on completion.
static __attribute__((noinline)) void search(Grain *g, const float *ring, int guitar)
{
    unsigned coarse = g->step != 1;
    unsigned budget = guitar ? 1 : coarse ? 3 : 2;
    while (budget--) {
        if (!g->half) {
            g->dot = 0.f;
            g->energy = 1.e-9f;
        }
        if (guitar) pairs(g,ring,g->half*SPACING,8);
        else if (coarse) pairs(g,ring,g->half*32,4);
        else pairs(g,ring,g->half*16,2);
        if (++g->half < (coarse && !guitar ? 2u : 4u)) continue;
        g->half = 0;
        float energy = g->energy;
        if (guitar && coarse) {
            // Use lag zero only for reference energy. No fade runs
            // during a search, so its increment can hold the threshold.
            if (!g->scan) {
                g->inc = .9f*energy;
                g->best = g->scan = MIN_LAG;
                break;
            }
            energy *= 1.f - .0000025f*g->scan;
            int weak = g->dot*g->dot < g->inc*energy;
            // Accept long recurrences for low fifths. Discount weak ones
            // and very short accidental matches on dense chords.
            if (g->scan > 1200) energy *= weak ? 16.f : 1.04f;
            else if (weak && g->scan < 480) energy *= 1.25f;
        }
        finish_candidate(g,(Correlation){g->dot,energy});
        if (g->step != 8) break;
    }
}

// Correct the integer lag using the local slope of the older patch.
// Each index is relative to the newer neighbour, so neither end needs
// more than the existing 64-frame mirror. Limit the correction on attacks.
INLINE float fractional_lag(const Grain *g, const float *ring)
{
    const float *a = correlation_end(ring,RING,g->ref);
    const float *b = correlation_end(ring,RING,g->ref-g->best+1);
    float dot = 0.f, energy = 1.e-10f;
    for (int i=0; i<8; ++i) {
        float slope = b[-8*i-2]-b[-8*i];
        energy += slope*slope;
        dot += (a[-8*i]-b[-8*i-1])*slope;
    }
    float f = 2.f*dot/energy;
    return g->best + (f>1.f ? 1.f : f<-1.f ? -1.f : f);
}

// GUITAR uses actual delays in offset[], with no phase-dependent base
// latency. At phase .5 only tap 0 is audible. Start a fade as soon as
// the measured skip (width) fits, independent of any fixed hop grid.
INLINE void drop(Grain *g, const History *h, unsigned w, float speed)
{
    float delay = g->offset[0]+speed;
    if (g->phase < .5f) {
        // A deeper interval can increase drift during an existing fade.
        // Keep both delays valid even if MODE is then switched to LONG.
        if (delay > TAP_LIMIT) delay = TAP_LIMIT;
        float old = g->offset[1]+speed;
        g->offset[1] = old < TAP_LIMIT ? old : TAP_LIMIT;
        g->phase += g->inc;
        if (g->phase >= .5f) g->phase = .5f;
    } else {
        // pending is the next search threshold in frames of accumulated
        // delay. Keep a completed skip available during a refresh.
        if (!g->step && delay + speed*LEAD >= g->pending) {
            g->ref = g->candidate = w-3;
            g->half = 0;
            g->step = STRIDE;
            g->best = g->scan = 0;
            g->limit = MAX_LAG;
            g->best_score = -1.e30f;
        }
        if (g->step) {
            search(g,h->ring,1);
            if (!g->step) {
                g->width = fractional_lag(g,h->ring);
                g->pending = (unsigned)delay + REFRESH;
            }
        }
        // Even if repeated edits cancel every scan, do not let an old
        // tap run out of history. Fade to the writer in that case.
        if (delay > MAX_LAG+8) g->width = delay;
        if (g->width > 0.f && delay >= g->width) {
            float jump = g->width;
            for (int k=0; k<3 && jump*2<=delay; ++k) jump *= 2;
            g->offset[1] = delay;
            delay -= jump;
            g->phase = 0.f;
            // Longer jumps get more overlap. The floor bounds the fade
            // even while tuning just a few cents below unison.
            g->inc = (speed+.08f) / (192.f + .16f*jump);
            g->width = 0.f;
            g->step = 0;
            g->pending = FIRST_SCAN;
        }
    }
    g->offset[0] = delay;
}

INLINE void advance(Grain *g, const History *h, unsigned w, float inc)
{
    float phase = g->phase, a = wrap1(phase+inc);
    if ((phase < .5f) != (a < .5f)) {
        unsigned next = __builtin_fabsf(phase-a) <= .5f;
        if (g->pending && !g->step) g->offset[next] = g->best;
        g->step = g->pending = 0;
    }
    if (!g->pending && inc != 0.f) {
        float half = a >= .5f ? a-.5f : a;
        float left = inc > 0.f ? .5f-half : half;
        if (left <= (OFFSET/8+20.f)*__builtin_fabsf(inc)) {
            unsigned next = inc > 0.f ? a < .5f : a >= .5f;
            g->ref = w-3-LONG/2-(unsigned)g->offset[!next];
            g->candidate = w-3-(inc < 0.f ? LONG : 0);
            g->half = 0;
            g->step = 8;
            g->pending = 1;
            g->best = g->scan = 0;
            g->limit = OFFSET;
            g->best_score = -1.e30f;
        }
    }
    if (g->step) search(g,h->ring,0);
    g->phase = a;
}

INLINE float read_pair(const Grain *g, const History *h, unsigned w, float width, float gain)
{
    float first = 3.f + g->phase*width + g->offset[0];
    float second = 3.f + wrap1(g->phase+.5f)*width + g->offset[1];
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
    if (!ramp || !s->mix.value) {
        s->blend = target;
        if (guitar) g->phase = .5f;
    }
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
        // A short mute is safe only when all audible reads have passed the
        // previous sustain, and the wet signal has also settled for 1 ms.
        if (__builtin_fabsf(x) < 1.f/8192.f) {
            if (s->quiet < RING) ++s->quiet;
        } else if (s->quiet) {
            if (s->quiet == RING) s->pick.armed = 1;
            int muted = guitar && s->quiet >= 480 && s->settled >= 48 &&
                        s->blend == 64 && __builtin_fabsf(x) >= .001f &&
                        g->offset[0] + 5.f < s->quiet &&
                        (g->phase == .5f || g->offset[1] + 5.f < s->quiet);
            if ((muted || s->quiet == RING) && ratio < 1.f && mix > 0.f) {
                g->phase = guitar ? .5f : 0.f;
                g->width = 0.f;
                g->offset[0] = g->offset[1] = 0.f;
                g->step = 0;
                g->pending = guitar ? FIRST_SCAN : 0;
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
            g->pending = g->step = 0;
            g->width = 0.f;
            // Keep the history fresh, preserve both dry channels exactly.
            if (level != 1.f) {
                pcm[0] = pcm24(level*pcm[0]);
                pcm[1] = pcm24(level*pcm[1]);
            }
            continue;
        }
        // Hold phase while crossfading two tap spacings on the same
        // head pair. A reversed edit retraces the fade. No second search.
        float inc = (1.f-ratio)*(1.f/LONG);
        if (s->blend != target) {
            s->blend += guitar ? 1 : -1;
            g->pending = g->step = 0;
            g->width = 0.f;
            g->inc = 1.f/128.f;
            inc = 0.f;
        }
        // BASS starts on a single tap until the first regular overlap.
        // Fade back to the pair before reversing its direction.
        if (s->starting && (s->starting < 64 || inc < 0.f)) {
            --s->starting;
            inc = 0.f;
        }
        float wet;
        if (guitar && s->blend == target) {
            // Folding a held LONG phase preserves the quartic gain.
            if (g->phase > .5f) g->phase = 1.f-g->phase;
            drop(g,h,w,ratio < 1.f ? 1.f-ratio : 0.f);
            if (s->starting && (g->phase < .5f || g->offset[0] >= FIRST_SCAN))
                s->starting = 0;
            wet = pitch_read(h,w,3.f+g->offset[0]);
            if (g->phase < .5f) {
                float gain = 4.f*g->phase*(1.f-g->phase);
                gain *= gain;
                wet = wet*gain + pitch_read(h,w,3.f+g->offset[1])*(1.f-gain);
            }
        } else {
            advance(g,h,w,inc);
            float gain = 4.f*g->phase*(1.f-g->phase);
            gain *= gain;
            if (s->starting) {
                if (g->phase >= .5f) s->starting = 0;
                else gain += (1.f-gain)*(s->starting*(1.f/64.f));
            }
            wet = read_pair(g,h,w,LONG,gain);
            if (s->blend) {
                float other = read_pair(g,h,w,0.f,gain);
                wet += (other-wet)*(s->blend*(1.f/64.f));
            }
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
