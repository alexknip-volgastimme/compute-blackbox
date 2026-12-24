// SPDX-License-Identifier: GPL-3.0-only
#include "../ble/radio.h"
#if !COMPUTE_SCALE_TRACE
// Preserve the 0.8.1 NOINIT DMA cookie address across upgrade and rollback.
static uint32_t scale_reserved[15] __attribute__((used,section(".scale.reserved")));
#endif
// CPU0 ALNK owns the window. Each SDK callback replaces it before pairing.
static volatile unsigned dma_window;
enum { DMA_ARENA=1, DMA_CALLBACK, DMA_PAIR, DMA_ENTRY, DMA_CURSOR, DMA_WET };
typedef struct {
    uint32_t boot, reason, rx, tx, count, offset, room, window, completed, in_slice;
    uint32_t stack_free[4]; // consecutive marked bytes from each usable floor
} DmaReport;
static volatile struct {
    uint32_t magic;
    DmaReport data;
} dma_history __attribute__((section(".dma.history")));

extern uint32_t _ustack_top[];
#define DMA_HISTORY_MAGIC 0x444d4131u

static void dma_mark_stack(volatile uint32_t *p, volatile uint32_t *end)
{
    while (p<end) *p++=FM1_CPU1_MARK;
}

static unsigned dma_stack_free(volatile uint32_t *p, volatile uint32_t *end)
{
    unsigned bytes=0;
    while (p<end && *p++==FM1_CPU1_MARK) bytes+=4;
    return bytes;
}

static void dma_stack_read(uint32_t out[4])
{
    out[0]=dma_stack_free((uint32_t *)_ustack_lo,_ustack_top);
    out[1]=dma_stack_free((uint32_t *)_sstack_lo,(uint32_t *)_sstack_top);
    out[2]=dma_stack_free(fm1_cpu1_ustack+64,fm1_cpu1_ustack+FM1_CPU1_USTACK_WORDS);
    out[3]=dma_stack_free(fm1_cpu1_ustack+FM1_CPU1_USTACK_WORDS,fm1_cpu1_sstack_top);
}

// Before BSS clear, with CPU1 held, save the previous session's stack evidence.
// The reset loader and this prologue may themselves have touched the old stacks.
static void dma_diag_boot(unsigned reset)
{
    if (dma_history.magic!=DMA_HISTORY_MAGIC || (reset&1u && !(reset&0x44u))) {
        dma_history.data.boot=0;
        dma_history.magic=DMA_HISTORY_MAGIC;
    } else if (dma_history.data.boot && dma_history.data.boot==exception_log.boot-1) {
        uint32_t free_bytes[4];
        dma_stack_read(free_bytes);
        for (unsigned i=0;i<4;i++) dma_history.data.stack_free[i]=free_bytes[i];
    }
    // crt0 selected the user stack, IRQs are still masked. Paint below our
    // frame only. Keep the marking loop in this frame (no intervening call).
    uintptr_t sp;
    __asm__ volatile("%0 = sp" : "=r"(sp));
    for (volatile uint32_t *p=(uint32_t *)_ustack_lo;(uintptr_t)p<sp && p<_ustack_top;p++)
        *p=FM1_CPU1_MARK;
    for (volatile uint32_t *p=(uint32_t *)_sstack_lo;p<(uint32_t *)_sstack_top;p++) {
        if (sp>=(uintptr_t)_sstack_lo && (uintptr_t)p>=sp) break;
        *p=FM1_CPU1_MARK;
    }
}

static void dma_diag_begin(void)
{
    dma_history.data=(DmaReport){.boot=exception_log.boot};
}

static int dma_diag_active(void)
{
    return bt_active_cookie==BT_ACTIVE_COOKIE && dma_history.data.boot==exception_log.boot &&
           !dma_history.data.reason;
}

static unsigned dma_reject(unsigned reason,const void *rx,const void *tx,unsigned count,
                           unsigned offset,unsigned room)
{
    if (dma_diag_active()) {
        dma_history.data.rx=(uintptr_t)rx;
        dma_history.data.tx=(uintptr_t)tx;
        dma_history.data.count=count;
        dma_history.data.offset=offset;
        dma_history.data.room=room;
        if (reason!=DMA_ARENA) dma_history.data.window=dma_window;
        __asm__ volatile("csync" ::: "memory");
        dma_history.data.reason=reason;
        __asm__ volatile("csync" ::: "memory");
    }
    return 0;
}

void dma_input_rejected(unsigned dir,int32_t *half,int bytes)
{
    dma_reject(DMA_CALLBACK,dir==RX ? half : 0,dir==TX ? half : 0,bytes,0,0);
}

void dma_pair_rejected(const int32_t *rx,const int32_t *tx,unsigned words)
{
    dma_reject(DMA_PAIR,rx,tx,words,0,0);
}
