// SPDX-License-Identifier: GPL-3.0-only
// PV52 AMP. The pedal takes its signal before this output network.
#include "pv52-core.h"
#include "amp-volume.h"
#define OUTPUT_LEVEL 1.65958691f // +4.40 dB library level trim
_Static_assert(sizeof(Amp)==256,"manifest state");

// Fixed response of the complete capture, separate from the drive tap.
INL float voicing(Amp *s, float x)
{
    x = eq_section_tick(&(EqSection){7.6086861293e-03f,9.8994293776e-01f,7.5321650993e-03f,1.0000000000e+00f,-1.3276066347e+00f,-1.0000000000e+00f},
                        &s->fixed[1],x);
    x = drive_bell(&s->fixed[2],x,1.8325977661e-03f,9.9758906532e-01f,1.8281794926e-03f,6.5846498462e+00f);
    x = drive_bell(&s->fixed[3],x,3.2066146083e-02f,8.7902907162e-01f,2.8187074622e-02f,-2.8363889394e+00f);
    x = drive_bell(&s->fixed[4],x,5.4754940122e-01f,6.8300626072e-02f,3.7397966909e-02f,-2.2336812365e+01f);
    x = drive_bell(&s->fixed[5],x,2.0289480396e-03f,9.9809852011e-01f,2.0250900357e-03f,5.6215903062e+00f);
    x = pole(x,&s->z[11],7.4657271302e-01f,7.4657271302e-01f,4.9314542603e-01f);
    x = pole(x,&s->z[12],7.4644926775e-01f,-7.3715412889e-01f,-4.8360339665e-01f);
    x = pole(x,&s->z[13],6.6972712943e-01f,6.6972712943e-01f,3.3945425886e-01f);
    return x*(-1.7920969236e+00f);
}
// END CALIBRATION

#include "amp-relative.h"

static __attribute__((noinline)) void controls(Amp *s, const uint8_t *p)
{
    unsigned cold = !s->volume.phase;
    unsigned dirty = cold ? 127 : 0;
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
    for (unsigned i=0; i<KNOBS; ++i) {
        int target = p[i]>100 ? 100 : p[i];
        int delta = target-s->knob[i];
        if (!delta) continue;
        if (!cold && i!=VOLUME) delta = delta>1 ? 1 : (delta< -1 ? -1 : delta);
        s->knob[i] += delta;
        dirty |= 1u<<i;
    }
    const uint8_t *v = s->knob;
    if (dirty & 1) gain(s,v[GAIN]);
    if (dirty & 2) amp_volume_set(&s->volume,v[VOLUME],OUTPUT_LEVEL);
    if (dirty & 124) {
        relative_setup(s,v,50);
        s->eq = v[BASS]!=50 || v[MIDDLE]!=50 || v[TREBLE]!=50 ||
                v[PRESENCE]!=50 || v[RESONANCE]!=50;
        if (!s->eq) {
            s->bass = s->treble = s->presence = 0;
            s->middle = s->depth = (EqHistory){0,0};
        }
    }
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Amp *s = state;
    while (frames) {
        if (!s->volume.phase || !unchanged(s->knob,p,KNOBS)) controls(s,p);
        unsigned n = frames>8 ? 8 : frames;
        frames -= n;
        for (; n; --n, pcm+=2) {
            // Keep the 8-frame loop from spilling the entire filter bank
            // to the PI32 stack. Compiler barrier only, no instruction.
            __asm__ volatile("" ::: "memory");
            float x = llfx_mono(pcm)*(1.f/LLFX_FS);
            float y = voicing(s,core(s,x));
            if (s->eq) y = feedback_tone(s,relative_tone(s,y));
            pcm[0] = pcm[1] = llfx_audio_sample(y*llfx_volume_tick(&s->volume)*LLFX_FS);
        }
    }
}
