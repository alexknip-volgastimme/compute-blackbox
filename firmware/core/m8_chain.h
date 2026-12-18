// SPDX-License-Identifier: GPL-3.0-only
// Shared foreground operations for the pedal and USB editor.
static void preset_name(const LlpPreset *p, char name[FX_SLOTS+1])
{
    for (unsigned i=0; i<FX_SLOTS; ++i) name[i]=p->slot[i].name_char;
    name[FX_SLOTS]=0;
}

static unsigned rename_preset(const uint8_t *name, unsigned n)
{
    if (n>FX_SLOTS) return FX_BOUNDS;
    for (unsigned i=0; i<n; ++i) if (name[i]<32 || name[i]>126) return FX_FORMAT;
    for (unsigned i=0; i<FX_SLOTS; ++i) llp_edit.slot[i].name_char=i<n ? name[i] : 0;
    return FX_OK;
}

static __attribute__((noinline,minsize)) unsigned chain_remove(unsigned slot)
{
    if (slot>=FX_SLOTS) return FX_BOUNDS;
    FxSetup next=fx_live;
    next.slot[slot]=0;
    next.enabled &= ~(1u<<slot);
    unsigned rc=fx_live.slot[slot] ? fx_publish_loaded(&next) : FX_OK;
    if (!rc) {
        llp_forget(slot);
        if (page==FX_VIEW || page==FX_EDIT) panel_select_remaining();
    }
    return rc;
}

// The source takes the destination index. Each intervening slot moves once.
static unsigned moved_slot(unsigned slot, unsigned from, unsigned to)
{
    if (slot==from) return to;
    if (from<slot && slot<=to) return slot-1;
    if (to<=slot && slot<from) return slot+1;
    return slot;
}

static unsigned moved_mask(unsigned mask, unsigned from, unsigned to)
{
    unsigned result=0;
    for (unsigned i=0;i<FX_SLOTS;++i)
        if (mask & (1u<<i)) result |= 1u<<moved_slot(i,from,to);
    return result;
}

static void panel_slots_moved(unsigned from,unsigned to);

static __attribute__((noinline,minsize)) unsigned chain_move(unsigned from, unsigned to)
{
    if (from>=FX_SLOTS || to>=FX_SLOTS) return FX_BOUNDS;
    if (fx_live.parallel && (from>=2 || to>=2)) return FX_PARALLEL;
    if (!fx_live.slot[from] && !(llp_missing & (1u<<from))) return FX_ORDER;
    if (from==to) return FX_OK;

    LlpPreset saved=llp_edit;
    llp_capture(&saved);
    FxSetup next=fx_live;
    for (unsigned i=0;i<FX_SLOTS;++i)
        next.slot[moved_slot(i,from,to)]=fx_live.slot[i];
    next.enabled=moved_mask(fx_live.enabled,from,to);
    unsigned rc=fx_publish_route(&next,DMA_TOPOLOGY);
    if (rc) return rc;

    llp_edit=saved;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        unsigned dest=moved_slot(i,from,to);
        llp_edit.slot[dest]=saved.slot[i];
        memcpy(llp_edit.extra[dest],saved.extra[i],sizeof saved.extra[i]);
        // Preset name letters are stored by position, independently of LLFX.
        llp_edit.slot[dest].name_char=saved.slot[dest].name_char;
    }
    llp_missing=moved_mask(llp_missing,from,to);
    for (unsigned s=0;s<LLP_SCENES;++s)
        llp_edit.enabled[s]=moved_mask(saved.enabled[s],from,to);
    for (unsigned i=0;i<8;++i) {
        LlpMapping *m=&llp_edit.midi[i];
        if (m->used) m->slot=moved_slot(m->slot,from,to);
    }
    if (llp_learning) llp_learn_slot=moved_slot(llp_learn_slot,from,to);
    fx_selected=moved_slot(fx_selected,from,to);
    panel_slots_moved(from,to);
    return FX_OK;
}

static unsigned chain_add(unsigned entry,unsigned slot)
{
    if (!store_ready) return FX_IO;
    if (entry>=STORE_SLOTS || library.entries[entry].kind || !library.entries[entry].id) return FX_NOT_INSTALLED;
    unsigned end=fx_live.parallel ? 2 : FX_SLOTS;
    if (slot>=end) return fx_live.parallel ? FX_PARALLEL : FX_BOUNDS;
    if (store_damaged[entry]) return FX_DAMAGED;
    if (fx_live.slot[slot] || (llp_missing & (1u<<slot))) return FX_SLOT_USED;
    fx_upload.id=0;
    return store_activate(library.entries[entry].id,library.entries[entry].generation,slot,fx_live.parallel);
}

// Replace is destructive only after the installed file passes the Flash and
// ABI checks. Publish the surviving graph before its former storage is reused.
static __attribute__((noinline,minsize)) unsigned chain_replace_muted(unsigned entry,unsigned slot,int enable)
{
    if (!store_ready) return FX_IO;
    if (slot>=(fx_live.parallel ? 2 : FX_SLOTS) ||
        (!fx_live.slot[slot] && !(llp_missing & (1u<<slot)))) return FX_ORDER;
    fx_upload.id=0;
    unsigned rc=store_read_module(entry);
    if (rc) return rc;

    FxSetup next=fx_live;
    FxInstance *old=next.slot[slot];
    unsigned bit=1u<<slot;
    unsigned enabled=enable ? bit : (old ? next.enabled : llp_edit.enabled[llp_edit.scene]) & bit;
    if (FX_SPL2 && enabled && fixed_mode>=0 && fx_dma_record(fx_transfer) &&
        (!(adaptive_services&LOAD_REAMP) || fx_transfer[35]==1)) {
        FxInstance candidate={.image=fx_transfer};
        for (unsigned i=0;i<fx_transfer[32];++i)
            fx_put(fx_transfer,candidate.value,i,fx_control(fx_transfer,i).initial);
        ps_unpack_factory(&candidate);
        if (fx_dma_count(fx_transfer,candidate.value)>modes[fixed_mode].frames) {
            adaptive_notice("LLFX minimum DMA");
            return FX_MODE;
        }
    }
    if (old) {
        next.slot[slot]=NULL;
        next.enabled &= ~bit;
        rc=fx_publish_retiring(&next,active_mode>=0 ? DMA_HOLD : DMA_TOPOLOGY);
        if (rc) return rc;
        // Publication forbids new jobs for old. Finish an outstanding loan
        // before fx_stage collects the completed wet/split banks.
        if (worker_busy() && (spl.job_owner==old || nam_lane.job==old ||
            (wet.inflight && wet_banks[wet.work].instance==old))) fm1_cpu1_wait();
    }
    next=fx_live;
    rc=fx_stage(&next,fx_transfer,library.entries[entry].size,slot,next.parallel);
    if (!rc) {
        next.enabled=(next.enabled & ~bit) | enabled;
        rc=fx_publish_edit(&next);
    }
    if (rc) {
        llp_forget(slot);
        if (old && fixed_mode<0) {
            topology_edited_at=fm1_ticks();
            topology_check_pending=1;
        }
        if (page==FX_VIEW || page==FX_EDIT) panel_select_remaining();
        panel_dirty=1;
        return rc;
    }
    llp_missing &= ~bit;
    for (unsigned i=0;i<8;++i) {
        LlpMapping *m=&llp_edit.midi[i];
        if (m->slot==slot && (m->used==2 || m->control!=LLP_BYPASS_CONTROL)) m->used=0;
    }
    if (llp_learn_slot==slot) llp_learning=0;
    llp_capture(&llp_edit);
    panel_effect_open(slot);
    return FX_OK;
}

static unsigned chain_replace(unsigned entry,unsigned slot,int enable)
{
    unsigned rc=chain_replace_muted(entry,slot,enable);
    fade_from_silence();
    return rc;
}

static unsigned chain_route(unsigned parallel)
{
    if (parallel>1 || (parallel && (llp_missing & ~3u))) return FX_BOUNDS;
    FxSetup next=fx_live;
    next.parallel=parallel;
    return fx_publish_route(&next,DMA_TOPOLOGY);
}

#if COMPUTE_UNIFIED
static unsigned nam_select(unsigned slot,uint32_t id,unsigned model)
{
    FxInstance *old=fx_live.slot[slot];
    if (!nam_effect(old)) return FX_ORDER;
    if (fx_u32(old->image+12)==id) {
        if (model>fx_control(old->image,0).max) return FX_BOUNDS;
        return fx_edit_control(old,0,model,0);
    }
    for (unsigned entry=0;entry<STORE_SLOTS && store_ready;++entry) {
        const StoreEntry *e=&library.entries[entry];
        if (e->id!=id || model>=nam_model_count(entry)) continue;
        if (old->image[33]==7 && !(nam_model_banks[entry]&128) &&
            (fx_get(old,3)!=12 || fx_get(old,4)!=12 || fx_get(old,5)!=12)) {
            adaptive_notice("Upgrade NAM bank for EQ");
            return FX_MODE;
        }
        // Reject a known SRAM failure before parking the working route.
        if (!fx_room(&fx_live,e->size,0)) {
            unsigned shared=0;
            for (unsigned j=0;j<FX_SLOTS && !shared;++j) {
                FxInstance *inst=fx_live.slot[j];
                shared=inst && inst->crc==e->file_crc &&
                    fx_u32(inst->image+12)==e->id && fx_u32(inst->image+8)==e->size;
            }
            if (!shared) return FX_CODE_RAM;
        }
        fx_upload.id=0;
        unsigned rc=store_read_module(entry);
        if (rc) return rc;
        if (!fx_nam(fx_transfer) || model>fx_control(fx_transfer,0).max) return FX_ABI;
        // Keep the entire old route reserved until the new instance passes
        // admission. If both cannot fit, the old route remains playable.
        FxSetup next=fx_live;
        unsigned enabled=next.enabled;
        rc=fx_stage(&next,fx_transfer,e->size,slot,next.parallel);
        if (rc) return rc;
        FxInstance *fresh=next.slot[slot];
        fx_put(fresh->image,fresh->value,0,model);
        for (unsigned field=1;field<fresh->image[32] && field<old->image[32];++field)
            fx_put(fresh->image,fresh->value,field,fx_get(old,field));
        next.enabled=enabled;
        rc=fx_publish_edit(&next);
        if (!rc) {
            llp_capture(&llp_edit);
            panel_dirty=1;
        }
        return rc;
    }
    return FX_NOT_INSTALLED;
}

static const char *module_result(unsigned rc);
static int nam_panel_model_step(FxInstance *inst,int step)
{
    if (!store_ready || !nam_effect(inst) || fx_field) return 0;
    uint32_t id=fx_u32(inst->image+12);
    unsigned current=fx_get(inst,0), count=0;
    static struct {
        const FxInstance *source;
        uint32_t revision;
        unsigned model;
        int position;
    } rejected;
    int position=-1;
    for (unsigned i=0;i<STORE_SLOTS;++i) {
        unsigned models=nam_model_count(i);
        if (library.entries[i].id==id && current<models) position=count+current;
        count+=models;
    }
    if (!count) return 0;
    int target=position+step;
    if (panel_fx_notice && fm1_ticks()-panel_notice_at<1800000u*FM1_TICKS_PER_US &&
        rejected.source==inst && rejected.revision==library.revision && rejected.model==current)
        target=rejected.position+step;
    rejected.source=NULL;
    if (target<0) target=0;
    if (target>=(int)count) target=count-1;
    if (target==position) return 1;
    for (unsigned i=0;i<STORE_SLOTS;++i) {
        unsigned models=nam_model_count(i);
        if ((unsigned)target<models) {
            unsigned rc=nam_select(fx_selected,library.entries[i].id,target);
            if (rc) {
                rejected.source=inst;
                rejected.revision=library.revision;
                rejected.model=current;
                rejected.position=target;
                // Keep the ordinal across encoder detents following refusal.
                for (unsigned j=0;j<i;++j) rejected.position+=nam_model_count(j);
                panel_notice(module_result(rc));
            } else panel_fx_notice=NULL;
            break;
        }
        target-=models;
    }
    return 1;
}
#endif
