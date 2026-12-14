// SPDX-License-Identifier: GPL-3.0-only
#include "llfx.h"

// Synthetic cost only. Arm on actual silence, not isolated admission input.
// Latch at the first nonzero sample so changing DMA cannot end the overload.
void llfx_process(void *state,const uint8_t *params,int32_t *pcm,unsigned frames)
{
    unsigned *quiet=state;
    if (*quiet<=4096) {
        for (unsigned i=0;i<frames*2;++i) {
            if (!pcm[i]) {
                if (*quiet<4096) ++*quiet;
            } else {
                *quiet=*quiet==4096 ? 4097 : 0;
                break;
            }
        }
    }
    if (*quiet>4096)
        for (unsigned i=0;i<11000;++i) __asm__ volatile ("nop" ::: "memory");
}
