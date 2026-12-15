// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. NOR access uses the same Soft Mute and quiescent worker
// protocol as module loading. The ISR never reads Flash or allocates.
// Audio is parked and CPU1 idle. Stage replacements in unused SRAM when
// possible so an I/O failure leaves the last validated response playable.
static unsigned split_load_ir(unsigned i, unsigned slot)
{
    const StoreEntry *entry=&library.entries[i];
    uint8_t *ir=spl.buffers->ir;
    uint8_t *stage=spl.bound ? fx_room(&fx_live,entry->size,0) : 0;
    unsigned rc=store_file(i,stage ? stage : ir,0);
    if (!rc) {
        if (stage) memcpy(ir,stage,entry->size);
        spl.ir_slot=slot;
        spl.ir_generation=entry->generation;
        spl.bound=1;
        store_damaged[i]=0;
    } else {
        if (rc==FX_DAMAGED) store_damaged[i]=1;
        // A direct read may have overwritten part of the only resident IR.
        if (!stage) spl.bound=spl.long_on=0;
    }
    split_epoch();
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
    if (entry<STORE_SLOTS && (!spl.bound || selected_slot!=slot || spl.ir_slot!=selected_slot || spl.ir_generation!=library.entries[entry].generation) &&
        (!retry_ms || fm1_ticks()-failed_at>=retry_ms*(1000u*FM1_TICKS_PER_US))) {
        int mode=park_preset_audio();
        unsigned rc=FX_AUDIO_BUSY;
        if (mode!=-2) {
            split_reap();
            rc=split_load_ir(entry,selected_slot);
            if (!rc && selected_slot!=slot) {
                // Commit only a fully validated resource, with audio parked.
                fx_put(inst->image,inst->value,d[12],selected_slot);
                slot=selected_slot;
                target_slot=slot;
            }
        }
        if (rc) {
            adaptive_notice(rc==FX_AUDIO_BUSY ? "CAB IR busy" : "CAB IR load failed");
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
    if (want && nam_requested(&fx_live)) {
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
    unsigned size=fx_exchange(inst->image) ? split_lease(inst->image,d) : fx_u32(d+4);
    uint8_t *state=fx_room(&fx_live,size,1);
    // A large delay line can fill the state arena. A phased job may
    // borrow spare image RAM, and remains pinned there until CPU1 is done.
    if (!state) state=fx_find_room(&fx_live,size,0,1);
    if (!state) {
        if (fx_exchange(inst->image)) {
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
