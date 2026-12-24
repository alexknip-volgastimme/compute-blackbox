// SPDX-License-Identifier: GPL-3.0-only
// Triangulum small-signal reduction. See drive-profiler/boosts/circuit.py.
#include "calibration.h"
_Static_assert(LLFX_SAMPLE_RATE == 48000, "48 kHz only");

typedef struct {
    float dc, shelf, x1, x2, y1, y2, hf;
    float t, level, target;
    unsigned key;
} Mesh;
_Static_assert(sizeof(Mesh)==44, "state_bytes");

static inline float glide(float value, float target)
{
    float diff = target-value;
    return __builtin_fabsf(diff)<.00001f ? target : value+.08f*diff;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Mesh *s=state;
    float tight=.02f*((int)p[1]-50);
    if (s->key!=1u+p[0]) {
        // A5K divider, 15% at noon. LEVEL does not change the loop gain.
        float x=.01f*p[0];
        s->target=10.30f*3.f*x/(17.f-14.f*x);
        if (!s->key) {
            s->level=s->target;
            s->t=tight;
        }
        s->key=1u+p[0];
    }
    // C16 = 470 nF * 2^(-t). Interpolate the reduced loop at control rate.
    float t=s->t=glide(s->t,tight);
    float b0=.0241323873f+t*(-.029819401f+t*(-.007972634f+t*(-.001264919f-t*.000204509f)));
    float b1=-.001973933f+t*(-.002286862f+t*(-.0006262715f+t*(-.0002509454f-t*.00013937f)));
    float b2=b1-b0;
    float a1=1.88023754f+t*(-.074531525f+t*(-.025205577f+t*(-.00745192f-t*.002473334f)));
    float a2=-.889342006f+t*(.068442758f+t*(.023051103f+t*(.006520596f+t*.002030802f)));
    float c=-.030662598f+t*(.002716795f+t*(-.000349721f+t*(-.000261308f+t*.000052227f)));
    float end=glide(s->level,s->target);
    float step=(end-s->level)/(float)frames;
    for (unsigned i=0;i<frames;i++,pcm+=2) {
        float v=llfx_pcm_to_volts(llfx_mono(pcm))-s->dc;
        float delta=.00025715175f*v;
        s->dc+=2.f*delta;
        v-=delta;
        float sum=v+s->shelf;
        s->shelf=v+.924427893f*sum;
        float x=v+c*sum;
        float y=b0*x+b1*s->x1+b2*s->x2+a1*s->y1+a2*s->y2;
        s->x2=s->x1; s->x1=x;
        s->y2=s->y1; s->y1=y;
        float out=.83831161f*(x+y)+s->hf;
        s->hf=.922378364f*(x+y)-.760689974f*out;
        s->level+=step;
        pcm[0]=pcm[1]=llfx_volts_to_pcm(out*s->level);
    }
    s->level=end;
}
