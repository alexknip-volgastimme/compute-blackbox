// SPDX-License-Identifier: GPL-3.0-only
// One 8-frame suffix may overlap the following prefix. Only the worker
// writes the return bank. Never reuse it, the image or state before completion.
static struct {
    FxInstance *owner, *job;
    uint8_t params[10], split, bank, valid, reset;
    const char *volatile failed;
    int32_t pcm[16];
    volatile unsigned tail_ticks, done;
    unsigned prefix_ticks, quantum_ticks, jobs, misses, balance;
} nam_lane;

static int nam_effect(const FxInstance *inst) { return inst && fx_nam(inst->image); }

static FxInstance *nam_requested(const FxSetup *g)
{
    for (unsigned i=0;i<FX_SLOTS;++i)
        if ((g->enabled & (1u<<i)) && nam_effect(g->slot[i])) return g->slot[i];
    return 0;
}

static void nam_fail(const char *reason)
{
    if (nam_lane.failed) return;
    nam_lane.failed=reason;
#if COMPUTE_HARDLAB
    hl_log(HL_MISS,3,nam_lane.misses+1,1);
#endif
    ++nam_lane.misses;
    nam_lane.valid=0;
#if FM1_CPU1_RECORD
    cpu1_trip=cpu1_snapshot();
    cpu1_trip_reason=reason;
    nam_trip.split=nam_lane.split;
    nam_trip.model=nam_lane.owner->value[0];
    nam_trip.prefix=nam_lane.prefix_ticks;
    nam_trip.suffix=nam_lane.tail_ticks; // Last completed suffix.
    nam_trip.crc=nam_lane.owner->crc;
    nam_trip.jobs=nam_lane.jobs;
#endif
}

static void nam_worker(unsigned ignored)
{
    (void)ignored;
    FxInstance *inst=nam_lane.job;
    unsigned start=fm1_ticks();
    inst->process(inst->state,nam_lane.params,nam_lane.pcm,8);
    nam_lane.tail_ticks=fm1_ticks()-start;
    worker_sync();
    nam_lane.done=1;
    worker_sync();
}

static void nam_detach(void)
{
    nam_lane.owner=0;
    nam_lane.valid=0;
    // A worker still finishing the last suffix pins its instance via fx_reserved.
}

enum { NAM_DMA8_SPLIT=12, NAM_LARGE_SPLIT=14 };

static void nam_process(FxInstance *inst,int32_t *pcm,unsigned frames)
{
    // Back-to-back quanta have only the next prefix for overlap. Give
    // CPU1 a shorter suffix there. DMA8 can use the full inter-IRQ window.
    unsigned floor=frames>8 ? NAM_LARGE_SPLIT : 1;
    if (nam_lane.owner!=inst) {
        // A retired optional analysis job may still own the mailbox.
        if (FX_SPL2 && spl.running) {
            split_reap();
            if (spl.running || worker_busy()) return;
        }
        if (nam_lane.job && !nam_lane.done && worker_busy()) return;
        nam_lane.owner=inst;
        nam_lane.job=0;
        nam_lane.split=frames>8 ? floor : NAM_DMA8_SPLIT;
        nam_lane.failed=0;
        nam_lane.valid=nam_lane.balance=0;
        nam_lane.reset=1;
    }
    if (nam_lane.failed) return;
    for (unsigned f=0;f<frames;f+=8) {
        int32_t *block=pcm+2*f;
        unsigned start=fm1_ticks();
        // Transfer one layer at a time. Moving the boundary towards CPU1
        // is always safe. Take a layer back only after the old suffix exits.
        if (nam_lane.valid && ++nam_lane.balance>=16) {
            unsigned a=nam_lane.prefix_ticks, b=nam_lane.tail_ticks;
            // Charge the rest of the dry route to CPU0, excluding time it
            // spent inside this pipeline waiting for the preceding suffix.
            unsigned quanta=dma.mode ? dma.mode->frames/8 : 1;
            unsigned total=dma_meter.last_service/(quanta ? quanta : 1);
            if (total>nam_lane.quantum_ticks) a+=total-nam_lane.quantum_ticks;
            if (a>b+b/8 && nam_lane.split>floor) --nam_lane.split;
            else if (b>a+a/8 && nam_lane.split<22 && !worker_busy()) ++nam_lane.split;
            nam_lane.balance=0;
        }
        if (nam_lane.split<floor && !worker_busy()) nam_lane.split=floor;
        uint8_t p[]={inst->value[0],inst->value[1],inst->value[2],
                     nam_lane.bank,nam_lane.split,0,nam_lane.reset,12,12,12};
        if (inst->image[33]==7) memcpy(p+7,inst->value+3,3);
        inst->process(inst->state,p,block,8);
        nam_lane.prefix_ticks=fm1_ticks()-start;
        // The previous packet must be ready now. Never poll CPU1 in ALNK.
        if (!worker_online()) { nam_fail(worker_unavailable_reason()); return; }
        if (nam_lane.job && worker_busy()) { nam_fail("NAM suffix timeout"); return; }
        worker_sync();
        if (nam_lane.valid) memcpy(block,nam_lane.pcm,sizeof nam_lane.pcm);
        else memset(block,0,sizeof nam_lane.pcm);
        p[5]=1;
        memcpy(nam_lane.params,p,sizeof p);
        nam_lane.job=inst;
        nam_lane.done=0;
        if (!worker_submit(nam_worker,0)) {
            nam_lane.job=0; // No suffix was accepted.
            nam_fail(worker_online() ? "NAM mailbox busy" : worker_unavailable_reason());
            return;
        }
        nam_lane.bank^=1;
        nam_lane.valid=1;
        nam_lane.reset=0;
        ++nam_lane.jobs;
        nam_lane.quantum_ticks=fm1_ticks()-start;
    }
}
