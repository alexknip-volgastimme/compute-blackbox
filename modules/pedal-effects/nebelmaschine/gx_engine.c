// SPDX-License-Identifier: GPL-3.0-only
// Adapted from NEBULA's gx_engine.c by the NEBULA/OpenPocket contributors.
// COMPUTE port, November 2026. See README.md for the source revision.
#include "gx_engine.h"
#include "levels.h"

_Static_assert(sizeof(Nebel) == 67596, "manifest state size");
enum { GX_RESUME = 128, GX_GAIN_RAMP = 512 };

INLINE float random01(Nebel *e)
{
    uint32_t x = e->random;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    e->random = x;
    return (x >> 8) * (1.f / 16777216.f);
}

INLINE float clamp(float x, float low, float high)
{
    return x < low ? low : x > high ? high : x;
}

INLINE float inv_root(float x)
{
    union { float value; uint32_t bits; } r = {x};
    r.bits = 0x5f375a86u - (r.bits >> 1);
    float a = r.value;
    a *= 1.5f - .5f*x*a*a;
    return a;
}

INLINE float root(float x)
{
    float a = inv_root(x);
    return x*a*(1.5f - .5f*x*a*a);
}

INLINE float smooth(float x) { return x*x*(3.f-2.f*x); }

INLINE float window(float phase, float shape)
{
    float edge = phase < .5f ? phase : 1.f-phase;
    float hann = smooth(2.f*edge);
    if (shape >= 1.f) {
        float tukey = edge >= .1f ? 1.f : smooth(10.f*edge);
        return hann + (shape-1.f)*(tukey-hann);
    }
    // NEBULA's 4% attack, exponential decay and 3% closing ramp.
    float pluck = 25.f*phase;
    if (phase >= .04f) {
        float x = (phase-.04f)*(5.5f/16.f);
        pluck = 1.f-x+.5f*x*x;
        pluck *= pluck; pluck *= pluck; pluck *= pluck; pluck *= pluck;
        if (phase > .97f) pluck *= edge*(1.f/.03f);
    }
    return pluck + shape*(hann-pluck);
}

// Translate the compact output level controls to the shared dB scale.
INLINE float output_gain(unsigned value)
{
    if (!value) return 0.f;
    return llfx_level_gain(value <= 4 ? 2*value-1 : value+4);
}

INLINE void launch_controls(Nebel *e, const uint8_t *values, float sync_hz)
{
    e->overlap = values[1] >> 2;
    e->sync_hz = sync_hz;
    e->launch_step = sync_hz ? sync_hz/GX_RATE :
                     e->overlap/(e->mean_length ? e->mean_length : e->size*(1.f+.25f*e->variation));
}

INLINE void controls(Nebel *e, const uint8_t *values, float sync_hz)
{
    float size = GX_RATE*.001f*llfx_bits(values,0,10);
    float variation = .01f*llfx_bits(values,127,7);
    float pitch = (int)llfx_bits(values,23,6)-24;
    float spread = llfx_bits(values,29,7)*.01f;
    unsigned scale = llfx_bits(values,36,3);
    float reverse = llfx_bits(values,39,7)*.01f;
    float glide = ((int)llfx_bits(values,80,5)-12)/12.f;
    if (size != e->size || variation != e->variation || pitch != e->pitch ||
        spread != e->spread || scale != e->scale || reverse != e->reverse || glide != e->glide) {
        e->mean_length = 0.f;
    }
    e->size = size;
    e->variation = variation;
    e->pitch = pitch;
    e->spread = spread;
    e->scale = scale;
    e->reverse = reverse;
    if (!e->random || glide != e->glide) {
        e->glide_ratio = exp2_control(glide);
        e->rate_limit = 8.f/(e->glide_ratio > 1.f ? e->glide_ratio : 1.f);
    }
    e->glide = glide;
    e->jitter = sync_hz ? 0.f : .85f*(1.f - llfx_bits(values,122,5)/31.f);
    float shape = .02f*llfx_bits(values,16,7);
    if (!e->random || shape != e->shape) e->window_pending = 65;
    e->shape = shape;
    e->position = llfx_bits(values,46,11)*24.f;
    float spray = llfx_bits(values,57,5)/31.f;
    e->spray = GX_RATE*spray*spray;
    e->scan = ((int)llfx_bits(values,62,5)-15)/15.f;
    e->motion_rate = (.02f/GX_RATE)*exp2_control(llfx_bits(values,70,5)*.256960f);
    e->depth = llfx_bits(values,75,5)/31.f;
    e->width = llfx_bits(values,112,5)/31.f;

    int tone = (int)llfx_bits(values,85,7)-50;
    float lp = tone < 0 ? 10500.f*exp2_control(tone*.0781378f) : 10500.f;
    float hp = tone > 0 ? 20.f*exp2_control(tone*.1245764f) : 20.f;
    e->lowpass = 1.f-exp2_control(lp*(-9.06472f/GX_RATE));
    e->highpass = 1.f-exp2_control(hp*(-9.06472f/GX_RATE));
    unsigned feedback = llfx_bits(values,92,7);
    e->feedback_target = .0136f*feedback +
        .0014f*clamp((float)feedback-50.f,0.f,50.f) +
        .034f*clamp((float)feedback-80.f,0.f,20.f) +
        .11f*clamp((float)feedback-95.f,0.f,5.f);

    float dry_target = output_gain(llfx_bits(values,99,7));
    float wet_target = output_gain(llfx_bits(values,106,6));
    if (dry_target != e->dry_target || wet_target != e->wet_target) e->gain_ramp = GX_GAIN_RAMP;
    e->dry_target = dry_target;
    e->wet_target = wet_target;
}

INLINE void freeze_control(Nebel *e, const uint8_t *p, int first)
{
    unsigned foot = llfx_bits(e->saved,69,1), latch_mode = llfx_bits(e->saved,68,1);
    unsigned assignment = foot + 4*latch_mode;
    unsigned which = LLFX_FOOT_UP;
    uint8_t count = llfx_foot_presses(p,which);
    if (e->cancel!=p[LLFX_HOLD_CANCEL]) e->latch=0;
    else if (first) e->latch = foot && latch_mode && (count & 1);
    else if (assignment != e->assignment) e->latch = 0;
    else if (foot && latch_mode) e->latch ^= (count ^ e->last_press) & 1;
    e->cancel=p[LLFX_HOLD_CANCEL];
    e->last_press = count;
    e->assignment = assignment;
    unsigned frozen = llfx_bits(e->saved,67,1) || (foot && (latch_mode ? e->latch : llfx_foot_held(p,which)));
    if (frozen != e->frozen) {
        e->frozen = frozen;
        e->mean_length = 0.f;
        if (!frozen) {
            e->scan_offset = 0.f;
            e->resume_from = e->history[(e->write-1)&GX_MASK];
            e->resume_left = GX_RESUME;
        }
    }
}

INLINE int scale_offset(Nebel *e)
{
    unsigned range = (unsigned)(e->spread*24.f+.5f);
    int octaves = (int)(range/12);
    int octave = (int)(random01(e)*(2*octaves+1))-octaves;
    // Scale degrees packed as four-bit semitone offsets (the first is 0).
    unsigned notes = 0, count = 1;
    if (e->scale == 2) { notes = 0x70; count = 2; }
    if (e->scale == 3) { notes = 0xb975420; count = 7; }
    if (e->scale == 4) { notes = 0xa875320; count = 7; }
    if (e->scale == 5) { notes = 0xa7530; count = 5; }
    int note = (int)((notes >> (4*(unsigned)(random01(e)*count))) & 15) + 12*octave;
    if (note > (int)range) note -= 12;
    if (note < -(int)range) note += 12;
    return note > (int)range ? 0 : note;
}

INLINE void spawn(Nebel *e)
{
    if (e->voices == GX_VOICES) return;
    float tri = 4.f*(e->motion < .5f ? e->motion : 1.f-e->motion)-1.f;
    float lfo = tri*(2.f-(tri < 0.f ? -tri : tri))*e->depth;
    float st = e->pitch + lfo*.3f;
    if (e->spread > 0.f) st += e->scale ? (float)scale_offset(e) :
                               (2.f*random01(e)-1.f)*e->spread*12.f;
    float rate = clamp(exp2_control(st/12.f),.03125f,e->rate_limit);
    if (random01(e) < e->reverse) rate = -rate;
    float end_rate = rate*e->glide_ratio, write_rate = e->frozen ? 0.f : 1.f;
    float towards = clamp((rate > end_rate ? rate : end_rate)-write_rate,0.f,8.f);
    float away = clamp(write_rate-(rate < end_rate ? rate : end_rate),0.f,9.f);
    // Bound the whole monotone glide, including its interior extremum relative
    // to the recorder. Shorten an extreme transposition to fit the history.
    const float guard = 320.f;
    float len = e->size*(1.f+e->variation*(1.5f*random01(e)-.5f));
    float travel = towards+away;
    if (travel*len > GX_HISTORY-2.f*guard) len = (GX_HISTORY-2.f*guard)/travel;
    float d = e->position + random01(e)*e->spray + lfo*(.2f*GX_RATE);
    if (e->frozen) {
        d += e->scan_offset;
        d -= GX_HISTORY*(int)(d/GX_HISTORY);
        if (d < 0.f) d += GX_HISTORY;
    }
    d = clamp(d,guard+towards*len,GX_HISTORY-guard-away*len);
    Grain *g = &e->grains[e->voices++];
    g->pos = (e->write << 16) - (uint32_t)(d*65536.f);
    g->rate = 65536.f*rate;
    unsigned length = (unsigned)len;
    // Estimate the lifetime after both variation and clipping. A dropped
    // launch never replaces an existing voice or biases the estimate.
    if (!e->sync_hz) {
        float total = (float)length;
        e->mean_length = e->mean_length ? e->mean_length + .0625f*(total-e->mean_length) : total;
        e->launch_step = e->overlap/e->mean_length;
    }
    float inverse_len = 1.f/length;
    g->increment = (uint32_t)(4294967296.f*inverse_len);
    // The final sample is reached before the Q32 phase wraps.
    g->last_phase = (length-1)*g->increment;
    g->multiplier = exp2_control(e->glide*inverse_len);
    g->phase = 0;
    float pan = .5f+(random01(e)-.5f)*e->width;
    g->left = root(1.f-pan);
    g->right = root(pan);
}

// Smooth cubic soft clip with a +/-0.75 full-scale ceiling.
INLINE float saturate_return(float x)
{
    float u = clamp(x*(1.f/32768.f),-1.f,1.f);
    return 24576.f*u*(1.5f-.5f*u*u);
}

INLINE float convert(Filter *f, float x)
{
    // Both low-pass sections use b1 = 2*b0 for unity passband gain.
    return filter(f+1,(Poles){1.f,-.313856551f,.455936891f},
                  filter(f,(Poles){.058872744f,-.226658571f,.051437586f},x,2.f),2.f);
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    Nebel *e = state;
    int first = !e->random;
    const uint8_t *values = llfx_parameter_data(p);
    // DENSITY shares the first word with the other grain controls. A density
    // edit or a tempo change only needs to update the launch clock.
    uint32_t first_word = llfx_clock_word(e->saved,0) ^ llfx_clock_word(values,0);
    unsigned i = 4;
    while (i+4 <= sizeof e->saved && llfx_clock_word(e->saved,i)==llfx_clock_word(values,i)) i+=4;
    while (i < sizeof e->saved && e->saved[i] == values[i]) ++i;
    float sync_hz = llfx_bits(values,117,5) ? llfx_sync_hz(p,1.f) : 0.f;
    if (first || first_word || i < sizeof e->saved || e->sync_hz != sync_hz) {
        if (first || (first_word & ~0xfc00u) || i < sizeof e->saved) {
            for (unsigned j=0; j<sizeof e->saved; ++j) e->saved[j] = values[j];
            controls(e,values,sync_hz);
        } else {
            e->saved[1] = values[1];
        }
        launch_controls(e,values,sync_hz);
    }
    if (first) {
        e->random = 0x9e3779b9;
        // Fresh and scrubbed instances start with zeroed history, resume
        // anchor and wet gain. Fade the recording before it reaches any grain.
        e->resume_left = GX_RESUME;
        // controls() armed the gain ramp. Leave a muted dry path at zero:
        // a preset recall can reuse a scrubbed slot just like a bypass toggle.
        if (e->dry_target) e->dry = 1.f;
        e->countdown = 1.f;
        e->norm = 1.41421356f;
        e->feedback = e->feedback_target;
    }
    freeze_control(e,p,first);
    for (unsigned k=0; k<frames; k+=2, pcm+=4) {
        float x = convert(e->dec,llfx_mono(pcm)*(1.f/256.f));
        (void)convert(e->dec,llfx_mono(pcm+2)*(1.f/256.f));
        if (!e->frozen) {
            float s = clamp(x + e->fb_last,-32768.f,32767.f);
            // Start at zero or join the frozen history at its last sample.
            // Slew the write itself so grains and recirculation see the splice.
            if (e->resume_left) {
                float mix = (GX_RESUME-e->resume_left)*(1.f/GX_RESUME);
                s = e->resume_from + mix*(s-e->resume_from);
                --e->resume_left;
            }
            e->history[e->write] = (int16_t)s;
            e->write = (e->write+1)&GX_MASK;
        } else {
            e->scan_offset -= e->scan;
            if (e->scan_offset >= GX_HISTORY) e->scan_offset -= GX_HISTORY;
            if (e->scan_offset < 0.f) e->scan_offset += GX_HISTORY;
        }
        e->motion = wrap1(e->motion+e->motion_rate);
        e->countdown += e->launch_step;
        if (e->countdown >= 1.f) {
            e->countdown -= 1.f + (random01(e)-.5f)*e->jitter;
            spawn(e);
        }
        // Refresh one point per tick after a Shape edit (2.71 ms per sweep).
        // Continued edits keep the cursor moving. The first sweep completes
        // before a new instance can read its first captured sample.
        if (e->window_pending) {
            unsigned point = e->window_cursor;
            e->window[point] = window(point*(1.f/64.f),e->shape);
            e->window_cursor = point == 64 ? 0 : point+1;
            --e->window_pending;
        }
        float left = 0.f, right = 0.f, energy = 0.f;
        Grain *end = e->grains + e->voices;
        unsigned write = e->write;
        for (Grain *g=e->grains; g<end;) {
            unsigned phase = g->phase, point = phase >> 26;
            float frac = ((phase >> 10) & 65535)*(1.f/65536.f);
            float amp = e->window[point] + frac*(e->window[point+1]-e->window[point]);
            unsigned pos = g->pos, index = (pos >> 16)&GX_MASK;
            // An in-flight grain can approach the seam after changing Freeze.
            unsigned edge = (index-write+257u)&GX_MASK;
            if (edge < 514) {
                unsigned distance = edge>=257 ? edge-257 : 257-edge;
                amp *= (distance>1 ? distance-1 : 0)*(1.f/256.f);
            }
            float a = e->history[index], b = e->history[(index+1)&GX_MASK];
            float sample = (a+(pos&65535)*(1.f/65536.f)*(b-a))*amp;
            left += sample*g->left;
            right += sample*g->right;
            energy += amp*amp;
            if (phase != g->last_phase) {
                g->pos = pos + (uint32_t)(int32_t)g->rate;
                g->rate *= g->multiplier;
                g->phase = phase + g->increment;
                ++g;
            } else {
                // Fill the gap with the last voice and mix it next.
                --e->voices;
                --end;
                // Explicit moves keep the freestanding PI32 image free of memcpy.
                g->pos = end->pos;
                g->rate = end->rate;
                g->multiplier = end->multiplier;
                g->phase = end->phase;
                g->increment = end->increment;
                g->last_phase = end->last_phase;
                g->left = end->left;
                g->right = end->right;
            }
        }
        // Equal-power pans distribute the envelope energy across two channels.
        // A unity floor preserves individual grain fades and bounds makeup.
        if (!(e->norm_clock++ & 7u)) {
            float target = energy>1.f ? 1.41421356f*inv_root(energy) : 1.41421356f;
            e->norm += .0625f*(target-e->norm);
        }
        left *= e->norm;
        right *= e->norm;
        float mono = .5f*(left+right);
        // 66 Hz DC/low-frequency rejection in the loop. The color of the
        // saturated return is recorded, then read by later grains.
        e->fb_dc += .01713f*(mono-e->fb_dc);
        e->feedback += .005f*(e->feedback_target-e->feedback);
        e->fb_last = saturate_return((mono-e->fb_dc)*(e->feedback*(8.f/9.f)));
        float sum[2] = {left,right};
        if (e->gain_ramp && !--e->gain_ramp) {
            e->dry = e->dry_target;
            e->wet = e->wet_target;
        } else if (e->gain_ramp) {
            e->dry += (e->dry_target-e->dry)*.02f;
            e->wet += (e->wet_target-e->wet)*.02f;
        }
        for (unsigned ch=0; ch<2; ++ch) {
            e->lp[ch] += e->lowpass*(sum[ch]-e->lp[ch]);
            e->hp[ch] += e->highpass*(e->lp[ch]-e->hp[ch]);
            float cloud = e->lp[ch]-e->hp[ch];
            float a = convert(e->up[ch],cloud*512.f);
            float b = convert(e->up[ch],0.f);
            pcm[ch] = pcm24(pcm[ch]*e->dry+a*e->wet);
            pcm[2+ch] = pcm24(pcm[2+ch]*e->dry+b*e->wet);
        }
    }
}
