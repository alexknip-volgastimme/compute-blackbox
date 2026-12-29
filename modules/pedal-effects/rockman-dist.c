// SPDX-License-Identifier: GPL-3.0-only
#include "rockman-core.h"

void llfx_process(void *state,const uint8_t *parameters,int32_t *pcm,unsigned frames)
{
    Rockman *s = state;
    const uint8_t *p = llfx_parameter_data(parameters);
    unsigned route = p[0] | ((p[0] != CLN2 && p[3]) << 2);
    rockman_controls(s,p,route);
    llfx_volume_set(&s->volume,p[4]);
    for (unsigned i=0; i<frames; ++i,pcm+=2) {
        float x = rockman_sample(s,route,llfx_mono(pcm));
        x *= s->fade*llfx_volume_tick(&s->volume);
        pcm[0] = pcm[1] = llfx_volts_to_pcm(x);
    }
}
