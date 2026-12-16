// SPDX-License-Identifier: GPL-3.0-only
// Verify the same mono filter and transitions compiled into the LLFX.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../modules/nam/post_eq.h"

static float run(NamEq *eq,unsigned band,unsigned gain,float hz,int check_start)
{
    uint8_t values[]={12,12,12};
    values[band]=gain;
    const unsigned frames=48000;
    float input=0, output=0;
    for (unsigned block=0;block<frames;block+=8) {
        float head[24]={0};
        int32_t words[24];
        for (unsigned i=0;i<8;++i)
            head[3*i]=sinf((block+i)*(6.28318530718f/48000)*hz);
        memcpy(words,head,sizeof words);
        nam_eq(eq,values,words,0);
        for (unsigned i=0;i<8;++i) {
            float y;
            memcpy(&y,words+3*i,4);
            assert(isfinite(y));
            if (!block && !i && check_start) assert(y==head[0]);
            if (block>=frames/2) {
                input+=head[3*i]*head[3*i];
                output+=y*y;
            }
        }
    }
    return 10.f*log10f(output/input);
}

int main(void)
{
    const float centers[]={120,800,4000};
    for (unsigned band=0;band<3;++band) {
        for (int sign=-1;sign<=1;sign+=2) {
            NamEq eq={0};
            float gain=run(&eq,band,12+12*sign,centers[band],1);
            assert(fabsf(gain-sign*(band==1 ? 12.f : 6.f))<.08f);
            float neutral=run(&eq,band,12,centers[band],0);
            assert(neutral==0.f && !eq.active);
        }
    }
    puts("PASS 120 Hz shelf, 800 Hz bell, 4 kHz shelf and smooth neutral transitions");
}
