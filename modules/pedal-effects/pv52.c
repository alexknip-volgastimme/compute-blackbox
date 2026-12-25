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
    x = eq_section_tick(&(EqSection){1.8325977661e-03f,9.9758906532e-01f,1.8281794926e-03f,1.0000000000e+00f,6.5846498462e+00f,0.0000000000e+00f},
                        &s->fixed[2],x);
    x = eq_section_tick(&(EqSection){3.2066146083e-02f,8.7902907162e-01f,2.8187074622e-02f,1.0000000000e+00f,-2.8363889394e+00f,0.0000000000e+00f},
                        &s->fixed[3],x);
    x = eq_section_tick(&(EqSection){5.4754940122e-01f,6.8300626072e-02f,3.7397966909e-02f,1.0000000000e+00f,-2.2336812365e+01f,0.0000000000e+00f},
                        &s->fixed[4],x);
    x = eq_section_tick(&(EqSection){2.0289480396e-03f,9.9809852011e-01f,2.0250900357e-03f,1.0000000000e+00f,5.6215903062e+00f,0.0000000000e+00f},
                        &s->fixed[5],x);
    x = pole(x,&s->z[11],7.4657271302e-01f,7.4657271302e-01f,4.9314542603e-01f);
    x = pole(x,&s->z[12],7.4644926775e-01f,-7.3715412889e-01f,-4.8360339665e-01f);
    x = pole(x,&s->z[13],6.6972712943e-01f,6.6972712943e-01f,3.3945425886e-01f);
    return x*(-1.7920969236e+00f);
}
// END CALIBRATION

INL float low(float x, float *z, float k)
{
    float d = k*(x-*z);
    float y = *z+d;
    *z = y+d;
    return y;
}

// Relative tone shaping. Fixed poles, bounded interaction, zero deltas at 50.
INL float tone(Amp *s, float x)
{
    const float *m = s->mix;
    float unused;
    x += m[0]*low(x,&s->bass,.010364f);
    x += m[1]*eq_integrate(&s->middle,x,.042569f,.93838f,.039945f,&unused)*1.5f;
    x += m[2]*(x-low(x,&s->treble,.10048f));
    x += m[3]*(x-low(x,&s->presence,.18454f));
    x += m[4]*eq_integrate(&s->depth,x,.006218f,.9944f,.006183f,&unused)*.9f;
    return x;
}

INL float amount(float x) { return x*(.8f+.24f*x); }

INL void controls(Amp *s, const uint8_t *p)
{
    unsigned cold = !s->volume.phase;
    if (!cold && p[0]==s->knob[0] && p[1]==s->knob[1] && p[2]==s->knob[2] &&
             p[3]==s->knob[3] && p[4]==s->knob[4] && p[5]==s->knob[5] &&
             p[6]==s->knob[6]) return;
    unsigned dirty = cold ? 127 : 0;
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
        float b = (v[BASS]-50)*.02f, m = (v[MIDDLE]-50)*.02f;
        float t = (v[TREBLE]-50)*.02f;
        s->mix[0] = amount(b*(1-.18f*m)-.06f*m);
        s->mix[1] = amount(m*(1-.10f*t)-.09f*b-.07f*t);
        s->mix[2] = amount(t*(1-.12f*m)-.05f*b);
        s->mix[3] = amount((v[PRESENCE]-50)*.017f);
        s->mix[4] = amount((v[RESONANCE]-50)*.022f);
        s->eq = b!=0 || m!=0 || t!=0 || v[PRESENCE]!=50 || v[RESONANCE]!=50;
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
        controls(s,p);
        unsigned n = frames>8 ? 8 : frames;
        frames -= n;
        for (; n; --n, pcm+=2) {
            // Keep the 8-frame loop from spilling the entire filter bank
            // to the PI32 stack. Compiler barrier only, no instruction.
            __asm__ volatile("" ::: "memory");
            float x = llfx_mono(pcm)*(1.f/LLFX_FS);
            float y = voicing(s,core(s,x));
            if (s->eq) y = tone(s,y);
            pcm[0] = pcm[1] = llfx_audio_sample(y*llfx_volume_tick(&s->volume)*LLFX_FS);
        }
    }
}
