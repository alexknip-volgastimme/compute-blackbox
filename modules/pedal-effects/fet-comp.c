// SPDX-License-Identifier: GPL-3.0-or-later
// FET COMP: feed-forward, peak-linked guitar dynamics. 48 kHz, no delay.
#include "dsp.h"

typedef struct {
    float hp_l, hp_r, reduction, memory;
    float threshold, threshold_target, makeup, makeup_target;
    float attack, release, enable, enable_target;
    float mix;
    uint32_t settings;
} FetComp;
_Static_assert(sizeof(FetComp)==56, "manifest state size");

// log2(x) for normal positive floats. Mantissa cubic, exact at powers of two.
INLINE float log2_peak(float x)
{
    union { float f; uint32_t u; } v = {x};
    int e = (int)((v.u >> 23) & 255u) - 127;
    v.u = (v.u & 0x7fffffu) | 0x3f800000u;
    float t = v.f - 1.f;
    return (float)e + t + t*(1.f-t)*(.438f-.137f*t);
}

// Gain reduction in octaves, 4:1 above a 3 dB soft knee.
INLINE float curve(float over)
{
    const float half = .249144607f; // 1.5 dB / 6.0206
    if (over <= -half) return 0.f;
    if (over >= half) return .75f*over;
    float a=over+half;
    return (.75f/(4.f*half))*a*a;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    FetComp *s=state;
    unsigned comp=p[0], a=p[1], r=p[2], vol=p[3];
    float mix_target=.01f*p[4];
    uint32_t key=1u+comp+(a<<8)+(r<<16)+(vol<<24);
    if (key!=s->settings) {
        // Stronger COMP range: -24 dBFS at 25%, -48 dBFS at 100%.
        float db = comp<=25 ? -.96f*comp :
                   comp<=75 ? -24.f-.32f*(comp-25) :
                   -40.f-.32f*(comp-75);
        s->threshold_target=db*.166096405f;
        s->enable_target=comp ? 1.f : 0.f;
        // Static compensation at -18 dBFS peak; not a second AGC.
        float makeup = comp ? .75f*curve(-18.f*.166096405f-s->threshold_target) : 0.f;
        s->makeup_target=(!comp && vol==18) ? 1.f : exp2_control(makeup+((int)vol-18)*.166096405f);
        float at=.05f*exp2_control(a*.086438562f);
        float rt=50.f*exp2_control(r*.04f);
        // exact one-pole time constant, including the sub-ms attack range.
        s->attack=1.f-exp2_control(-.0300561467f/at);
        s->release=1.f-exp2_control(-.0300561467f/rt);
        if (!s->settings) {
            s->threshold=s->threshold_target;
            s->enable=s->enable_target;
            s->makeup=s->makeup_target;
            s->mix=mix_target;
        }
        s->settings=key;
    }
    float hl=s->hp_l, hr=s->hp_r, gr=s->reduction, mem=s->memory;
    float th=s->threshold, en=s->enable, mk=s->makeup;
    float mix=s->mix;
    for (unsigned i=0;i<frames;++i,pcm+=2) {
        // Smooth knob edits at audio rate, not per DMA block.
        if (mix!=mix_target) {
            float delta=mix_target-mix;
            mix=__builtin_fabsf(delta)<.00005f ? mix_target : mix+.004158f*delta;
        }
        th+=(s->threshold_target-th)*.004158f;
        en+=(s->enable_target-en)*.004158f;
        mk+=(s->makeup_target-mk)*.004158f;
        if (__builtin_fabsf(s->enable_target-en)<.00001f) en=s->enable_target;
        // The float smoother can stall about 1.5e-5 above unity; use a
        // relative snap tolerance safely below audibility but above one ULP/k.
        if (__builtin_fabsf(s->makeup_target-mk)<.0001f*s->makeup_target) mk=s->makeup_target;
        float l=pcm[0]*(1.f/8388608.f), rch=pcm[1]*(1.f/8388608.f);
        // 35 Hz first-order HPF on each sidechain only; stereo gain is linked.
        float sl=l-hl, sr=rch-hr;
        hl+=.004570f*sl; hr+=.004570f*sr;
        sl=__builtin_fabsf(sl); sr=__builtin_fabsf(sr);
        float peak=sl>sr ? sl : sr;
        float target=peak>.000001f && en>0.f ? curve(log2_peak(peak)-th) : 0.f;
        // Long, deep compression charges a 180 ms memory, slowing release
        // continuously toward 2.5 times the knob setting.
        mem+=(gr-mem)*.000115734f;
        float weight=mem*.5017167f; // 12 dB reaches the slow end
        if (weight>1.f) weight=1.f;
        float k=target>gr ? s->attack : s->release*(1.f-.6f*weight);
        gr+=(target-gr)*k;
        if (gr<.000001f || en==0.f) gr=0.f;
        // Fade out applied reduction, not only its target, on COMP=0.
        // Explicit neutral path preserves all integer guard bits.
        float gain;
        if (!comp && vol==18 && en==0.f && __builtin_fabsf(mk-1.f)<.00001f) {
            mk=1.f; gr=0.f; mem=0.f;
            gain=1.f;
        } else {
            gain=gr>0.f && en>0.f ? exp2_control(-gr*en)*mk : mk;
        }
        // Like TOMMY, add the dry input independently of the wet volume.
        // Both paths use the same sample, so sum the gains before scaling.
        gain+=mix;
        if (gain!=1.f) {
            pcm[0]=pcm24(pcm[0]*gain);
            pcm[1]=pcm24(pcm[1]*gain);
        }
    }
    s->hp_l=hl; s->hp_r=hr; s->reduction=gr; s->memory=mem;
    s->threshold=th; s->enable=en; s->makeup=mk; s->mix=mix;
}
