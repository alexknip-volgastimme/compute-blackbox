// SPDX-License-Identifier: GPL-3.0-only
#include "dsp.h"

// One 21.33 ms sweep per turn. Both taps move at the same constant rate
// through a wrap. 12 guard samples cover the outgoing tap's 256 * .02931
// samples of travel. Furthest read: 12 + 1024 + 576 + 7.51 < 2047.
enum { MASK = 2047, FADE = 256, RAMP = 128, MAX_VOICES = 9 };
typedef struct {
    uint32_t phase, step, fade, last;
    float slope, origin, spread;
    float l, r, dl, dr, target_l, target_r;
} Voice;

typedef struct {
    float ring[MASK + 1];
    Voice voice[MAX_VOICES];
    unsigned write, pitch_key, pan_key, count, live, ramp;
    float choir, dry, wet, dry_target, wet_target, dd, dw;
    unsigned mix_key, mix_ramp;
} Unison;
_Static_assert(sizeof(Unison) == 8720, "UNISON manifest");

// Positive half of the grid. The outer pair and the centre are exact.
// For the possible interior fractions reduce to [0.75,1.5) and
// approximate log2 by the odd terms of 2*atanh((x-1)/(x+1))/ln(2).
INLINE float position(unsigned i, unsigned n, unsigned density)
{
    if (i < 2) return 1.f;
    unsigned span = n - 1, num = span - (i & ~1u);
    if (!num) return 0.f;
    float x = (float)num / (float)span;
    if (!density) return x;
    if (density == 50) return x*x;
    if (density == 100) return x*x*x;
    float exponent = 0.f;
    while (x < .75f) { x += x; exponent -= 1.f; }
    float t = (x - 1.f) / (x + 1.f), t2 = t*t;
    float log2x = exponent + 2.88539008f*t*(1.f + t2*(1.f/3 + t2*(1.f/5 + t2/7.f)));
    return exp2_control(log2x * (1.f + .02f*density));
}

// 2^32 represents 1024 samples. Avoid 1-exp(x) cancellation on the
// innermost voices. |x| <= .028882 and the step is always nonnegative.
INLINE uint32_t increment(float cents, int down)
{
    float z = cents * .00057762265047f;
    float x = down ? -z : z;
    return (uint32_t)(int)(.5f + 4194304.f*z*(1.f + x*(.5f + x*(1.f/6 + x/24.f))));
}

INLINE float inv_sqrt(float power)
{
    union { float f; uint32_t u; } seed = {power};
    seed.u = 0x5f375a86u - (seed.u >> 1);
    float y = seed.f;
    y *= 1.5f - .5f*power*y*y;
    return y*(1.5f - .5f*power*y*y);
}

INLINE void configure(Unison *s, const uint8_t *p)
{
    unsigned n = p[1] > MAX_VOICES ? MAX_VOICES : p[1] ? p[1] : 1;
    unsigned pitch = n | (p[0] << 8) | (p[2] << 16);
    unsigned pan = n | (p[3] << 8);
    if (!s->live || s->mix_key != p[5]) {
        float wet = p[5]*.01f, dry = 1.f-wet;
        // Equal power for decorrelated signals. Both endpoints take effect
        // immediately, including bit-exact bypass on a full-range MIDI jump.
        float scale = p[5] && p[5] < 100 ? inv_sqrt(dry*dry + wet*wet) : 1.f;
        s->dry_target = dry*scale;
        s->wet_target = wet*scale;
        s->mix_key = p[5];
        s->mix_ramp = s->live && p[5] && p[5] < 100 ? RAMP : 0;
        if (s->mix_ramp) {
            s->dd = (s->dry_target-s->dry)*(1.f/RAMP);
            s->dw = (s->wet_target-s->wet)*(1.f/RAMP);
        } else {
            s->dry = s->dry_target;
            s->wet = s->wet_target;
        }
    }
    if (pitch == s->pitch_key && pan == s->pan_key) return;
    if (pitch != s->pitch_key) {
        for (unsigned i = 0; i < n; i += 2) {
            float cents = p[0] * position(i, n, p[2]);
            s->voice[i].step = increment(cents, 0);
            if (i+1 < n) s->voice[i+1].step = increment(cents, 1);
        }
        s->pitch_key = pitch;
    }
    if (pan == s->pan_key) return;
    float width = .01f * p[3];
    // +/- width per pair, alternating the high side. Sum the squared
    // coefficients per channel, reserving about 1 dB for multiple voices.
    float gain = n == 1 ? 1.f : .89f*inv_sqrt(n + (n & ~1u)*width*width);
    unsigned old = s->live;
    unsigned live = n > old ? n : old;
    for (unsigned i = 0; i < live; ++i) {
        Voice *v = &s->voice[i];
        // A subsequent width edit must not restart a departing voice.
        if (i >= n) {
            if (i >= s->count) continue;
            v->last = s->write + RAMP - 1;
        }
        if (i >= old) {
            v->phase = 3027951944u + i*2710124363u;
            v->origin = (i & 1) ? 12.f : 1036.f;
            v->slope = (i & 1) ? 1.f/2097152 : -1.f/2097152;
            // Fixed, distinct choir offsets. First pair spans the full range.
            v->spread = i == 0 ? 1.f : i == 1 ? 0.f : (1u + ((i-2u)*5u % 7u))*.125f;
            v->l = v->r = 0.f;
            v->fade = 0;
        }
        float side = (i & ~1u)+1 >= n ? 0.f : ((i ^ (i>>1)) & 1) ? width : -width;
        v->target_l = i < n ? gain*(1.f-side) : 0.f;
        v->target_r = i < n ? gain*(1.f+side) : 0.f;
        if (!old) {
            v->l = v->target_l;
            v->r = v->target_r;
        }
        v->dl = (v->target_l-v->l)*(1.f/RAMP);
        v->dr = (v->target_r-v->r)*(1.f/RAMP);
    }
    s->pan_key = pan;
    s->count = n;
    s->live = live;
    s->ramp = old ? RAMP : 0;
}

INLINE float tap(const float *ring, unsigned pos, float fraction)
{
    float a = ring[pos & MASK];
    return a + fraction*(ring[(pos-1) & MASK]-a);
}

void llfx_process(void *state, const uint8_t *p, int32_t *stereo, unsigned frames)
{
    Unison *s = state;
    float target = 5.76f * p[4];
    if (!s->live) s->choir = target;
    configure(s, p);
    unsigned w = s->write;
    for (unsigned j = 0; j < frames; ++j, stereo += 2, ++w) {
        s->ring[w & MASK] = (float)llfx_mono(stereo);
        float delta = target - s->choir;
        s->choir += delta > .0625f ? .0625f : delta < -.0625f ? -.0625f : delta;
        float l = 0.f, r = 0.f;
        for (unsigned i = 0; i < s->live; ++i) {
            Voice *v = &s->voice[i];
            uint32_t phase = v->phase;
            float delay = (v->origin + s->choir*v->spread) + (int)(phase >> 1)*v->slope;
            int whole = (int)delay;
            unsigned pos = w - whole;
            float fraction = delay - whole;
            float y = tap(s->ring, pos, fraction);
            if (v->fade) {
                // Both directions are exactly half a ring apart.
                float other = tap(s->ring, pos ^ 1024u, fraction);
                float a = v->fade * (1.f/FADE);
                y += (other-y)*(a*a*(3.f-2.f*a));
                --v->fade;
            }
            v->phase = phase + v->step;
            if (v->phase < phase) v->fade = FADE;
            if (s->ramp) {
                // Higher indices retire first or on the same frame.
                if (i >= s->count && w == v->last) {
                    s->live = i;
                    break;
                }
                v->l += v->dl;
                v->r += v->dr;
            }
            l += y*v->l;
            r += y*v->r;
        }
        if (s->ramp && !--s->ramp) {
            s->live = s->count;
            for (unsigned i = 0; i < s->live; ++i) {
                s->voice[i].l = s->voice[i].target_l;
                s->voice[i].r = s->voice[i].target_r;
            }
        }
        if (s->mix_ramp) {
            if (--s->mix_ramp) {
                s->dry += s->dd;
                s->wet += s->dw;
            } else {
                s->dry = s->dry_target;
                s->wet = s->wet_target;
            }
        }
        if (p[5]) {
            stereo[0] = llfx_audio_sample(stereo[0]*s->dry + l*s->wet);
            stereo[1] = llfx_audio_sample(stereo[1]*s->dry + r*s->wet);
        }
    }
    s->write = w;
}
