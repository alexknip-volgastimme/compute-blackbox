// SPDX-License-Identifier: GPL-3.0-only
#include "llfx.h"

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    unsigned *age=state;
    *age+=frames;
    // Model an expensive path triggered by the isolated profiling ramp.
    // The complete route has a different signal and must be tried for real.
    unsigned spins=p[0] || (pcm[0]==pcm[1] && pcm[2]-pcm[0]==273*64 && *age<=frames) ? 140000 : 48;
    if (LLFX_TEST_OVERLOAD==1 && *age>12500) spins=20500;
    if (LLFX_TEST_OVERLOAD==2 && frames==8 && *age>12500) spins=9600;
    // Force an actual missed deadline even with warm code on all four
    // slices of a muted DMA64 trial. DMA8 still takes the cheap path.
    if (LLFX_TEST_OVERLOAD==3 && frames==16 && *age>12500) spins=27000;
    // Four consecutive busy 16-frame slices per 128 frames. Peaks exceed
    // 90% on 16/32/64, but 128 fits and the DMA8 path is cheap.
    if (LLFX_TEST_OVERLOAD==4 && frames==16 && *age>12500 && ((*age-16)&127)<64) spins=18100;
    for (unsigned i=0;i<spins;++i) __asm__ volatile("nop" ::: "memory");
    // Make it possible to spot a trial state leak after publication.
    pcm[0]+=(int32_t)(*age&31);
}
