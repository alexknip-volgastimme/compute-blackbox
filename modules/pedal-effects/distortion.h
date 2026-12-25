// SPDX-License-Identifier: GPL-3.0-only
// Compile once per drive. Each core supplies pedal_gain and pedal_drive.
#include "pedal-output.h"
typedef struct {
    Amp pre;
    PedalTone tone;
    float boost;
} Pedal;
_Static_assert(sizeof(Pedal)==PEDAL_BYTES,"manifest state");

static __attribute__((noinline)) void pedal_controls(Pedal *s,const uint8_t *p)
{
    Amp *a=&s->pre;
    unsigned dirty=a->ready ? 0 : (1u<<KNOBS)-1;
    uint8_t *v=a->knob;
#ifdef __clang__
#pragma clang loop unroll(disable)
#endif
    for (unsigned i=0;i<KNOBS;++i) {
        int delta=(p[i]>100 ? 100 : p[i])-v[i];
        if (!delta) continue;
        v[i]+=a->ready ? LIMIT(delta,-KNOB_STEP,KNOB_STEP) : delta;
        dirty|=1u<<i;
    }
    if (dirty&(1u<<GAIN)) pedal_gain(a,v[GAIN]);
    if (dirty&(1u<<BOOST)) s->boost=pedal_boost(v[BOOST]);
    if (dirty&(1u<<MIDDLE)) pedal_middle(&s->tone,v[MIDDLE]);
    if (dirty&((1u<<BASS)|(1u<<TREBLE))) pedal_eq(&s->tone,v[BASS],v[TREBLE]);
    if (dirty&(1u<<VOLUME)) pedal_level(&s->tone,v[VOLUME]);
    a->ready=1;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Pedal *s=state;
    while (frames) {
        if (!s->pre.ready || !unchanged(s->pre.knob,p,KNOBS)) pedal_controls(s,p);
        unsigned n=frames>8 ? 8 : frames;
        frames-=n;
        for (;n;--n,pcm+=2) {
            __asm__ volatile("" ::: "memory");
            float tap=pedal_drive(&s->pre,llfx_mono(pcm),s->boost);
            pcm[0]=pcm[1]=llfx_volts_to_pcm(pedal_output(&s->tone,tap));
        }
    }
}
