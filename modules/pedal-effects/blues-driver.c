// SPDX-License-Identifier: GPL-3.0-only
// BOSS BD-2: active 1995 topology with Q9/Q12 corrected by ER00183.
#include "calibration.h"

#define HALF_STEP (0.5f / 96000.f)
#define POINTS 6
#define PLUS_R 470000.f
#define OUT_STEP (2.f*HALF_STEP)
#define C10_Z (OUT_STEP / 47e-9f)
#define PLUS_GAIN (PLUS_R / (PLUS_R + C10_Z))
#define AMP_FB (1.f / 6800.f + 2.2e-9f / OUT_STEP)

typedef struct {
    float open_x[POINTS], open_y[2][POINTS], open_pole[2];
    float diode_in[10], diode_out[10], diode_slope[9];
    uint16_t taper[101];
} Bd2Tables;

#ifdef __PI32V2__
#define BD2_TABLE_DATA __attribute__((used, section(".text")))
// As in CABINET, a local call finds the tables after relocation.
__asm__(".text\n.balign 4\n.Lbd2_offset:\n.long bd2_tables - .Lbd2_offset\n"
        ".local bd2_get_tables\nbd2_get_tables:\n"
        "r2 = rets\nnop\ncall .Lbd2_pc\n.Lbd2_pc:\nr0 = rets\nr0 += -12\n"
        "r1 = [r0+0]\nr0 += r1\nrets = r2\nrts\n");
extern const Bd2Tables *bd2_get_tables(void);
#else
#define BD2_TABLE_DATA
#endif

#include "blues-driver-cal.h"

#ifndef __PI32V2__
static inline const Bd2Tables *bd2_get_tables(void) { return &bd2_tables; }
#endif

typedef struct {
    float leg_mix, fb_mix, fb_history, leg_step, memory;
    float knee[POINTS], slope[POINTS-1], offset[POINTS-1];
    float low, high, charge_low, charge_high;
} Feedback;

typedef struct {
    float pass_input, pass_hist, pass_tone;
    float tone_pass, tone_c101, tone_c10;
    float level_tone, level_c10;
    float c100_step, c101_step, warp, feed;
    float diode_pass_r, diode_tone_r, diode_level_r;
    float diode_knee, diode_low_g, diode_high_g;
} Tone;

typedef struct {
    float leg, cap, open;
} Amplifier;

typedef struct {
    Feedback feedback[2];
    Tone tone;
    Amplifier amp[2];
    float in_c14, in_c19;
    float mode26, mode_fast, mode_slow, c27;
    float cpass, c100, c101, c10;
    float c8, c9, c16, out_coupling, out_cap;
    float up[7], down[7], delay[6];
    unsigned key;
} BluesDriver;

_Static_assert(sizeof(BluesDriver) == 440, "manifest state size");

static inline __attribute__((always_inline)) float clip(float x, float lo, float hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

static float travel(const Bd2Tables *t, unsigned p)
{
    return t->taper[p <= 100 ? p : 100] * (1.f / 65535.f);
}

static float level_travel(const Bd2Tables *t, unsigned p)
{
    if (p >= 100)
        return travel(t, 100);
    // Warp the control before the audio taper: 0 -> 0, 50 -> 38, 100 -> 100.
    // Interpolate the original track instead of rounding its position.
    unsigned position = p * (5200u + 48u*p);
    unsigned index = position / 10000u;
    float fraction = (position % 10000u) * .0001f;
    float lower = t->taper[index];
    return (lower + fraction*(t->taper[index + 1] - lower)) * (1.f / 65535.f);
}

static void configure_feedback(Feedback *c, const Bd2Tables *t, float gain, unsigned stage)
{
    float r = stage ? 33000.f : 22000.f;
    float r_leg = stage ? 2200.f : 1500.f;
    float z_leg = HALF_STEP / (stage ? 1e-6f : 150e-9f);
    float g_leg = 1.f / (r_leg + z_leg);
    float g_cap = (stage ? 100e-12f : 47e-12f) / HALF_STEP;
    float g_fb = 1.f / (r + 250000.f * gain) + g_cap;
    float inv = 1.f / (g_fb + g_leg);
    c->leg_mix = g_leg * inv;
    c->fb_mix = g_fb * inv;
    c->fb_history = g_cap * inv;
    c->leg_step = 2.f * z_leg * g_leg;
    float pole = t->open_pole[stage];

    // Fold each open-loop chord through the implicit feedback equation.
    const float *y = t->open_y[stage];
    c->low = pole * y[0];
    c->high = pole * y[POINTS-1];
    // Collector charging continues after the DC characteristic has hit a
    // rail. Limit the actual voltage in that region, rather than reducing
    // the current to the value for a settled transistor.
    float hi = pole * 440.f;
    float lo = pole * (stage ? 260.f : 440.f);
    c->charge_high = hi / (1.f + c->fb_mix * hi);
    c->charge_low = lo / (1.f + c->fb_mix * lo);
    for (unsigned i = 0; i < POINTS; ++i)
        c->knee[i] = t->open_x[i] + c->fb_mix * pole * y[i];
    for (unsigned i = 0; i < POINTS-1; ++i) {
        float a = pole * (y[i+1] - y[i]) / (c->knee[i+1] - c->knee[i]);
        c->slope[i] = a;
        c->offset[i] = pole * y[i] - a * c->knee[i];
    }
    c->memory = 1.f - pole;
}

static void configure_tone(Tone *c, float tone, float level)
{
    const float z = OUT_STEP / 18e-9f;
    const float g_c10 = 1.f / (PLUS_R + C10_Z);
    float g100 = 1.f / (1.f + 10000.f * (1.f - tone) + z);
    float g101 = 1.f / (1.f + 10000.f * tone + z);
    float g_top = 1.f / (1.f + 100000.f * (1.f - level));
    float g_low = 1.f / (1.f + 100000.f * level);
    float il = 1.f / (g_top + g_low + g_c10);
    c->level_tone = il * g_top;
    c->level_c10 = il * g_c10;
    float level_load = g_top * (g_low + g_c10) * il;
    float it = 1.f / (g100 + g101 + level_load);
    c->tone_pass = g100 * it;
    c->tone_c101 = g101 * it;
    c->tone_c10 = g_top * c->level_c10 * it;
    c->c100_step = 2.f * g100 * z;
    // Two feed-forward terms match the 96 kHz wiper response at 48 kHz.
    // Apply to the wiper readout, preserving the passive network update.
    const float *w = bd2_warp, *f = bd2_feed;
    c->warp = w[0] + tone*(w[1] + tone*(w[2] + tone*w[3]));
    c->feed = f[0] + tone*(f[1] + tone*(f[2] + tone*f[3]));
    c->c101_step = 2.f * g101 * z;

    const float g17 = 6.8e-9f / OUT_STEP;
    const float g18 = 5.6e-9f / OUT_STEP;
    const float g_input = 1.f / 5600.f + g17;
    float ip = 1.f / (g_input + g18 + g100 * (1.f - c->tone_pass));
    c->pass_input = g_input * ip;
    c->pass_hist = (g17+g18)*ip;
    c->pass_tone = g100 * ip;

    // Change of the loaded Tone and Level nodes per amp input-diode ampere.
    c->diode_pass_r = PLUS_R * c->pass_tone * c->tone_c10;
    c->diode_tone_r = c->tone_pass * c->diode_pass_r + PLUS_R * c->tone_c10;
    c->diode_level_r = c->level_tone * c->diode_tone_r + PLUS_R * c->level_c10;
    float r_diode = PLUS_GAIN * (c->diode_level_r + C10_Z) + 1.f / (AMP_FB + bd2_gyr[0]);
    // Two chords of the 1SS133 model in the measurable overload region.
    c->diode_knee = .46f + r_diode*67e-6f;
    c->diode_low_g = 1.f / (r_diode + .11f/67e-6f);
    c->diode_high_g = 1.f / (r_diode + .05f/133e-6f);
}

static inline __attribute__((always_inline)) float highpass(float *state, float x, float rc, float step)
{
    float y = (x - *state) * (rc / (rc + step));
    *state += (2.f * step / rc) * y;
    return y;
}

static inline __attribute__((always_inline)) float input_buffer(BluesDriver *s, float x)
{
    // Retain the v2 input and final DC blocker coefficients at graph rate.
    x = highpass(&s->in_c14, x, 505000.f * 47e-9f, HALF_STEP);
    return BD2_BUFFER_GAIN * highpass(&s->in_c19, x, 110250.f * 100e-9f, HALF_STEP);
}

static inline __attribute__((always_inline)) float amplifier(Amplifier *s, const Feedback *c, float x)
{
    float memory = c->memory * s->open;
    float history = c->leg_mix * s->leg - c->fb_history * s->cap;
    float demand = x - history - c->fb_mix * memory;
    unsigned segment;
    float out;

    // In both calibration curves, points 2 and 3 are exact opposites
    // in both x and y. Feedback preserves this symmetry at every gain.
    if (__builtin_expect(__builtin_fabsf(demand) <= c->knee[3], 1)) {
        segment = 2;
    } else if (demand < c->knee[0]) {
        out = clip(memory + c->low + c->charge_low*(demand-c->knee[0]),
                   -4.10f, 3.86f);
        goto update;
    } else if (demand > c->knee[5]) {
        out = clip(memory + c->high + c->charge_high*(demand-c->knee[5]),
                   -4.10f, 3.86f);
        goto update;
    } else if (demand < c->knee[2]) {
        segment = demand < c->knee[1] ? 0 : 1;
    } else {
        segment = demand < c->knee[4] ? 3 : 4;
    }
    out = memory + c->slope[segment] * demand + c->offset[segment];

update:;
    float gate = c->fb_mix * out + history;
    s->leg += c->leg_step * (gate - s->leg);
    s->cap = 2.f * (out - gate) - s->cap;
    float open = 2.f*out - s->open;
    if (__builtin_expect(__builtin_fabsf(open) > 4.01f, 0))
        open = clip(open, -4.25f, 4.01f);
    s->open = open;
    return out;
}

static inline __attribute__((always_inline)) float diode_node(const Bd2Tables *t, float unloaded)
{
    float v = __builtin_fabsf(unloaded);
    // The Norton resistance is absorbed into the precomputed chord slopes.
    // The first chord starts at (0, 0), so either polarity uses one multiply.
    if (__builtin_expect(v <= t->diode_in[1], 1))
        return t->diode_slope[0] * unloaded;
    unsigned i = 1;
    while (i < 8 && v > t->diode_in[i+1])
        ++i;
    float y = t->diode_out[i] + t->diode_slope[i] * (v - t->diode_in[i]);
    return unloaded < 0.f ? -y : y;
}

static inline __attribute__((always_inline)) float tone_stack(BluesDriver *s, const Bd2Tables *t, float x)
{
    // With the diode node held fixed, the passive companion matrix has
    // three independent modes. Each state contributes volts at the node.
    // Feed the loaded voltage back into every mode and the physical C27.
    const float *a = bd2_stack;
    float unloaded = a[0]*x + s->mode26 + s->mode_fast + s->mode_slow + a[1]*s->c27;
    float node = diode_node(t, unloaded);
    s->mode26 = a[2]*s->mode26 + a[3]*(node-x);
    s->mode_fast = a[4]*s->mode_fast + a[5]*x + a[6]*node;
    s->mode_slow = a[7]*s->mode_slow + a[8]*x + a[9]*node;
    float gate = a[10] * (node - s->c27);
    s->c27 += a[11] * (node - s->c27);
    return gate;
}

static inline __attribute__((always_inline)) float tone_and_output(BluesDriver *s, const Tone *c, float x, float slope)
{
    float tone_hist = c->tone_c101*s->c101 - c->tone_pass*s->c100 + c->tone_c10*s->c10;
    float pass = c->pass_input*x + c->pass_hist*s->cpass
                 + c->pass_tone*(s->c100 + tone_hist);
    float tone = c->tone_pass * pass + tone_hist;
    float level = c->level_tone * (tone + c->warp*slope + c->feed*(x-pass)) + c->level_c10 * s->c10;
    float plus = PLUS_GAIN * (level - s->c10);
    float c10_diode_delta = 0.f;
    const float g8 = 2.2e-9f / OUT_STEP;
    const float g = bd2_gyr[0];
    float hist = g8*s->c8 - g*s->c9 - bd2_gyr[1]*s->c16;
    float want = (1.f + g/AMP_FB)*plus + hist/AMP_FB;
    float out = want;
    float minus = plus;
    if (__builtin_expect(__builtin_fabsf(want) > 3.01f, 0)) {
        out = want < 0.f ? -3.01f : 3.01f;
        // With the amp at a rail the input difference can conduct D1/D3.
        // Solve for current through both source impedances before storing C10.
        minus = (AMP_FB*out - hist) / (AMP_FB + g);
        float diff = plus - minus;
        float a = diff < 0.f ? -diff : diff;
        if (a > .35f) {
            float i = a < c->diode_knee ? (a-.35f)*c->diode_low_g :
                      67e-6f+(a-c->diode_knee)*c->diode_high_g;
            if (diff < 0.f)
                i = -i;
            minus += i / (AMP_FB + g);
            pass -= c->diode_pass_r * i;
            tone -= c->diode_tone_r * i;
            level -= c->diode_level_r * i;
            c10_diode_delta = 2.f*PLUS_GAIN*C10_Z*i;
        }
    }

    // Only the weighted difference (C18*v18 - C17*v17)/(C17+C18)
    // enters the next pass-node solve. This state also survives knob changes.
    s->cpass = 2.f*(pass - (6.8f/12.4f)*x) - s->cpass;
    s->c100 += c->c100_step * (pass - tone - s->c100);
    s->c101 += c->c101_step * (tone - s->c101);
    s->c10 += (2.f*C10_Z/(PLUS_R+C10_Z)) * (level - s->c10) + c10_diode_delta;
    float delta = minus - s->c9;
    s->c8 = 2.f*(out - minus) - s->c8;
    s->c9 += (2.f*(1.f-bd2_gyr[2]))*delta - (2.f*bd2_gyr[3])*s->c16;
    s->c16 += (2.f*(bd2_gyr[2]-bd2_gyr[4]))*delta
              + (2.f*(bd2_gyr[3]-bd2_gyr[5]-1.f))*s->c16;
    return out;
}

static inline __attribute__((always_inline)) float output_coupling(BluesDriver *s, float out)
{
    out = highpass(&s->out_coupling, out, .26f, OUT_STEP);
    out *= .987f;
    if (__builtin_expect(__builtin_fabsf(out) > 3.12f, 0))
        out = clip(out, -3.12f, 4.46f);
    return out;
}

// The MEGADRIVE v2 15-tap interpolation/decimation pair. The integer phase
// is a fixed delay. Fold the fractional taps by symmetry.
static inline __attribute__((always_inline)) float halfway(float *h, float x)
{
    float y = .62403951f*(h[2]+h[3]) - .16664168f*(h[1]+h[4])
            + .06176405f*(h[0]+h[5]) - .01916188f*(x+h[6]);
    h[6] = h[5]; h[5] = h[4]; h[4] = h[3]; h[3] = h[2];
    h[2] = h[1]; h[1] = h[0]; h[0] = x;
    return y;
}

void llfx_process(void *state, const uint8_t *p, int32_t *pcm, unsigned frames)
{
    BluesDriver *s = state;
    const Bd2Tables *t = bd2_get_tables();
    unsigned key = 1u + p[0] + ((unsigned)p[1] << 8) + ((unsigned)p[2] << 16);
    if (s->key != key) {
        unsigned changed = s->key ? (s->key ^ key) : ~0u;
        if (changed & 255u) {
            float gain = travel(t, p[0]);
            configure_feedback(&s->feedback[0], t, gain, 0);
            configure_feedback(&s->feedback[1], t, gain, 1);
        }
        if (changed & 0xffff00u)
            configure_tone(&s->tone, clip(.01f*p[1], 0.f, 1.f), level_travel(t, p[2]));
        s->key = key;
    }

    int audible = p[2] != 0;
    float work[16];
    while (frames) {
        unsigned n = frames > 8 ? 8 : frames;
        for (unsigned i = 0; i < n; ++i) {
            float x = input_buffer(s, llfx_pcm_to_volts(llfx_mono(pcm + 2*i)));
            work[2*i] = s->up[3];
            work[2*i+1] = halfway(s->up, x);
        }
        // Keep each 96 kHz stage local and write its state once per block.
        Amplifier a0 = s->amp[0];
        for (unsigned i = 0; i < 2*n; ++i)
            work[i] = amplifier(&a0, &s->feedback[0], BD2_DIFF_1 * work[i]);
        s->amp[0] = a0;
        for (unsigned i = 0; i < 2*n; ++i)
            work[i] = tone_stack(s, t, work[i]);
        Amplifier a1 = s->amp[1];
        for (unsigned i = 0; i < 2*n; ++i)
            work[i] = amplifier(&a1, &s->feedback[1], BD2_DIFF_2 * work[i]);
        s->amp[1] = a1;
        for (unsigned i = 0; i < n; ++i) {
            const float *h = s->down, *e = s->delay;
            // Both sums have the same seven-sample center. The odd-symmetric
            // kernel provides a band-limited slope for the Tone correction.
            const float *q = bd2_slope;
            float shape = q[0]*(h[3]-h[2]) + q[1]*(e[3]-e[1])
                        + q[2]*(h[4]-h[1]) + q[3]*(e[4]-e[0])
                        + q[4]*(h[5]-h[0]) + q[5]*(e[5]-work[2*i])
                        + q[6]*(h[6]-work[2*i+1]);
            float y = .5f*(s->delay[2] + halfway(s->down, work[2*i+1]));
            s->delay[5] = s->delay[4];
            s->delay[4] = s->delay[3];
            s->delay[3] = s->delay[2];
            s->delay[2] = s->delay[1];
            s->delay[1] = s->delay[0];
            s->delay[0] = work[2*i];
            work[2*i] = y;
            work[2*i+1] = shape;
        }
        for (unsigned i = 0; i < n; ++i)
            work[i] = tone_and_output(s, &s->tone, work[2*i], work[2*i+1]);
        for (unsigned i = 0; i < n; ++i, pcm += 2) {
            float y = output_coupling(s, work[i]);
            y = highpass(&s->out_cap, y, 1.82f, HALF_STEP);
            pcm[0] = pcm[1] = llfx_volts_to_pcm(audible ? y : 0.f);
        }
        frames -= n;
    }
}
