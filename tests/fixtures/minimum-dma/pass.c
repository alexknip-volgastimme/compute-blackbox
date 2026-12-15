// SPDX-License-Identifier: GPL-3.0-only
#include "llfx.h"

void llfx_process(void *state,const uint8_t *p,int32_t *pcm,unsigned frames)
{
    (void)p;
    (void)pcm;
    *(uint32_t *)state+=frames;
}
