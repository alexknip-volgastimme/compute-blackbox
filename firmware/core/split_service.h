// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. NOR access uses the same Soft Mute and quiescent worker
// protocol as module loading. The ISR never reads Flash or allocates.
static unsigned split_ir_revision(void)
{
    // A replacement in the same slot must not reuse a previous IR's timing.
    return library.revision;
}

static __attribute__((noinline,minsize)) unsigned split_load_head(unsigned i)
{
    uint8_t head[LIR_HEAD_MAX];
    unsigned rc=store_ir_head(i,head);
    if (!rc) memcpy(spl.ir,head,fx_u32(head+8));
    return rc;
}

// Muted admission may fill an unbound lease. It must leave an existing
// binding intact so the old graph can resume after an unsuccessful trial.
static int split_probe_ir(unsigned slot,unsigned *generation)
{
    if (!store_ready || !spl.ir || (spl.buffers && !split_full_ir())) return 0;
    for (unsigned i=0;i<STORE_SLOTS;++i) {
        const StoreEntry *entry=&library.entries[i];
        if (entry->kind!=STORE_IR || entry->id!=slot+1 || store_damaged[i]) continue;
        if (spl.bound && (spl.ir_slot!=slot || spl.ir_generation!=entry->generation)) return 0;
        if (!spl.bound && (spl.buffers ? store_file(i,spl.ir,NULL) : split_load_head(i))) return 0;
        *generation=entry->generation;
        return 1;
    }
    return 0;
}

static __attribute__((noinline,minsize)) unsigned split_expand_ir(unsigned i,uint8_t *ir)
{
    // The full lease can reclaim the compact one. Save the head while the
    // stream is parked so even a partial NOR read can be rolled back.
    uint8_t head[LIR_HEAD_MAX];
    if (spl.bound) memcpy(head,spl.ir,fx_u32(spl.ir+8));
    unsigned rc=store_file(i,ir,0);
    if (rc && spl.bound) memcpy(spl.ir,head,fx_u32(head+8));
    return rc;
}

static void split_shrink_ir(void)
{
    uint8_t *head=spl.ir;
    if (split_full_ir()) {
        // Keep the remaining lease at the high end. The ISR can continue
        // reading the old, immutable head until we publish the new pointer.
        head=(uint8_t *)spl.buffers+sizeof(SplitBuffers)-LIR_HEAD_MAX;
        if (spl.bound) {
            unsigned bytes=fx_u32(spl.ir+8);
            unsigned keep=split_ir_head_bytes(fx_u32(spl.ir+16));
            uint8_t *footer=spl.ir+bytes-4;
            uint32_t crc=fx_u32(footer);
            // Some full IR sizes put the old footer inside the new prefix.
            if (footer>=head && footer<head+keep-4)
                head=(uint8_t *)((uintptr_t)(footer-LIR_HEAD_MAX)&~(uintptr_t)15);
            memcpy(head,spl.ir,keep-4);
            split_compact_ir(head,keep,crc);
        }
    }
    fm1_irq_off();
    spl.ir=head;
    spl.buffers=0;
    fm1_irq_on();
}

static int split_reclaim_ir(const FxSetup *next)
{
    // Keep an eligible Long IR resident until either arena needs its space.
    // A route with NAM cannot use Long; the published Short head is unchanged.
    if (!split_full_ir() || spl.running || spl.long_on || (spl.resident&SPL_FULL_IR) ||
        (!(spl.resident&SPL_NAM) && !nam_requested(next))) return 0;
    split_shrink_ir();
    return 1;
}

// Audio is parked and CPU1 idle. An unfinished read never replaces the
// last validated response.
static unsigned split_load_ir(unsigned i,unsigned slot,SplitBuffers *buffers,uint8_t *stage)
{
    const StoreEntry *entry=&library.entries[i];
    int same=spl.bound && spl.ir_slot==slot && spl.ir_generation==entry->generation;
    unsigned rc;
    if (buffers) {
        uint8_t *ir=buffers->ir;
        if (stage) rc=store_file(i,stage,0);
        else rc=split_expand_ir(i,ir);
        if (!rc) {
            if (stage && stage!=ir) memcpy(ir,stage,entry->size);
            spl.ir=ir;
            spl.buffers=buffers;
        }
    } else rc=split_load_head(i);
    if (!rc) {
        spl.ir_slot=slot;
        spl.ir_generation=entry->generation;
        spl.bound=1;
        store_damaged[i]=0;
        if (!same) {
            split_epoch();
            budget_changed|=1;
        }
    } else if (rc==FX_DAMAGED) store_damaged[i]=1;
    return rc;
}

// One optional phased worker. An enabled SPL1 retains its existing IR
// binding. Otherwise the first requesting head wins. All heads keep running.
static FxInstance *split_candidate(const FxSetup *graph,unsigned slots,unsigned services,
                                   const FxInstance *wet_owner)
{
    FxInstance *candidate=NULL;
    for (;slots;slots&=slots-1) {
        FxInstance *i=graph->slot[__builtin_ctz(slots)];
        if (!split_effect(i)) continue;
        if (!fx_exchange(i->image)) return i;
        unsigned mode=fx_get(i,split_desc(i)[13]);
        if (graph==&fx_live && mode!=i->blocked_mode) i->blocked_mode=0;
        if (!candidate && mode && mode!=i->blocked_mode &&
            (!wet_owner || wet_owner->image[60]<=i->image[60])) candidate=i;
    }
    return candidate && !(services&LOAD_REAMP) && !nam_requested(graph) ? candidate : NULL;
}

static void split_service(void)
{
    static FxInstance *target;
    static uint8_t target_slot, entry, selected_slot;
    static uint16_t retry_ms;
    static uint32_t revision, failed_at;
    _Static_assert(STORE_SLOTS<=UINT8_MAX,"IR directory index");
    FxInstance *inst=spl.owner;
    if (FX_SPL2 && (spl.candidates || (inst && fx_exchange(inst->image)))) {
        FxInstance *next=inst && !fx_exchange(inst->image) ? inst :
            split_candidate(&fx_live,spl.candidates,adaptive_services,wet.owner);
        if (inst!=next) {
            fm1_irq_off();
            split_commit(next,spl.resident,0);
            fm1_irq_on();
            inst=next;
        }
    }
    int nam_active=(spl.resident&SPL_NAM)!=0;
    if (!inst && !spl.state && !spl.job_owner && (spl.resident || !spl.buffers)) { target=0; return; }

    fm1_irq_off();
    split_collect();
    fm1_irq_on();
    if (!inst) { target=0; return; }

    const uint8_t *d=split_desc(inst);
    unsigned want;
    if (fx_exchange(inst->image)) {
        target=0;
        want=fx_get(inst,d[13]);
        if (spl.long_on && (spl.strikes>=3 || spl.late_phases>=3)) {
            inst->blocked_mode=spl.long_on;
            adaptive_notice("CPU1: split deadline");
        }
        if (!worker_online() || want==inst->blocked_mode)
            want=0;
        goto publish;
    }
    unsigned slot=fx_get(inst,d[12]);
    if (!store_ready) { target=0; return; }
    // Cache the directory lookup only. The resident slot/generation below is
    // published by split_load_ir after a complete, validated read.
    if (target!=inst || target_slot!=slot || revision!=library.revision) {
        target=inst;
        target_slot=slot;
        revision=library.revision;
        retry_ms=0;
        for (entry=0;entry<STORE_SLOTS;++entry)
            if (library.entries[entry].kind==STORE_IR && library.entries[entry].id==slot+1 && !store_damaged[entry]) break;
        selected_slot=slot;
        if (entry==STORE_SLOTS) {
            // The descriptor limits the valid resource IDs. Choose the lowest
            // available slot, independent of the directory's physical order.
            FxControl control=fx_control(inst->image,d[12]);
            unsigned best=control.max+1;
            for (unsigned i=0;i<STORE_SLOTS;++i) {
                const StoreEntry *candidate=&library.entries[i];
                if (candidate->kind!=STORE_IR || !candidate->id || store_damaged[i]) continue;
                unsigned n=candidate->id-1;
                if (n>=control.min && n<best && (n-control.min)%control.step==0) {
                    best=n;
                    entry=i;
                }
            }
            if (entry<STORE_SLOTS) selected_slot=best;
        }
        if (entry==STORE_SLOTS) {
            fm1_irq_off();
            if (spl.bound) split_epoch();
            spl.bound=spl.long_on=0;
            fm1_irq_on();
            adaptive_notice("CAB IR missing");
        }
    }
    int retry=!retry_ms || fm1_ticks()-failed_at>=retry_ms*(1000u*FM1_TICKS_PER_US);
    SplitBuffers *buffers=spl.buffers;
    int long_ir=fx_get(inst,d[13]) && !nam_active && worker_online();
    if (entry<STORE_SLOTS && long_ir && !buffers && retry) {
        uint8_t *room=fx_find_room_except(&fx_live,sizeof(SplitBuffers),1,1,spl.ir);
        if (!room) room=fx_find_room_except(&fx_live,sizeof(SplitBuffers),0,1,spl.ir);
        if (room) buffers=(SplitBuffers *)room;
        else {
            fm1_irq_off();
            fx_put(inst->image,inst->value,d[13],0);
            fm1_irq_on();
            adaptive_notice("CAB short: DSP RAM");
        }
    }
    if (entry<STORE_SLOTS && (!spl.bound || (buffers && !split_full_ir()) || selected_slot!=slot ||
        spl.ir_slot!=selected_slot || spl.ir_generation!=library.entries[entry].generation) && retry) {
        uint8_t *stage=NULL;
        if (buffers && split_full_ir() && spl.bound) {
            unsigned bytes=library.entries[entry].size;
            stage=fx_room(&fx_live,bytes,0);
            if (!stage) stage=fx_room(&fx_live,bytes,1);
        } else if (buffers && !spl.bound) stage=buffers->ir;
        int mode=-2;
        unsigned rc=FX_STATE_RAM;
        if (!buffers || !split_full_ir() || !spl.bound || stage) {
            mode=park_preset_audio();
            rc=FX_AUDIO_BUSY;
        }
        if (mode!=-2) {
            split_reap();
            rc=split_load_ir(entry,selected_slot,buffers,stage);
            if (!rc && selected_slot!=slot) {
                // Commit only a fully validated resource, with audio parked.
                fx_put(inst->image,inst->value,d[12],selected_slot);
                slot=selected_slot;
                target_slot=slot;
            }
        }
        if (rc) {
            adaptive_notice(rc==FX_AUDIO_BUSY ? "CAB IR busy" :
                            rc==FX_STATE_RAM ? "CAB IR: DSP RAM" : "CAB IR load failed");
            if (rc==FX_STATE_RAM && spl.bound && spl.ir_slot!=slot) {
                fm1_irq_off();
                fx_put(inst->image,inst->value,d[12],spl.ir_slot);
                fm1_irq_on();
                slot=spl.ir_slot;
                target=0;
            }
            failed_at=fm1_ticks();
            if (retry_ms<8000) retry_ms=retry_ms ? 2*retry_ms : 250;
            // A structurally invalid file needs replacement or reselection.
            // Avoid periodically muting a working chain to reread it.
            if (rc==FX_DAMAGED) {
                entry=STORE_SLOTS;
                target=0; // Select another available resource on the next pass.
            }
        } else retry_ms=0;
        if (mode!=-2 && !store_resume_audio(mode)) adaptive_notice(audio_stop_reason);
    }

    want=fx_get(inst,d[13]) && spl.bound && spl.ir_slot==slot;
    if (want && nam_active) {
        fm1_irq_off();
        fx_put(inst->image,inst->value,d[13],0);
        fm1_irq_on();
        adaptive_notice("Long CAB: NAM active");
        want=0;
    }
    if (want && (!worker_online() || spl.strikes>=3 || spl.late_phases>=3)) {
        adaptive_notice(worker_online() ? "CAB short: deadline" : "CAB short: CPU1 off");
        fm1_irq_off();
        fx_put(inst->image,inst->value,d[13],0);
        fm1_irq_on();
        want=0;
    }
    if (!split_full_ir()) want=0;
publish:
    if (want==spl.long_on) return;
    if (spl.long_on) {
        fm1_irq_off();
        split_tail_epoch();
        spl.long_on=0;
        split_collect();
        fm1_irq_on();
    }
    if (!want || spl.running) return;
    int exchange=fx_exchange(inst->image);
    unsigned size=exchange ? split_lease(inst->image,d) : fx_u32(d+4);
    uint8_t *state=fx_room(&fx_live,size,1);
    // A large delay line can fill the state arena. A phased job may
    // borrow spare image RAM, and remains pinned there until CPU1 is done.
    if (!state) state=fx_find_room(&fx_live,size,0,1);
    if (!exchange && state) {
        // Pin the larger allocation first. The smaller I/O banks can use
        // the other arena when only one span can fit the tail state.
        spl.state=state;
        spl.state_size=size;
        uint8_t *room=fx_find_room(&fx_live,sizeof(SplitWork),1,1);
        if (!room) room=fx_find_room(&fx_live,sizeof(SplitWork),0,1);
        if (room) spl.work=(SplitWork *)room;
        else {
            spl.state=NULL;
            spl.state_size=0;
            state=NULL;
        }
    }
    if (!state) {
        if (exchange) {
            inst->blocked_mode=want;
            adaptive_notice("CPU1: split RAM");
            return;
        }
        fm1_irq_off();
        fx_put(inst->image,inst->value,d[13],0);
        fm1_irq_on();
        adaptive_notice("CAB short: DSP RAM");
        return;
    }
    memset(state,0,size);
    fm1_irq_off();
    split_tail_epoch();
    spl.state=state;
    spl.state_size=size;
    spl.long_on=want;
    fm1_irq_on();
}
