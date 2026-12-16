// SPDX-License-Identifier: GPL-3.0-or-later
// EttoreBox RBJ peaking / shelving transfer functions at 48 kHz.
#include "../dsp.h"
#include "eq_svf.h"

#if EQ_STUDIO
enum { BANDS = 4, VOLUME = 14 };
#elif EQ_PARAMETRIC
enum { BANDS = 2, VOLUME = 8 };
#elif EQ_GRAPHIC_5
enum { BANDS = 5, VOLUME = 5 };
#elif EQ_GRAPHIC_10
enum { BANDS = 10, VOLUME = 10 };
#else
#error Select an EQ module
#endif

enum { FADE = 256 };
typedef struct {
    float g, a1, a2, band_mix;
#if EQ_STUDIO
    float dry_mix, low_mix;
#endif
    EqHistory left, right;
} Section;
typedef struct {
    Section bank[2];
    unsigned setting;  // Packed Hz, Q in tenths and gain index of the target.
    unsigned current, remaining;
} Band;
typedef struct {
    Band band[BANDS];
#if EQ_GRAPHIC_5 || EQ_GRAPHIC_10
    uint16_t hz[BANDS];  // Fixed graphic centers, initialized once.
#endif
    uint8_t last[VOLUME + 1];
    unsigned initialized, pending, refresh, active, volume_frames;
    float volume, target, step;
} Equalizer;

INLINE void init_centers(Equalizer *s)
{
#if EQ_GRAPHIC_5
    s->hz[0]=80; s->hz[1]=240; s->hz[2]=750; s->hz[3]=2200; s->hz[4]=6600;
#elif EQ_GRAPHIC_10
    s->hz[0]=31; s->hz[1]=63; s->hz[2]=125; s->hz[3]=250; s->hz[4]=500;
    s->hz[5]=1000; s->hz[6]=2000; s->hz[7]=4000; s->hz[8]=8000; s->hz[9]=16000;
#endif
}

INLINE unsigned setting(const Equalizer *s, const uint8_t *p, unsigned i)
{
#if EQ_GRAPHIC_5 || EQ_GRAPHIC_10
    unsigned hz = s->hz[i], gain = p[i], q = 14;
#else
#if EQ_STUDIO
    unsigned offset = i == 0 ? 0 : 4*i-1;
    unsigned q = i == 0 || i == 3 ? 10 : p[offset+3];
#else
    unsigned offset = 4*i, q = p[offset+3];
#endif
    unsigned hz = p[offset] | ((unsigned)p[offset+1] << 8), gain = p[offset+2];
#endif
    return gain == 12 ? 0 : (hz << 16) | (q << 8) | gain;
}

INLINE void configure(Section *b, unsigned value, unsigned i)
{
    b->left.z1 = b->left.z2 = b->right.z1 = b->right.z2 = 0.f;
    // Positive a1 for every active section, zero marks a bypassed leg.
    if (!value) { b->a1 = 0.f; return; }
    float db = (int)(value & 255) - 12;
    float x = (value >> 16) * (3.14159265359f / 48000.f);
    float x2 = x*x;
    // Prewarp tan(pi*f/fs) on [0, 1.31], control rate only.
    float sh = x * (1.f+x2*(-1.f/6+x2*(1.f/120+x2*(-1.f/5040+x2/362880))));
    float ch = 1.f+x2*(-.5f+x2*(1.f/24+x2*(-1.f/720+x2*(1.f/40320-x2/3628800))));
    float g = sh/ch;
    float root = exp2_control(db * .0415241012f);  // 10^(dB/80)
    float a = root*root, k;
#if EQ_STUDIO
    if (i == 0 || i == 3) {
        k = 1.41421356f;
        if (i == 0) {
            g /= root;
            b->dry_mix = 1.f;
            b->band_mix = k*(a-1.f);
            b->low_mix = a*a-1.f;
        } else {
            g *= root;
            b->dry_mix = a*a;
            b->band_mix = k*a*(1.f-a);
            b->low_mix = 1.f-a*a;
        }
    } else
#endif
    {
        k = 10.f / (((value >> 8) & 255)*a);
        b->band_mix = k*(a*a-1.f);
#if EQ_STUDIO
        b->dry_mix = 1.f;
        b->low_mix = 0.f;
#endif
    }
    b->g = g;
    b->a1 = 1.f/(1.f+g*(g+k));
    b->a2 = g*b->a1;
}

INLINE float tick(const Section *b, EqHistory *z, float x)
{
    float low, band = eq_integrate(z, x, b->g, b->a1, b->a2, &low);
#if EQ_STUDIO
    return b->dry_mix*x + b->band_mix*band + b->low_mix*low;
#else
    return x + b->band_mix*band;
#endif
}

// Reuse the caller's in-place stereo words for float between sections.
// Explicit bit copies allow either representation without type aliasing.
INLINE float read_float(const int32_t *word)
{
    float x;
    __builtin_memcpy(&x, word, sizeof x);
    return x;
}
INLINE void write_float(int32_t *word, float x) { __builtin_memcpy(word, &x, sizeof x); }

INLINE int shared_history(const Section *b)
{
    return b->left.z1 == b->right.z1 && b->left.z2 == b->right.z2;
}

INLINE int process_band(Band *b, int32_t *pcm, unsigned frames, int mono)
{
    Section *old = &b->bank[b->current], *next = &b->bank[b->current ^ 1];
    mono = mono && shared_history(old) && (!b->remaining || shared_history(next));
    if (!b->remaining) {
        EqHistory l = old->left, r = old->right;
        if (mono) {
            for (unsigned j = 0; j < frames; ++j, pcm += 2) {
                write_float(pcm, tick(old, &l, read_float(pcm)));
                pcm[1] = pcm[0];
            }
            old->right = l;
        } else {
            for (unsigned j = 0; j < frames; ++j, pcm += 2) {
                write_float(pcm, tick(old, &l, read_float(pcm)));
                write_float(pcm+1, tick(old, &r, read_float(pcm+1)));
            }
            old->right = r;
        }
        old->left = l;
        return mono;
    }
    for (unsigned j = 0; j < frames; ++j, pcm += 2) {
        float mix = b->remaining * (1.f/FADE);
        for (unsigned ch = 0; ch < (mono ? 1u : 2u); ++ch) {
            float x = read_float(pcm+ch);
            float y = next->a1 ? tick(next, ch ? &next->right : &next->left, x) : x;
            if (b->remaining) {
                float prev = old->a1 ? tick(old, ch ? &old->right : &old->left, x) : x;
                y += (prev-y)*mix;
            }
            write_float(pcm+ch, y);
        }
        if (mono) pcm[1] = pcm[0];
        if (b->remaining) --b->remaining;
    }
    if (mono) {
        old->right = old->left;
        next->right = next->left;
    }
    if (!b->remaining) b->current ^= 1;
    return mono;
}

INLINE unsigned controls_changed(const Equalizer *s, const uint8_t *p)
{
    for (unsigned i = 0; i < sizeof s->last; ++i)
        if (s->last[i] != p[i]) return 1;
    return 0;
}

INLINE void advance_volume(Equalizer *s)
{
    if (s->volume_frames) {
        s->volume += s->step;
        if (!--s->volume_frames) s->volume = s->target;
    }
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Equalizer *s = state;
    unsigned first = !s->initialized;
    if (first) init_centers(s);
    if (first || s->refresh || controls_changed(s, p)) {
        s->refresh = s->pending = 0;
        for (unsigned i = 0; i < BANDS; ++i) {
            Band *b = s->band + i;
            unsigned value = setting(s, p, i);
            if (value == b->setting) continue;
            // Coalesce knob/MIDI edits during a fade. Both filters keep their
            // histories until the old leg reaches zero.
            if (b->remaining) { s->pending |= 1u << i; continue; }
            b->setting = value;
            unsigned target_bank = first ? b->current : b->current ^ 1;
            configure(&b->bank[target_bank], value, i);
            if (!first) b->remaining = FADE;
            s->active |= 1u << i;
        }
        if (first || s->last[VOLUME] != p[VOLUME]) {
            s->target = exp2_control(((int)p[VOLUME]-12) * .166096405f);
            if (first) s->volume = s->target;
            s->step = (s->target-s->volume) * (1.f/FADE);
            s->volume_frames = first ? 0 : FADE;
        }
        for (unsigned i = 0; i < sizeof s->last; ++i) s->last[i] = p[i];
        s->initialized = 1;
    }
    if (!s->active && !s->volume_frames && s->volume == 1.f) return;
    if (s->active) {
        int mono = 1;
        for (unsigned j = 0; j < 2*frames; j+=2) {
            mono &= pcm[j]==pcm[j+1];
            write_float(pcm+j, (float)pcm[j]);
            write_float(pcm+j+1, (float)pcm[j+1]);
        }
        for (unsigned i = 0, mask = s->active; mask; ++i, mask >>= 1) {
            if (!(mask & 1)) continue;
            Band *b = s->band + i;
            mono = process_band(b, pcm, frames, mono);
            if (!b->remaining) {
                unsigned bit = 1u << i;
                if (s->pending & bit) s->refresh = 1;
                if (!b->setting) s->active &= ~bit;
            }
        }
        // Even if the last band just finished bypassing, this block is float.
        for (unsigned j = 0; j < frames; ++j, pcm += 2) {
            pcm[0] = pcm24(read_float(pcm) * s->volume);
            pcm[1] = pcm24(read_float(pcm+1) * s->volume);
            advance_volume(s);
        }
    } else {
        for (unsigned j = 0; j < frames; ++j, pcm += 2) {
            pcm[0] = pcm24((float)pcm[0] * s->volume);
            pcm[1] = pcm24((float)pcm[1] * s->volume);
            advance_volume(s);
        }
    }
}
