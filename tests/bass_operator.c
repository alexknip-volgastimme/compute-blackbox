// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../modules/pedal-effects/bass-operator.c"

enum { FRAMES = LLFX_SAMPLE_RATE, BLOCK = 8 };
static const double tau = 6.283185307179586;

static void tone(int32_t *pcm, unsigned start, double hz, double root, double second)
{
    for (unsigned i = 0; i < BLOCK; ++i) {
        double phase = tau * hz * (start + i) / LLFX_SAMPLE_RATE;
        int32_t sample = (int32_t)(LLFX_FS * (root * sin(phase) + second * sin(2 * phase)));
        pcm[2 * i] = sample;
        pcm[2 * i + 1] = sample;
    }
}

static BassOperator track(double hz, double tolerance)
{
    BassOperator state = {0};
    uint8_t p[16] = {8,16,0,100,100,12,50};
    int32_t pcm[2 * BLOCK];
    unsigned acquired = 0;
    for (unsigned at = 0; at < FRAMES; at += BLOCK) {
        tone(pcm, at, hz, .025, .16);
        llfx_process(&state, p, pcm, BLOCK);
        if (!acquired && state.wet > .99f) acquired = at + BLOCK;
        if (state.voiced) assert(fabs(LLFX_SAMPLE_RATE/state.period - hz) < .05*hz);
        if (at >= FRAMES / 4) {
            assert(state.wet > .99f);
            assert(fabs(state.rate * LLFX_SAMPLE_RATE - hz) < tolerance);
        }
    }
    assert(acquired && acquired < LLFX_SAMPLE_RATE / 10);
    printf("%.3f Hz input, tracked %.3f Hz, wet acquired at %.1f ms\n", hz,
           state.rate * LLFX_SAMPLE_RATE, 1000. * acquired / LLFX_SAMPLE_RATE);
    return state;
}

int main(void)
{
    // The second harmonic dominates both notes. A short-window detector
    // previously picked the octave on low B or a subharmonic on upper G.
    const double low_b = 30.867706;
    BassOperator state = track(low_b, .2);
    track(391.995436, 5.);
    uint8_t p[16] = {8,16,0,100,100,12,50};
    int32_t pcm[2 * BLOCK];
    const unsigned tuning[] = {0, 51, 100};
    unsigned at = FRAMES;
    for (unsigned j = 0; j < sizeof tuning / sizeof tuning[0]; ++j) {
        p[DETUNE] = tuning[j];
        for (unsigned i = 0; i < 2048; i += BLOCK, at += BLOCK) {
            tone(pcm, at, low_b, .025, .16);
            llfx_process(&state, p, pcm, BLOCK);
        }
        assert(fabs(1200 * log2(state.ratio1) - ((int)tuning[j] - 50)) < .1);
    }

    BassOperator reference = state;
    uint8_t held[16] = {8,16,0,100,100,12,100};
    p[RATIO] = p[FM_RATIO] = 64;
    p[FM_INDEX] = 50;
    p[DYNAMICS] = 200;
    p[MIX] = 50;
    p[VOLUME] = 24;
    int32_t unchanged[2 * BLOCK];
    tone(pcm, at, low_b, .025, .16);
    tone(unchanged, at, low_b, .025, .16);
    llfx_process(&state, p, pcm, BLOCK);
    llfx_process(&reference, held, unchanged, BLOCK);
    // The combination of the first VOLUME, FM and MIX increments is
    // bounded even at a different oscillator phase (0.004 FS per sample).
    assert(abs(pcm[0] - unchanged[0]) < LLFX_FS / 250);
    assert(state.index > 0.f && state.index < 1.f);
    assert(state.gain > 1.f && state.gain < 1.2f);

    // Ring multiplication at the fundamental produces DC before the wet blocker.
    state = (BassOperator){0};
    uint8_t wet_only[16] = {8,16,0,100,100,12,50};
    int64_t sum = 0;
    for (unsigned at = 0; at < FRAMES; at += BLOCK) {
        tone(pcm, at, 100., .125, 0.);
        llfx_process(&state, wet_only, pcm, BLOCK);
        if (at >= FRAMES / 2)
            for (unsigned i = 0; i < BLOCK; ++i) sum += pcm[2 * i];
    }
    double dc = (double)sum / (FRAMES / 2) / LLFX_FS;
    assert(fabs(dc) < .0001);
    printf("PASS detune, smoothed control step and wet DC (%g FS)\n", dc);

    // Continuous bright guitar signal with attacks, a step, a bend and
    // decay. The fourth harmonic starts louder than the fundamental.
    state=(BassOperator){0};
    double phase=0., max_error=0.;
    int32_t previous=0;
    double max_step=0.;
    for(unsigned at=0;at<2*FRAMES;at+=BLOCK) {
        double t=(double)at/FRAMES;
        double hz=t<.45 ? 82.4069 : t<.9 ? 146.832 : t<1.3 ?
                    146.832+55.*(t-.9) : 168.832+2.5*sin(tau*5.*t);
        for(unsigned i=0;i<BLOCK;++i) {
            double attack=fmin(1.,t/.010);
            double envelope=attack*(t<1.5 ? 1. : exp(-17.*(t-1.5)));
            phase+=tau*hz/FRAMES;
            double signal=.050*sin(phase)+.08*sin(2*phase+.3)+.048*sin(3*phase+.8)+
                          .13*sin(4*phase-.5)+.055*sin(7*phase);
            pcm[2*i]=pcm[2*i+1]=(int32_t)(LLFX_FS*signal*envelope);
        }
        llfx_process(&state,wet_only,pcm,BLOCK);
        if((t>.16 && t<.44) || (t>.58 && t<1.60)) {
            assert(state.wet>.96f);
            double error=fabs(state.rate*FRAMES-hz);
            if(error>max_error) max_error=error;
            assert(error < .048*hz);
        }
        for(unsigned i=0;i<BLOCK;++i) {
            double step=(double)abs(pcm[2*i]-previous)/LLFX_FS;
            if(step>max_step) max_step=step;
            previous=pcm[2*i];
        }
    }
    assert(max_step<.08 && state.wet<.01f);
    printf("PASS bright guitar note change, bend, vibrato and release (%.2f Hz max error, %.4f FS max step)\n",
           max_error,max_step);
    return 0;
}
