// SPDX-License-Identifier: GPL-3.0-or-later
// Reduced stock Interfax HP-1, schematic in Aion FX Particle documentation.
#include "../../../../modules/pedal-effects/input-rolloff.h"

typedef struct {
    float input_lp, coupling, collector, output_dc, tone_lp;
    float low_k, tone_k;
    unsigned filter_key;
    float roll_pole, rolled;
} Percolator;
_Static_assert(sizeof(Percolator)==40, "manifest state size");

// Smooth cutoff and saturation referred to the quiescent collector voltage.
// The small-signal slope is one, with separate rail distances in volts.
INLINE float collector_swing(float drive,float up,float down)
{
    float room=drive>=0.f ? up : down;
    return drive*room/(room+__builtin_fabsf(drive));
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Percolator *s=state;
    unsigned key=1u+p[1]+(p[4]<<8)+(p[7]<<16);
    if (s->filter_key!=key) {
        float low=20.f*exp2_control(p[1]*.05f);
        float dark=1.f-p[4]*.01f;
        float rc=(1500.f+100000.f*dark*dark)*3.3e-9f;
        s->low_k=1.f-exp2_control(-low*.00018884834f);
        s->tone_k=1.f-exp2_control(-1.442695f/(48000.f*rc));
        s->roll_pole=input_rolloff_pole(p[7]);
        s->filter_key=key;
    }
    float gain=p[0]*.01f, bias=.5f;
    float q1_down=.75f+bias*.9f, q1_up=.16f+bias*.32f;
    float q2_up=3.1f+2.6f*bias, q2_down=5.1f-3.3f*bias;
    float knee=p[3]==0 ? .25f : p[3]==1 ? .65f : 1.65f;
    float volume=p[5]*.006f, dry=p[6]*.01f;
    for (unsigned i=0;i<frames;++i,pcm+=2) {
        float x=llfx_mono(pcm)*(1.f/8388608.f);
        x+=s->roll_pole*(s->rolled-x);
        s->rolled=x;
        s->input_lp+=s->low_k*(x-s->input_lp);
        if (p[1]) x-=s->input_lp;
        // Buffered harmonics pot drives the PNP base. Greater base voltage
        // reduces PNP current through the 20k collector load.
        float q1=collector_swing(-18.f*gain*x,q1_up,q1_down);
        // C5 (1 nF) loads the first collector (20k before base loading).
        s->collector+=.75f*(q1-s->collector);
        // C4 couples the PNP collector to the NPN base. The 750k collector
        // return reduces the effective common-emitter gain (91k collector load).
        s->coupling+=.0025f*(s->collector-s->coupling);
        float q2=collector_swing(-32.f*(s->collector-s->coupling),q2_up,q2_down);
        float wet=q2-s->output_dc;
        s->output_dc+=.00416f*wet; // C6 output coupling into the level network
        if (p[3]!=3) {
            float magnitude=__builtin_fabsf(wet);
            // Stock Ge pair has 4k7 in one shunt leg. Its residual slope
            // against the 91k collector load survives above the diode knee.
            float clipped=magnitude*knee/(magnitude+knee);
            if (p[3]==0 && wet>0.f) clipped+=.049f*(magnitude-clipped);
            wet=wet<0.f ? -clipped : clipped;
        }
        s->tone_lp+=s->tone_k*(wet-s->tone_lp);
        float output=s->tone_lp*volume*8388608.f;
        pcm[0]=pcm24(output+dry*pcm[0]);
        pcm[1]=pcm24(output+dry*pcm[1]);
    }
}
