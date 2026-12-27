// SPDX-License-Identifier: GPL-3.0-only
// X100 analog signal path. Component references are US4584700A, Figs. 2-3.
// See docs/evidence/rockman-dist for the reduced model and calibration assumptions.
#include "drive-common.h"

enum { CLN1, CLN2, EDGE, DIST };
typedef struct { float u, v; } Section;
typedef struct {
    float coupling, emphasis, treble, gate, rail;
    float clean, led, tone, passive;
    Section mid, a, b, c;
} Path;
typedef struct {
    Path z;
    LlfxVolume volume;
    float gain, shelf, pole, gain_target, shelf_target, pole_target, fade;
    unsigned route, key, ramp;
} Rockman;
_Static_assert(sizeof(Rockman)==124, "manifest state size");

INL float section(Section *z, float x, float b0, float b1, float b2, float a1, float a2)
{
    float y = b0*x + z->u;
    z->u = b1*x + z->v - a1*y;
    z->v = b2*x - a2*y;
    return y;
}

// Mean of the clipped linear segment between samples (first-order ADAA).
// Integrate trapezoids only across a knee, including double crossings.
INL float limit(float x, float *history, float v)
{
    float p = *history;
    *history = x;
    float l = x < p ? x : p, h = x < p ? p : x;
    if (l >= v) return v;
    if (h <= -v) return -v;
    if (l >= -v) {
        if (h <= v) return .5f*(h+l);
        return v - .5f*(v-l)*(v-l)/(h-l);
    }
    if (h >= v) return v*(h+l)/(h-l);
    return .5f*(h+v)*(h+v)/(h-l) - v;
}

// Passive R116/117 + C110 and two bridged T feedback networks into
// IC104A's multiple-feedback low-pass. Constant insertion gain folded out.
INL float cabinet(Path *z, float x)
{
    x = .088814f*x + .911186f*low(x,&z->passive,.003407285f);
    x = section(&z->a,x,1.20548722f,-1.94019940f,.75017786f,-1.94535463f,.95050985f);
    x = section(&z->b,x,1.17900113f,.28756125f,-.89143988f,-1.48607053f,.77363178f);
    return section(&z->c,x,.04006794f,.08013589f,.04006794f,-1.67971288f,.83998465f);
}

INL float preamp(Path *z, float x, unsigned mode, float gain)
{
    // AC coupling and C103 pre-emphasis. High output pickups (low trim)
    // get more top. EDGE's extra HF branch is inside the detector loop.
    int dirty = mode >= EDGE;
    x -= low(x,&z->coupling,.0026f);
    float base = low(x,&z->emphasis,dirty ? .305f : .246f);
    float high = x-base;
    x = .22f*base + high;
    if (mode == EDGE) x += .53f*(x-low(x,&z->treble,.116f));
    x = gain*x - .5f*(gain-1.f)*high;

    // IC101B: Q101 is the variable shunt in the lower feedback arm.
    // Approximate channel conductance near pinch-off, with a fixed arm
    // left at maximum reduction. C106 is driven from the limited OUTPUT.
    float channel = 1.f-z->gate;
    float out = limit(x*(2.f + 35.f*channel*channel),&z->rail,3.8f);
    float rect = __builtin_fabsf(out)*(dirty ? 1.14f : .91f) - .48f;
    if (rect > .98f) rect = .98f;
    if (rect > z->gate) z->gate += (dirty ? .060f : .035f)*(rect-z->gate);
    z->gate -= z->gate*(dirty ? .00024f : .00047f);
    return out;
}

void llfx_process(void *state,const uint8_t *parameters,int32_t *pcm,unsigned frames)
{
    Rockman *s = state;
    Path *z = &s->z;
    const uint8_t *p = llfx_parameter_data(parameters);
    unsigned route = p[0] | ((p[0] != CLN2 && p[3]) << 2);
    unsigned key = 1 + p[1] + (p[2]<<8);
    if (key != s->key) {
        s->gain_target = eq_exp2((p[1]-50)*(.16f/6.0206f));
        // Reciprocal shelves. The geometric mean of pole and zero stays
        // at 2.4 kHz for both boost and cut (tan(pi*2400/48000)).
        float root = eq_exp2((p[2]-50)*(.06f/6.0206f));
        float g = .15838444f*root;
        s->pole_target = g/(1.f+g);
        s->shelf_target = root*root-1.f;
        s->ramp = s->key ? 192 : 0;
        if (!s->key) {
            s->gain = s->gain_target;
            s->shelf = s->shelf_target;
            s->pole = s->pole_target;
            s->route = route;
            s->fade = 1.f;
        }
        s->key = key;
    }
    llfx_volume_set(&s->volume,p[4]);
    for (unsigned i=0; i<frames; ++i,pcm+=2) {
        if (s->route != route) {
            s->fade -= 1.f/64;
            if (s->fade <= 0.f) {
                if ((s->route^route)&3) {
                    z->clean = z->led = z->treble = z->tone = 0.f;
                    z->mid = (Section){0};
                }
                z->passive = 0.f;
                z->a = z->b = z->c = (Section){0};
                s->route = route;
            }
        } else if (s->fade < 1.f) s->fade += 1.f/64;
        if (s->ramp) {
            if (--s->ramp) {
                s->gain += .04f*(s->gain_target-s->gain);
                s->shelf += .04f*(s->shelf_target-s->shelf);
                s->pole += .04f*(s->pole_target-s->pole);
            } else {
                s->gain = s->gain_target;
                s->shelf = s->shelf_target;
                s->pole = s->pole_target;
            }
        }
        unsigned mode = s->route&3;
        float x = preamp(z,llfx_pcm_to_volts(llfx_mono(pcm)),mode,s->gain);
        if (mode >= EDGE) {
            // Loaded R112/C108 + R113/C109 feeding IC102A (R114).
            x = section(&z->mid,x,2.54306123f,0.f,-2.54306123f,-1.74938979f,.75998588f);
            x *= (mode == EDGE ? .18f : 1.136f)*(.23f+.77f*s->gain);
            x = -limit(x,&z->led,1.65f)*.136f;
        } else {
            // Match the second half sample of the LED path.
            float a = .5f*(x+z->led);
            z->led = x;
            if (mode == CLN2) {
                // IC104B: R131 in series with (R132 || C117).
                x = -.123f*(a + 5.6f*low(a,&z->clean,.00370645f));
            } else {
                // R111 || C107 feeding the 27k effective load (model).
                x = .43f*(a - .4f*low(a,&z->clean,.08798f));
            }
        }
        x += s->shelf*(x-low(x,&z->tone,s->pole));
        if (s->route&4) x = .5f*cabinet(z,x);
        x *= s->fade*llfx_volume_tick(&s->volume);
        pcm[0] = pcm[1] = llfx_volts_to_pcm(x);
    }
}
