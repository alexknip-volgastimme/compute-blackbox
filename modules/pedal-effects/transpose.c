// SPDX-License-Identifier: GPL-3.0-or-later
// Cover one low B period. An even width keeps the half-grain
// correlation anchors integral. The original 4K ring still covers
// the oldest candidate, window and search while the writer advances.
#define PITCH_SEARCH_FRAMES 1600
#include "pitch-grains.h"
#include "pitch-ramp.h"
#include "attack.h"

enum { SHIFT, ATTACK, VOLUME, MIX, DETUNE, WIDTH = 1524 };
_Static_assert(3 + WIDTH + OFFSET + WINDOW + OFFSET/8 + 20 < RING, "SOLA history");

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
    unsigned key, quiet, starting;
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
    Transpose *s = state;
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
    const int32_t *raw = llfx_raw_input(p);
    for (unsigned i=0; i<frames; ++i, pcm+=2) {
        unsigned w = h->write;
        float x = llfx_mono(pcm)*(1.f/LLFX_FS);
        h->ring[w] = x;
        if (w < WINDOW) h->ring[RING+w] = x;
        h->write = (w+1)&MASK;

        float ratio = tick(&s->ratio), mix = tick(&s->mix);
        float level = tick(&s->level), amount = tick(&s->attack);
        // Require an entire ring below -78 dBFS. Reset only on leaving
        // silence, never on a pick event or a control change.
        if (__builtin_fabsf(x) < 1.f/8192.f) {
            if (s->quiet < RING) ++s->quiet;
        } else if (s->quiet) {
            if (s->quiet == RING) s->pick.armed = 1;
            if (s->quiet == RING && ratio < 1.f && mix > 0.f) {
                s->grain.phase = 0.f;
                s->grain.offset[0] = s->grain.offset[1] = 0.f;
                s->grain.pending = s->grain.step = 0;
                s->starting = 64;
            }
            s->quiet = 0;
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
        float inc = (1.f-ratio)*(1.f/WIDTH);
        // For a downshift the first tap recedes from the writer at
        // 1-ratio. It reaches unity weight exactly at the first normal
        // SOLA splice. On reversal fade to the ordinary pair before wrap.
        if (s->starting && (s->starting < 64 || inc < 0.f)) {
            --s->starting;
            inc = 0.f;
        }
        PitchHeads heads = pitch_heads(&s->grain,h,w,WIDTH,inc);
        if (s->starting) {
            if (s->grain.phase >= .5f) s->starting = 0;
            else heads.gain += (1.f-heads.gain)*(s->starting*(1.f/64.f));
        }
        float wet = pitch_read(h,w,heads.first)*heads.gain +
                    pitch_read(h,w,heads.second)*(1.f-heads.gain);
        if (amount > 0.f)
            wet += amount*restore(&s->pick,raw,i,pcm,x);
        wet *= mix*LLFX_FS;
        float dry = 1.f-mix;
        int32_t l = pcm[0], r = pcm[1];
        pcm[0] = pcm24(level*(dry*l+wet));
        pcm[1] = l==r ? pcm[0] : pcm24(level*(dry*r+wet));
    }
}
