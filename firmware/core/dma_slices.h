// SPDX-License-Identifier: GPL-3.0-only
// Keep the checked slice outside the loop frame. Reconstruct both pointers
// from the physical banks on every call, even after returning from LLFX.
static __attribute__((noinline)) unsigned dma_slice(Master *m,unsigned offset,unsigned expected_window)
{
    unsigned window=dma_window;
    unsigned words=(window & 0xffffu)>>2;
    if ((window>>16)!=(~window & 0xffffu) || window!=expected_window || words>SLOTS*MAX_FRAMES ||
        (words|offset)&1u || offset>=words)
        return dma_reject(DMA_CURSOR,0,0,words,offset,0);

    unsigned room=wet_slice_room();
    if (!room) return dma_reject(DMA_WET,0,0,words,offset,room);
    unsigned frames=(words-offset)/SLOTS;
    if (frames>EFFECT_FRAMES) frames=EFFECT_FRAMES;
    if (frames>room) frames=room;
    int32_t *rx=jl_heap+(3-(window&1u))*words+offset;
    int32_t *tx=jl_heap+(1-((window>>1)&1u))*words+offset;
    if (dma_diag_active()) {
        dma_history.data.window=window;
        dma_history.data.in_slice=offset+1;
    }
    if (admission_frame) admission_slice(m,tx,frames);
#if COMPUTE_HARDLAB
    else if (hl_state==HL_RUN && hl_length) {
        unsigned before=fm1_ticks();
        const int32_t *signal=hl_source(frames);
        hl.signal_ticks+=fm1_ticks()-before;
        m3_slice(m,signal,tx,frames*SLOTS);
    }
#endif
    else m3_slice(m,rx,tx,frames*SLOTS);
    return frames*SLOTS;
}

int m3_dma_transfer(Master *m,const int32_t *rx,int32_t *tx,unsigned words)
{
    unsigned window=dma_window;
    if ((window>>16)!=(~window & 0xffffu) || words!=((window & 0xffffu)>>2) ||
        !words || words>SLOTS*MAX_FRAMES || (words&1u) ||
        rx!=jl_heap+(3-(window&1u))*words || tx!=jl_heap+(1-((window>>1)&1u))*words)
        return dma_reject(DMA_ENTRY,rx,tx,words,0,0);

    for (unsigned offset=0;offset!=words;) {
        unsigned n=dma_slice(m,offset,window);
        if (!n) return 0;
        if (offset>=words || n>words-offset || n>EFFECT_FRAMES*SLOTS || (n&1u))
            return dma_reject(DMA_CURSOR,0,0,words,offset,n);
        offset+=n;
    }
    if (dma_diag_active()) {
        dma_history.data.in_slice=0;
        ++dma_history.data.completed;
    }
    return 1;
}
