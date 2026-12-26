// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <string.h>
#include "../firmware/core/dma_history.h"

static void append(void)
{
    DmaEntry *e=&dma_log[dma_serial & (DMA_LOG_SIZE-1)];
    e->event.serial=++dma_serial;
    e->prior_key=dma_serial ^ 0x12345678;
}

int main(void)
{
    for (unsigned initial=0;initial<=16;++initial) {
        memset(dma_log,0,sizeof dma_log);
        dma_serial=initial<16 ? 0 : UINT32_MAX-20;
        for (unsigned i=0;i<initial;++i) append();
        DmaHistoryView view;
        DmaEntry expected[DMA_LOG_SIZE];
        dma_history_begin(&view);
        for (unsigned i=0;i<DMA_LOG_SIZE;++i)
            expected[i]=dma_log[(dma_serial+i)&(DMA_LOG_SIZE-1)];
        for (unsigned writes=0;writes<=16;++writes) {
            for (unsigned i=0;i<DMA_LOG_SIZE;++i) {
                const DmaEntry *p=dma_history_page(&view,i);
                if (!i || writes<=i) assert(p && !memcmp(p,&expected[i],sizeof *p));
                else assert(!p);
            }
            append();
        }
    }
}
