// SPDX-License-Identifier: GPL-3.0-only
// Edge timing and bitstream correlation adapted from MIDIMASCHINE / Cycfi Q
// (Joel de Guzman, MIT). See OCTAVER.md and OCTAVER-LICENSE.txt.
#include "dsp.h"

enum { RING = 512, EDGES = 16 };
typedef struct { unsigned time; float fraction; } Crossing;
typedef struct {
    float wave[RING];
    uint32_t bits[RING/32];
    Crossing edge[EDGES];
    unsigned time, valid, next, count, high, scan, anchor, cursor, limit;
    float dc, low, middle, highcut, filtered, previous, peak, best, error;
    float period, pending;
    unsigned confirmations, age;
} Tracker;

typedef struct {
    Tracker track;
    float gain[6], target[6], delta[6];
    uint8_t last[8];
    unsigned initialized, ramp;
    float phase, step, envelope, amplitude, sub1, sub2, upper, wet;
    unsigned hold;
} Octaver;
_Static_assert(sizeof(Octaver) == 2452, "state_bytes");

INLINE float magnitude(float x) { return __builtin_fabsf(x); }

INLINE unsigned population(uint32_t x)
{
    x -= (x >> 1) & 0x55555555u;
    x = (x & 0x33333333u) + ((x >> 2) & 0x33333333u);
    x = (x + (x >> 4)) & 0x0f0f0f0fu;
    return (x * 0x01010101u) >> 24;
}

INLINE uint32_t signs(const Tracker *d, unsigned start)
{
    unsigned word = (start & (RING-1)) >> 5, shift = start & 31;
    uint32_t bits = d->bits[word] >> shift;
    if (shift) bits |= d->bits[(word+1) & (RING/32-1)] << (32-shift);
    return bits;
}

// Evaluate only crossing-to-crossing lags. Reject unrelated sign streams
// before evaluating a fractional, level-normalized difference as in polyharm/YIN.
INLINE float match(const Tracker *d, float period, unsigned width)
{
    unsigned lag = (unsigned)(period + .5f);
    unsigned end = d->scan + 1;
    unsigned mis = 0;
    for (unsigned offset = 32; offset <= width; offset += 32)
        mis += population(signs(d, end-offset) ^ signs(d, end-offset-lag));
    float bit_error = (float)mis / width - .8f/period;
    if (bit_error > .28f) return 1.f;
    if (bit_error < 0.f) bit_error = 0.f;

    unsigned whole = (unsigned)period;
    float blend = period - whole;
    float aa = 0.f, bb = 0.f, ab = 0.f;
    for (unsigned i = 0; i < 16; ++i) {
        unsigned t = end - 1 - ((i*width) >> 4);
        float a = d->wave[t & (RING-1)];
        float b = d->wave[(t-whole) & (RING-1)];
        b += blend * (d->wave[(t-whole-1) & (RING-1)] - b);
        aa += a*a;
        bb += b*b;
        ab += a*b;
    }
    if (ab <= 0.f || aa < 1.e-8f || bb < .10f*aa || aa < .08f*bb) return 1.f;
    return 1.f - ab*ab/(aa*bb) + .35f*(aa-bb)*(aa-bb)/((aa+bb)*(aa+bb)) + .4f*bit_error;
}

INLINE void accept(Tracker *d, unsigned bass)
{
    if (!d->best || (!d->period && d->peak < .002f)) {
        d->confirmations = 0;
        return;
    }
    float period = d->best;
    if (d->period && magnitude(period-d->period) < .14f*d->period) {
        if (d->error > .23f) return;
        d->period += .6f*(period-d->period);
    } else {
        // Allow some residual string energy on a new bass note. Keep the
        // tighter gate below 36 Hz where double periods can mimic low B/A.
        float max_error = bass && period <= 165.f ? .125f : .07f;
        if (d->error > max_error) {
            d->confirmations = 0;
            return;
        }
        if (magnitude(period-d->pending) > .055f*period) d->confirmations = 0;
        d->pending = period;
        // A multiple of the current period often fits a decaying string.
        // Confirm large downward jumps over several 2.5 ms hops.
        unsigned needed = !d->period ? 2 : (period > 1.8f*d->period ? 6 : 3);
        if (++d->confirmations < needed) return;
        d->period = period;
    }
    d->confirmations = 0;
    d->age = 0;
}

// One candidate per tick, including during attacks. Time differences use
// unsigned subtraction so the running clock can wrap during a performance.
INLINE void track(Tracker *d, float input, unsigned bass)
{
    float cutoff = bass ? .32f : .52f;
    d->dc += (bass ? .008f : .010f) * (input-d->dc);
    d->low += cutoff * (input-d->dc-d->low);
    float value = d->low;
    if (!bass) {
        d->middle += cutoff * (value-d->middle);
        d->highcut += cutoff * (d->middle-d->highcut);
        value = d->highcut;
    }
    d->filtered += cutoff * (value-d->filtered);
    float x = d->filtered;
    d->peak *= .995f;
    if (magnitude(x) > d->peak) d->peak = magnitude(x);
    float hyst = .055f*d->peak + .00006f;
    unsigned t = ++d->time;
    if (d->valid < RING) ++d->valid;
    if (!d->high && x > hyst) {
        float rise = x-d->previous;
        float frac = rise > x-hyst ? (x-hyst)/rise : 1.f;
        d->edge[d->next] = (Crossing){t, frac};
        d->next = (d->next+1) & (EDGES-1);
        if (d->count < EDGES) ++d->count;
        d->high = 1;
    } else if (x < -hyst) d->high = 0;
    d->previous = x;
    unsigned at = t & (RING-1);
    d->wave[at] = x;
    uint32_t mask = 1u << (at & 31);
    if (d->high) d->bits[at>>5] |= mask;
    else d->bits[at>>5] &= ~mask;

    // Extend the 30 ms GUITAR hold only for the new low-string range.
    unsigned hold = bass ? 420u : (d->period > 220.f ? 504u : 360u);
    if (d->period && ++d->age > hold) d->period = 0.f;
    if (!d->cursor && d->count >= 2 && t-d->scan >= (bass ? 15u : 30u)) {
        d->scan = t;
        d->anchor = (d->next-1) & (EDGES-1);
        d->limit = d->count > 9 ? 8 : d->count-1;
        d->cursor = 1;
        d->best = 0.f;
        d->error = 1.f;
    }
    if (!d->cursor) return;
    Crossing head = d->edge[d->anchor];
    Crossing old = d->edge[(d->anchor-d->cursor) & (EDGES-1)];
    float period = (float)(head.time-old.time) + old.fraction - head.fraction;
    // Leave tuning margin below A0 at 6 kHz and E1 at 12 kHz.
    if (period > (bass ? 228.f : 312.f)) d->cursor = d->limit;
    else if (period >= (bass ? 7.f : 7.2f) && d->scan-head.time < period+8.f) {
        // On low strings use part of the second cycle for acquisition.
        // Keep room for the lag, interpolation and seven more scan ticks
        // in the 512-sample history even at the longest GUITAR period.
        unsigned width = ((unsigned)period+31) & ~31u;
        if (!d->period && period > 120.f) width = ((unsigned)(period*.56f)+31) & ~31u;
        if (width > 224) width = period > 280.f ? 192 : 224;
        if (width + (unsigned)period + 1 <= d->valid - (t-d->scan)) {
            float error = match(d, period, width);
            // Discount interpolation error at short fractional lags.
            if (period < 18.f) error *= .72f;
            // A ringing bass string can improve the fit at twice the
            // period. Require a clear win before dropping an octave.
            float margin = bass && period > 1.8f*d->best ? .08f : .045f;
            if (error + margin < d->error) {
                d->error = error;
                d->best = period;
                if (error < .032f) d->cursor = d->limit;
            }
        }
    }
    if (++d->cursor > d->limit) {
        d->cursor = 0;
        accept(d, bass);
    }
}

INLINE float sine(float phase)
{
    phase -= (unsigned)phase;
    float y = lfo_sin(phase);
    return y + .225f*y*(magnitude(y)-1.f);
}

// As in the OC-2, switch polarity on alternate cycles of the driver.
// Derive the driver from the tracked phase so extra pickup crossings
// cannot toggle a divider. Soft limiting precedes each voice's low-pass.
INLINE float divider(float phase, float shape, unsigned second)
{
    float y = sine(phase);
    if (shape == 0.f) return y;
    float driver = 2.f*y*y - 1.f;
    if (second) driver = 1.f - 2.f*driver*driver;
    float switched = y < 0.f ? -.5745f*driver : .497f*driver;
    float hot = 2.f*y + switched;
    hot = 1.55f*hot/(1.f+magnitude(hot));
    return y + shape*(hot-y);
}

INLINE void configure(Octaver *s, const uint8_t *p)
{
    unsigned changed = !s->initialized;
    for (unsigned i=0; i<8; ++i) changed |= p[i] != s->last[i];
    if (!changed) return;
    int idle = !s->gain[1] && !s->gain[2] && !s->gain[3];
    if (p[5] != s->last[5] || idle) {
        s->track.valid = s->track.count = s->track.cursor = 0;
        s->track.high = s->track.confirmations = s->track.age = 0;
        s->track.dc = s->track.low = s->track.middle = s->track.highcut = 0.f;
        s->track.previous = s->track.filtered = s->track.peak = 0.f;
        s->track.period = 0.f;
    }
    if (idle) {
        s->hold = 0;
        s->envelope = s->amplitude = s->step = 0.f;
    }
    if (!s->gain[1]) s->sub1 = 0.f;
    if (!s->gain[2]) s->sub2 = 0.f;
    if (!s->gain[3]) s->upper = 0.f;
    for (unsigned i=0; i<8; ++i) s->last[i] = p[i];
    // Standard LLFX linear level scale. A value of 50 is unity.
    float volume = p[7]*.02f;
    for (unsigned i=0; i<4; ++i)
        s->target[i] = volume*(p[i]*.02f);
    float tone = p[4]*.01f;
    s->target[4] = .045f + .62f*tone*tone;
    s->target[5] = p[6]*.01f;
    for (unsigned i=0; i<6; ++i) {
        if (!s->initialized) s->gain[i] = s->target[i];
        s->delta[i] = (s->target[i]-s->gain[i])*(1.f/16);
    }
    s->ramp = s->initialized ? 16 : 0;
    s->initialized = 1;
}

INLINE float synth(Octaver *s, float input)
{
    const float *g = s->gain;
    float level = magnitude(input);
    float period = s->track.period;
    // Bridge adjacent peaks of the rectified waveform, including Drop A.
    // The synthesizer always runs at 12 kHz, the bass tracker at 6 kHz.
    if (level >= s->envelope) {
        s->envelope = level;
        s->hold = (unsigned)(period * (s->last[5] ? 1.f : .5f));
    } else if (s->hold) --s->hold;
    else s->envelope *= .9978f;
    float target = period && s->envelope > .00025f ? s->envelope : 0.f;
    s->amplitude += (target-s->amplitude)*(target ? .035f : .012f);
    if (!period && s->amplitude < 1.e-7f) {
        s->step = s->amplitude = s->sub1 = s->sub2 = s->upper = 0.f;
        return 0.f;
    }
    if (period) {
        float step = (s->last[5] ? .125f : .25f)/period;
        s->step += s->step ? .06f*(step-s->step) : step;
    }
    float phase = s->phase = wrap1(s->phase+s->step);
    float sum = 0.f;
    if (g[1]) {
        float y = divider(2.f*phase,g[5],0);
        s->sub1 += g[4]*(y-s->sub1);
        sum += g[1]*s->sub1;
    }
    if (g[2]) {
        float y = divider(phase,g[5],1);
        s->sub2 += .5f*g[4]*(y-s->sub2);
        sum += g[2]*s->sub2;
    }
    if (g[3]) {
        s->upper += (.4f+.8f*g[4])*(sine(8.f*phase)-s->upper);
        sum += g[3]*s->upper;
    }
    return sum*s->amplitude*LLFX_FS;
}

void llfx_process(void *memory, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Octaver *s = memory;
    configure(s,p);
    if (!s->ramp && !s->gain[1] && !s->gain[2] && !s->gain[3]) {
        if (s->gain[0] == 1.f) return;
        for (unsigned i=0; i<2*frames; ++i) pcm[i] = llfx_audio_sample(pcm[i]*s->gain[0]);
        return;
    }
    // The synchronous ABI supplies eight or sixteen frames. Only wet
    // synthesis is interpolated. The dry samples stay at their input indices.
    for (; frames >= 8; frames-=8, pcm+=16) {
        float first = 0.f, second = 0.f;
        for (unsigned i=0; i<4; ++i) {
            first += llfx_mono(pcm+2*i);
            second += llfx_mono(pcm+8+2*i);
        }
        first *= .25f/LLFX_FS;
        second *= .25f/LLFX_FS;
        if (p[5]) track(&s->track, .5f*(first+second), 1);
        for (unsigned half=0; half<2; ++half) {
            if (s->ramp) {
                --s->ramp;
                for (unsigned i=0; i<6; ++i)
                    s->gain[i] = s->ramp ? s->gain[i]+s->delta[i] : s->target[i];
            }
            float input = half ? second : first;
            if (!p[5]) track(&s->track,input,0);
            float next = synth(s,input);
            float increment = .25f*(next-s->wet);
            float wet = s->wet;
            s->wet = next;
            for (unsigned i=8*half; i<8*half+8; i+=2) {
                wet += increment;
                pcm[i] = llfx_audio_sample(pcm[i]*s->gain[0]+wet);
                pcm[i+1] = llfx_audio_sample(pcm[i+1]*s->gain[0]+wet);
            }
        }
    }
}
