// SPDX-License-Identifier: GPL-3.0-or-later
#include "dsp.h"

enum { LOW, MID, HIGH, BANDS };
enum { TICK = 8, PICK_HOLD = 12, MUTE_HOLD = 16, MUTED_RAW = 17, LOW_HOLD = 120, MID_HOLD = 108, HIGH_HOLD = 54 };
enum { MUTED, PASS, MIX };

typedef struct {
    float low, upper;
} Crossover;

typedef struct {
    float gain, target, step, phase, release, peak, open, sustain;
    unsigned hold;
} Band;

typedef struct {
    Band band[BANDS];
    Crossover raw, audio;
    unsigned controls, tick, separate, wide, mode, mute;
    float reference, loud, mute_floor;
} Multigate;
_Static_assert(sizeof(Multigate) == 160, "MULTIGATE private state");

INLINE void split(Crossover *s, float x)
{
    // One-pole low-passes at 200 and 1600 Hz (-3 dB at 48 kHz).
    s->low += .025838759f*(x-s->low);
    s->upper += .188343523f*(x-s->upper);
}

INLINE void configure(Multigate *g, const uint8_t *p)
{
    unsigned controls = 1u+p[0]+((unsigned)p[1]<<8);
    if (controls == g->controls) return;
    g->controls = controls;
    float sens = p[0] > 100 ? 100 : p[0];
    float db = sens < 25 ? -80.f+.9f*sens : sens <= 75 ? -70.f+.5f*sens : -85.f+.7f*sens;
    float level = LLFX_FS*exp2_control(db*.166096405f);
    g->reference = level;
    g->mute_floor = .28f*level;
    g->band[LOW].open = .9f*level;
    g->band[MID].open = .72f*level;
    g->band[HIGH].open = .44f*level;
    for (unsigned i=0; i<BANDS; ++i) g->band[i].sustain = g->band[i].open*.56f;

    float decay = p[1] > 100 ? 100 : p[1];
    // Stretch short fades most and keep the three tails closer together.
    float step = (1.f/6)/(1.5f+decay*(.45f+decay*(.0013f+.000102f*decay)));
    g->band[LOW].release = step*(1.f/.81f);
    g->band[MID].release = step;
    g->band[HIGH].release = step*(1.f/.68f);
}

INLINE void set_target(Band *b, float gain)
{
    b->target = gain;
    b->step = (gain-b->gain)*(1.f/TICK);
}

// Carry the attack slope across detector boundaries. Ease into unity
// over the last tick if the pick arrived partway through a window.
INLINE void rise(Band *b, unsigned frames)
{
    b->phase = 1.f;
    if (b->step <= 0.f) b->step = (1.f-b->gain)*(1.f/(2*TICK));
    b->target = b->gain + frames*b->step;
    if (b->target >= 1.f) set_target(b,1.f);
}

INLINE void mode(Multigate *g)
{
    Band *b = g->band;
    if (b[LOW].gain == b[LOW].target && b[MID].gain == b[MID].target &&
        b[HIGH].gain == b[HIGH].target && b[LOW].gain == b[MID].gain &&
        b[MID].gain == b[HIGH].gain) {
        g->mode = b[LOW].gain == 0.f ? MUTED : b[LOW].gain == 1.f ? PASS : MIX;
    } else g->mode = MIX;
}

INLINE void pick(Band *b)
{
    if (b->hold < PICK_HOLD) b->hold = PICK_HOLD;
}

INLINE void envelope(Multigate *g)
{
    Band *b = g->band;
    unsigned strong = (b[LOW].peak > 2.f*b[LOW].open) |
                      ((b[MID].peak > 2.f*b[MID].open)<<1) |
                      ((b[HIGH].peak > 2.f*b[HIGH].open)<<2);
    unsigned live_raw = g->loud >= g->mute_floor;
    unsigned attack = live_raw && !g->wide && (strong & (strong-1));

    // A fall from above the opening reference to below the floor in
    // adjacent ticks can shorten all holds. Cancel on any rebound.
    unsigned mute = 0;
    if (live_raw) {
        g->mute = g->loud > g->reference ? MUTE_HOLD : 0;
    } else if (g->mute == MUTED_RAW || (g->mute && !--g->mute)) {
        // Block reopens from the filter's residual signal after a hard stop.
        g->mute = MUTED_RAW;
        mute = 1;
    }
    if (attack) g->wide = 1;
    g->loud = 0.f;
    unsigned active = 0;
    for (unsigned i=0; i<BANDS; ++i) {
        b[i].gain = b[i].target;
        unsigned hold = i == LOW ? LOW_HOLD : i == MID ? MID_HOLD : HIGH_HOLD;
        if (live_raw && b[i].peak >= (b[i].hold ? b[i].sustain : b[i].open)) b[i].hold = hold;
        else if (b[i].hold) --b[i].hold;
        if (mute) b[i].hold = 0;
        if (attack) pick(&b[i]);
        b[i].peak = 0.f;
        if (b[i].hold) {
            rise(&b[i],TICK);
            active = 1;
        } else {
            b[i].phase -= b[i].release;
            if (b[i].phase < 0.f) b[i].phase = 0.f;
            // Zero slope at both ends. Approach silence gently as 2t² − t⁴.
            float t2 = b[i].phase*b[i].phase;
            set_target(&b[i],t2*(2.f-t2));
        }
    }
    if (!active) g->wide = 0;
    mode(g);
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Multigate *g = state;
    if (p[LLFX_RESET]) {
        g->raw.low = g->raw.upper = 0.f;
        g->controls = g->tick = g->separate = g->wide = g->mode = g->mute = 0;
        g->loud = 0.f;
        for (unsigned j=0; j<BANDS; ++j) {
            Band *b = &g->band[j];
            b->gain = b->target = b->step = b->phase = b->peak = 0.f;
            b->hold = 0;
        }
    }
    const int32_t *raw = llfx_raw_input(p);
    if (!raw) {
        for (unsigned i=0; i<frames; ++i, pcm+=2) pcm[0] = pcm[1] = 0;
        return;
    }
    configure(g,p);
    Band *b = g->band;
    for (unsigned i=0; i<frames; ++i, pcm+=2) {
        int32_t x = llfx_mono(pcm);
        int32_t di = (llfx_raw_input_sample(raw,i,0) + llfx_raw_input_sample(raw,i,1)) >> 1;
        if (!g->separate && x != di) {
            g->audio = g->raw;
            g->separate = 1;
        }
        split(&g->raw,(float)di);
        Crossover *audio = &g->raw;
        if (g->separate) {
            split(&g->audio,(float)x);
            audio = &g->audio;
        }
        float low = __builtin_fabsf(g->raw.low);
        float mid = __builtin_fabsf(g->raw.upper-g->raw.low);
        float high = __builtin_fabsf(di-g->raw.upper);
        float signal = __builtin_fabsf((float)di);
        if (low > b[LOW].peak) b[LOW].peak = low;
        if (mid > b[MID].peak) b[MID].peak = mid;
        if (high > b[HIGH].peak) b[HIGH].peak = high;
        if (signal > g->loud) g->loud = signal;
        // Preserve the leading edge of a confident pick. Use the same
        // RAW split as the envelope, with a higher threshold than sustain.
        if (!g->wide && signal > 3.f*g->reference && high > 3.f*b[HIGH].open) {
            g->wide = 1;
            for (unsigned j=0; j<BANDS; ++j) {
                pick(&b[j]);
                // Leave a rising band on its existing ramp through this tick.
                if (b[j].step <= 0.f) rise(&b[j],TICK-g->tick);
            }
            mode(g);
        }

        int32_t y = 0;
        if (g->mode == PASS) y = x;
        else if (g->mode == MIX) {
            b[LOW].gain += b[LOW].step;
            b[MID].gain += b[MID].step;
            b[HIGH].gain += b[HIGH].step;
            y = llfx_audio_sample(x*b[HIGH].gain +
                audio->low*(b[LOW].gain-b[MID].gain) +
                audio->upper*(b[MID].gain-b[HIGH].gain));
        }
        pcm[0] = pcm[1] = y;
        if (++g->tick == TICK) {
            g->tick = 0;
            envelope(g);
        }
    }
}
