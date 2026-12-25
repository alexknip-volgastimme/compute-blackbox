// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "drive-common.h"
#include "megadrive-cal.h"
#define REAL float
#define ZERO 0.f
#define RATE LLFX_SAMPLE_RATE
#define LIMIT(x,l,h) ((x)<(l)?(l):((x)>(h)?(h):(x)))
#include "megadrive-core.h"

// Only the two wipers change the loaded circuit. Let the compiler discard
// the unused input stages of configure() and fold all fixed impedances.
typedef struct {
    float tone, bass, node_t, node_b, direct, fb_t, fb_b;
    float plus_delta, treble_delta, bass_delta, feedback_delta;
    float pass, treble_cap, bass_cap, gyr, feedback;
    float dc, output, previous, level, positive, negative;
    EqHistory mid;
    float a1, a2, mix;
} PedalTone;

INL void pedal_eq(PedalTone *s, unsigned bass, unsigned treble)
{
    Coeff c;
    configure(&c,(uint8_t[]){0,0,treble,bass,100});
    s->tone=c.tone_g;
    s->bass=c.bottom_g;
    s->node_t=c.source*c.tone_share*c.tone_g*c.eq_inv;
    s->node_b=c.source*c.bottom_share*c.bottom_g*c.eq_inv;
    s->direct=c.eq_inv;
    s->fb_t=c.fb_z*(1.f-c.tone_share);
    s->fb_b=c.fb_z*(1.f-c.bottom_share);
    s->plus_delta=c.pos_delta;
    s->treble_delta=c.tone_delta;
    s->bass_delta=c.bass_delta;
    s->feedback_delta=1.f-c.neg_delta;
}

#define MID_G .05240777928f  // tan(pi*800/48000)
INL void pedal_middle(PedalTone *s, int pos)
{
    float a=eq_exp2((pos-50)*(.2f*.0830482024f));
    float k=1.f/(.7f*a);
    s->a1=1.f/(1.f+MID_G*(MID_G+k));
    s->a2=MID_G*s->a1;
    s->mix=k*(a*a-1.f);
}

// Refer the buffer rails back through VOLUME. The capacitor and HF
// history then stay in input volts even during a fade to absolute mute.
INL void pedal_level(PedalTone *s,unsigned pos)
{
    s->level=taper(pos,0.f,V25,V50,V75,1.f);
    float inverse=s->level>0.f ? 1.f/s->level : 1.f/V25;
    s->positive=OUTPOS*inverse;
    s->negative=OUTNEG*inverse;
}

INL float pedal_output(PedalTone *s, float volts)
{
    // All fields read here are independent of the pots, hence constants.
    Coeff c;
    configure(&c,(uint8_t[]){0,0,0,0,100});
    float x=volts-s->dc;
    s->dc+=c.post_hp*x;
    float unused;
    x+=s->mix*eq_integrate(&s->mid,x,MID_G,s->a1,s->a2,&unused);
    float source=c.pass_gain*x+c.pass_memory*s->pass;
    float hist=s->bass_cap-c.gyr_gain*s->gyr;
    float node=s->direct*source+s->node_t*s->treble_cap+s->node_b*hist;
    float treble=s->tone*(node-s->treble_cap);
    float bass=s->bass*(node-hist);
    float fb=s->fb_t*treble+s->fb_b*bass+c.fb_coeff*s->feedback;
    float target=node+fb;
    float eq=LIMIT(target,-ENEG,EPOS);
    if (eq!=target) {
        // Keep both IC1 nodes and the gyrator live through overload.
        float error=eq-target;
        node+=s->plus_delta*error;
        treble+=s->treble_delta*error;
        bass+=s->bass_delta*error;
        fb+=s->feedback_delta*error;
    }
    s->pass+=c.filter_step*(node+c.pass_share*(source-node)-s->pass);
    s->treble_cap+=c.treble_step*treble;
    s->bass_cap+=c.bass_step*bass;
    s->gyr+=c.gyr_step*(bass-s->gyr);
    s->feedback=2.f*fb-s->feedback;
    float out=LIMIT(eq*LEVEL-s->output,-s->negative,s->positive);
    s->output+=c.output_hp*out;
    // Half-rate HF correction fitted against the 96 kHz loaded network.
    float y=out+(HF*.61f)*(s->previous-out);
    s->previous=out;
    return s->level*y;
}
