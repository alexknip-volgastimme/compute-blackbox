// SPDX-License-Identifier: GPL-3.0-only
// BOSS MD-2. Session 01, mechanical controls and UCX prior calibration.
#include "calibration.h"
#include "megadrive-cal.h"
#define REAL float
#define ZERO 0.f
#define LIMIT(x,l,h) ((x)<(l)?(l):((x)>(h)?(h):(x)))
#include "megadrive-core.h"

typedef struct {
    Coeff c;
    Memory m;
    float in[7], mid_history[7], delay[3];
    unsigned key, level_key;
} Digital;
_Static_assert(sizeof(Digital)==392,"manifest state size");

// 15 tap half-band FIR at 96 kHz. Only the fractional polyphase branch.
INLINE float halfway(float *h,float x)
{
    float y=.62403951f*(h[2]+h[3])-.16664168f*(h[1]+h[4])
           +.06176405f*(h[0]+h[5])-.01916188f*(x+h[6]);
    h[6]=h[5]; h[5]=h[4]; h[4]=h[3]; h[3]=h[2];
    h[2]=h[1]; h[1]=h[0]; h[0]=x;
    return y;
}

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    Digital *s=state;
    unsigned key=1u+p[0]+(p[1]<<7)+(p[2]<<14)+((unsigned)p[3]<<21);
    if(s->key!=key || s->level_key!=p[4]){
        configure(&s->c,p);
        s->key=key;
        s->level_key=p[4];
    }
    // Each stage owns independent history. Run one stage over up to eight
    // frames so the target can keep its hot coefficients in registers.
    float scratch[16];
    while (frames) {
        unsigned n = frames > 8 ? 8 : frames;
        for (unsigned i = 0; i < n; ++i) {
            float x = llfx_pcm_to_volts(llfx_mono(pcm + 2*i));
            scratch[2*i] = s->in[3];
            scratch[2*i+1] = halfway(s->in, x);
        }
        for (unsigned i = 0; i < 2*n; ++i)
            scratch[i] = boost_stage(&s->m, &s->c, scratch[i]);
        for (unsigned i = 0; i < 2*n; ++i)
            scratch[i] = dist_stage(&s->m, &s->c, scratch[i]);
        for (unsigned i = 0; i < 2*n; ++i)
            scratch[i] = pair_stage(&s->m, &s->c, scratch[i]);
        for (unsigned i = 0; i < 2*n; ++i)
            scratch[i] = tone_stage(&s->m, &s->c, scratch[i]);

        for (unsigned i = 0; i < n; ++i, pcm += 2) {
            float y = .5f*(s->delay[2]+halfway(s->mid_history, scratch[2*i+1]));
            s->delay[2] = s->delay[1];
            s->delay[1] = s->delay[0];
            s->delay[0] = scratch[2*i];
            pcm[0] = pcm[1] = llfx_volts_to_pcm(y);
        }
        frames -= n;
    }
}
