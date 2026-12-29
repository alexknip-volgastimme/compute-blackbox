// SPDX-License-Identifier: GPL-3.0-only
#include "rockman-core.h"

// Rev. 10, 100 board. The Schmitt thresholds and loaded RC integrator
// set the nominal triangle period to 1.754 s. See docs/evidence/rockman-amp.
enum { LFO_HALF_PERIOD = 42094, MIN_DELAY = 816, MAX_DELAY = 1104, LINE = MAX_DELAY + 2 };
typedef struct {
    float line[LINE];
    Section pre, input_rc, post;
    float previous_tap, older_tap, output_dc, mix;
    unsigned write, phase, warmup, running;
} Doubler;
typedef struct {
    Rockman amp;
    Doubler chorus;
} RockmanAmp;
_Static_assert(sizeof(RockmanAmp) == 4604, "manifest state size");

INL float delay_samples(unsigned phase)
{
    unsigned triangle = phase < LFO_HALF_PERIOD ? phase : 2*LFO_HALF_PERIOD-phase;
    float t = triangle*(1.f/LFO_HALF_PERIOD);
    // Approximate the 7555 period as a function of its triangular control
    // voltage, with the MN3007 delay calibrated to 17–23 ms.
    return MIN_DELAY+(MAX_DELAY-MIN_DELAY)*(t-.34331366f*t*(1.f-t));
}

INL float doubler_sample(Doubler *s, float x)
{
    // IC106A and the input RC (C121, R148/C124), bilinear at 48 kHz.
    x = section(&s->pre,x,.975344392f,.282544725f,-.692799667f,-1.230893962f,.747744069f);
    x = section(&s->input_rc,x,.361975471f,0.f,-.361975471f,-1.275991737f,.276022206f);
    s->line[s->write] = x;
    float delay = delay_samples(s->phase);
    if (++s->phase == 2*LFO_HALF_PERIOD) s->phase = 0;
    unsigned whole = (unsigned)delay;
    int read = (int)s->write-(int)whole;
    if (++s->write == LINE) s->write = 0;
    if (s->warmup) {
        --s->warmup;
        return 0.f;
    }
    if (read < 0) read += LINE;
    float recent = s->line[read];
    float older = s->line[read ? read-1 : LINE-1];
    float tap = recent+(delay-whole)*(older-recent);
    // Approximate the MN3007 hold response (sinc at f_clock = 512 / delay).
    // A three-tap symmetric FIR matches its low-frequency curvature.
    float width = delay*delay*(1.f/(24.f*512.f*512.f));
    float held = s->previous_tap+width*(tap+s->older_tap-2.f*s->previous_tap);
    s->older_tap = s->previous_tap;
    s->previous_tap = tap;
    // C126 and IC106B. Use the same small-signal polarity as the main
    // signal: IC106A and IC106B each invert around the MN3007.
    held -= low(held,&s->output_dc,.000063958739f);
    return section(&s->post,held,.023182290f,.046364580f,.023182290f,-1.482237462f,.579603080f);
}

void llfx_process(void *state, const uint8_t *parameters, int32_t *pcm, unsigned frames)
{
    RockmanAmp *s = state;
    Rockman *amp = &s->amp;
    Doubler *chorus = &s->chorus;
    const uint8_t *p = llfx_parameter_data(parameters);
    unsigned mode = DIST-p[0];
    unsigned route = mode | ((mode != CLN2 && p[3]) << 2);
    unsigned cold = !amp->key;
    float target = p[4]*.01f;
    if (p[4] && !chorus->running) {
        chorus->pre = chorus->input_rc = chorus->post = (Section){0};
        chorus->previous_tap = chorus->older_tap = chorus->output_dc = 0.f;
        chorus->write = chorus->phase = 0;
        chorus->warmup = cold ? 0 : LINE;
        chorus->mix = cold ? target : 0.f;
        chorus->running = 1;
    }
    rockman_controls(amp,p,route);
    llfx_volume_set(&amp->volume,p[5]);
    for (unsigned i=0; i<frames; ++i,pcm+=2) {
        float dry = rockman_sample(amp,route,llfx_mono(pcm));
        float volume = llfx_volume_tick(&amp->volume);
        float mono = dry*(amp->fade*volume);
        if (!chorus->running) {
            pcm[0] = pcm[1] = llfx_volts_to_pcm(mono);
            continue;
        }
        unsigned ready = !chorus->warmup;
        // Feed the line after the amp's MODE/CAB fade, so the delayed voice
        // also receives the smooth route transition. VOLUME trims both outputs.
        float wet = doubler_sample(chorus,dry*amp->fade)*volume;
        float delta = target-chorus->mix;
        const float step = 1.f/960;
        if (ready) {
            chorus->mix = delta > step ? chorus->mix+step :
                          delta < -step ? chorus->mix-step : target;
        }
        if (!p[4] && chorus->mix == 0.f) chorus->running = 0;
        // Rev. 10, 200 board, CN201. L is R206/R207, R is R202/R203.
        // Remove the common analog output attenuation and power amp gain.
        float blend = chorus->mix*(wet-mono)*(1.f/159.f);
        pcm[0] = llfx_volts_to_pcm(mono+39.f*blend);
        pcm[1] = llfx_volts_to_pcm(mono+120.f*blend);
    }
}
