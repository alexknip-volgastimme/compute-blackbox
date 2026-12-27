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

// A permutation is prepared once. No assignment is changed until admission succeeds.
typedef struct { uint8_t dest[FX_SLOTS]; } ChainOrder;

static unsigned reordered_mask(unsigned mask,const ChainOrder *order)
{
    unsigned result=0;
    for (unsigned i=0;i<FX_SLOTS;++i)
        if (mask & (1u<<i)) result |= 1u<<order->dest[i];
    return result;
}

static void panel_slots_moved(const ChainOrder *order);

static __attribute__((noinline,minsize)) unsigned chain_order(FxSetup *next,const ChainOrder *order,
                                                             unsigned entry,unsigned insert)
{
    LlpPreset saved=llp_edit;
    llp_capture(&saved);
    for (unsigned i=0;i<FX_SLOTS;++i) next->slot[order->dest[i]]=fx_live.slot[i];
    next->enabled=reordered_mask(fx_live.enabled,order);
    unsigned rc;
    if (entry<STORE_SLOTS) {
        // chain_add owns the checked transfer until this publication.
        rc=fx_stage_image(next,(FxCheckedImage){.bytes=fx_transfer},insert,next->parallel);
        if (!rc) rc=fx_publish_loaded(next);
        if (rc) fade_from_silence();
    } else rc=fx_publish_route(next,DMA_TOPOLOGY);
    if (rc) return rc;

    llp_edit=saved;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        unsigned dest=order->dest[i];
        llp_edit.slot[dest]=saved.slot[i];
        memcpy(llp_edit.extra[dest],saved.extra[i],sizeof saved.extra[i]);
        llp_edit.slot[dest].name_char=saved.slot[dest].name_char;
    }
    llp_missing=reordered_mask(llp_missing,order);
    for (unsigned s=0;s<LLP_SCENES;++s)
        llp_edit.enabled[s]=reordered_mask(saved.enabled[s],order);
    for (unsigned i=0;i<8;++i) {
        LlpMapping *m=&llp_edit.midi[i];
        if (m->used) m->slot=order->dest[m->slot];
    }
    if (llp_learning && llp_learn_slot<FX_SLOTS) llp_learn_slot=order->dest[llp_learn_slot];
    if (fx_selected<FX_SLOTS) fx_selected=order->dest[fx_selected];
    panel_slots_moved(order);
    llp_capture(&llp_edit);
    return FX_OK;
}

enum { CH_SPLIT=FX_SLOTS, CH_MERGE, CH_INSERT, CH_ITEMS=CH_INSERT+4, CH_TITLE=CH_ITEMS, CH_INPUT, CH_BEFORE=32, CH_AUTO=64 };
static unsigned route_part(unsigned slot)
{
    return slot<fx_live.pre ? 0 : slot<route_mid(&fx_live) ? 1 : slot<route_end(&fx_live) ? 2 : 3;
}

static unsigned chain_count(void)
{
    unsigned n=0;
    for (unsigned i=0;i<FX_SLOTS;++i) n+=!!chain_present(i);
    return n;
}

// Legacy direct uploads and activation also pass through this guard.
// Preset recall stages an existing graph independently of the edit limit.
static int chain_accepts(unsigned slot)
{
    return (fx_live.parallel && chain_present(slot)) ||
           chain_count()+!chain_present(slot)<=FX_SLOTS-2;
}

static int chain_room(void)
{
    return chain_count()<FX_SLOTS-2*fx_live.parallel;
}

// Use the first trailing gap in the section, then borrow a gap after it
// (or before it when the physical tail is occupied). Missing IDs count.
static unsigned chain_gap(unsigned lo,unsigned hi)
{
    while (hi>lo && !chain_present(hi-1)) --hi;
    for (unsigned i=hi;i<FX_SLOTS;++i) if (!chain_present(i)) return i;
    while (hi) if (!chain_present(--hi)) return hi;
    return FX_SLOTS;
}

// A physical destination takes that index. CH_INSERT appends to a lane.
// CH_BEFORE+i inserts immediately before i, even across a section boundary.
static unsigned chain_destination(FxSetup *g,unsigned from,unsigned to)
{
    int before=to>=CH_BEFORE;
    if (before) to-=CH_BEFORE;
    unsigned part=to>=CH_INSERT ? to-CH_INSERT : route_part(to);
    if (to>=CH_INSERT && part==3) {
        to=FX_SLOTS;
        while (to>route_end(g) && !chain_present(to-1)) --to;
        before=1;
    }
    unsigned dest=before ? to-(from<to) : to;
    if (!g->parallel) return dest;
    unsigned edge[]={g->pre,route_mid(g),route_end(g),FX_SLOTS};
    for (unsigned j=0;j<4;++j) edge[j]=edge[j]-(from<edge[j])+(part<=j);
    g->pre=edge[0]; g->mid=edge[1]; g->end=edge[2];
    g->mix_code=route_balance(g)+1;
    return before || to<FX_SLOTS ? dest : edge[part]-1;
}

static unsigned chain_transfer(unsigned from,unsigned to,unsigned entry)
{
    if (from>=FX_SLOTS || (to>=FX_SLOTS && !(to>=CH_BEFORE && to<CH_BEFORE+FX_SLOTS)
        && (!fx_live.parallel || to<CH_INSERT || to>=CH_ITEMS))) return FX_BOUNDS;
    FxSetup next=fx_live;
    to=chain_destination(&next,from,to);
    if (to>=FX_SLOTS) return FX_PARALLEL;
    ChainOrder order;
    for (unsigned i=0;i<FX_SLOTS;++i) order.dest[i]=moved_slot(i,from,to);
    // Old LLP readers require pre < end. Rotate a free position into a
    // completely dry fork as part of this same atomic permutation.
    if (next.parallel && next.pre==next.end) {
        unsigned gap=0;
        while (gap<FX_SLOTS && (gap==from || chain_present(gap))) ++gap;
        if (gap==FX_SLOTS) return FX_PARALLEL;
        gap=order.dest[gap];
        next.pre-=gap<next.pre;
        next.mid=next.end=next.pre+1;
        for (unsigned i=0;i<FX_SLOTS;++i) order.dest[i]=moved_slot(order.dest[i],gap,next.pre);
        to=order.dest[from];
    }
    unsigned rc=chain_order(&next,&order,entry,to);
    if (!rc && entry<STORE_SLOTS) fx_selected=to;
    return rc;
}

static unsigned chain_move(unsigned from,unsigned to)
{
    if (from>=FX_SLOTS) return FX_BOUNDS;
    if (!fx_live.slot[from] && !(llp_missing & (1u<<from))) return FX_ORDER;
    return from==to ? FX_OK : chain_transfer(from,to,STORE_SLOTS);
}

// Move the complete B range as one unit. Only A grows/shrinks against POST.
static unsigned merge_position(unsigned slot,unsigned mid,unsigned next,unsigned width)
{
    if (slot>=mid && slot<mid+width) return next+slot-mid;
    if (slot>=next && slot<mid) return slot+width;
    if (slot>=mid+width && slot<next+width) return slot-width;
    return slot;
}

static unsigned chain_merge(unsigned mid)
{
    FxSetup next=fx_live;
    unsigned old=route_mid(&next), width=route_end(&next)-old;
    if (!next.parallel || mid<next.pre || mid>FX_SLOTS-width || mid+width==next.pre) return FX_BOUNDS;
    next.mid=mid;
    next.end=mid+width;
    next.mix_code=route_balance(&fx_live)+1;
    ChainOrder order;
    for (unsigned i=0;i<FX_SLOTS;++i) order.dest[i]=merge_position(i,old,mid,width);
    return chain_order(&next,&order,STORE_SLOTS,0);
}

static unsigned chain_rank(const uint8_t *image,unsigned category)
{
    static const uint8_t rank[LLFX_CAT_COUNT]={2,4,5,6,7,3,8,10,11,3,9,9};
    unsigned placement=(image[34]>>1)&15;
    return placement ? placement : rank[category];
}

// Insert only the new instance. Bypassed processors still own a position.
// A selected lane is a hard boundary even when its free slot is elsewhere.
static unsigned chain_auto(unsigned part)
{
    unsigned edge[]={0,fx_live.pre,route_mid(&fx_live),route_end(&fx_live),FX_SLOTS};
    unsigned lo=fx_live.parallel ? edge[part] : 0, hi=fx_live.parallel ? edge[part+1] : FX_SLOTS;
    unsigned rank=chain_rank(fx_transfer,llfx_category(fx_transfer+40));
    for (unsigned i=lo;i<hi;++i) {
        FxInstance *inst=fx_live.slot[i];
        if (inst && chain_rank(inst->image,inst->category)>rank) return CH_BEFORE+i;
    }
    if (fx_live.parallel) return CH_INSERT+part;
    while (hi && !chain_present(hi-1)) --hi;
    return hi;
}

static unsigned chain_add(unsigned entry,unsigned slot)
{
    if (!store_ready) return FX_IO;
    if (entry>=STORE_SLOTS || library.entries[entry].kind || !library.entries[entry].id) return FX_NOT_INSTALLED;
    if (store_damaged[entry]) return FX_DAMAGED;
    if (!chain_room()) return FX_SLOT_USED;
    int automatic=slot>=CH_AUTO && slot<CH_AUTO+4;
    if (!automatic && slot<FX_SLOTS) {
        if (chain_present(slot)) return FX_SLOT_USED;
        fx_upload.id=0;
        return store_activate(library.entries[entry].id,library.entries[entry].generation,slot,fx_live.parallel);
    }
    if (!automatic && !(slot>=CH_BEFORE && slot<CH_BEFORE+FX_SLOTS) &&
        !(fx_live.parallel && slot>=CH_INSERT && slot<CH_ITEMS)) return FX_BOUNDS;
    fx_upload.id=0;
    unsigned rc=store_read_module(entry);
    if (rc) {fade_from_silence(); return rc;}
    if (automatic) {
        slot=chain_auto(slot-CH_AUTO);
        if (slot==FX_SLOTS) return chain_transfer(chain_gap(0,FX_SLOTS),FX_SLOTS-1,entry);
    }
    if (slot>=CH_BEFORE && slot<CH_BEFORE+FX_SLOTS) {
        unsigned at=slot-CH_BEFORE;
        return chain_transfer(chain_gap(at,at),slot,entry);
    }
    if (fx_live.parallel && slot>=CH_INSERT && slot<CH_ITEMS) {
        unsigned edge[]={0,fx_live.pre,route_mid(&fx_live),route_end(&fx_live),FX_SLOTS};
        unsigned part=slot-CH_INSERT, hi=edge[part+1];
        unsigned gap=chain_gap(edge[part],hi);
        if (gap<edge[part] || gap>=hi) return chain_transfer(gap,slot,entry);
        slot=gap;
    }
    return chain_transfer(slot,slot,entry);
}

// Replace is destructive only after the installed file passes the Flash and
// ABI checks. Publish the surviving graph before its former storage is reused.
static __attribute__((noinline,minsize)) unsigned chain_replace_muted(unsigned entry,unsigned slot,int enable)
{
    if (!store_ready) return FX_IO;
    if (slot>=FX_SLOTS ||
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
    // A replacement may need a muted retest. Keep the original route and
    // its storage intact in that case, even if staging needs more RAM.
    // Ordinary destructive replacements still reuse contiguous banks.
    if (old && enabled && fixed_mode<0) {
        unsigned crc=fx_u32(fx_transfer+library.entries[entry].size-4);
        for (unsigned i=0;i<sizeof timings/sizeof *timings;++i) {
            GraphTiming *t=timings+i;
            if (!t->used || t->key.image[slot]!=crc || !(t->faults|t->budget) ||
                t->key.enabled!=(next.enabled|bit) || t->key.split!=!!next.parallel ||
                t->key.mhz!=clock_domain || t->key.services!=requested_services()) continue;
            unsigned others=next.enabled & ~bit;
            while (others) {
                unsigned j=__builtin_ctz(others);
                if (next.slot[j]->crc!=t->key.image[j]) break;
                others &= others-1;
            }
            if (others) continue;
            rc=fx_stage(&next,fx_transfer,library.entries[entry].size,slot,next.parallel);
            if (!rc) rc=fx_publish_edit(&next);
            if (rc) return rc;
            shortcut_owner=BUTTON_NONE;
            goto replaced;
        }
    }
    if (old) {
        next.slot[slot]=NULL;
        next.enabled &= ~bit;
        rc=fx_publish_retiring(&next,active_mode>=0 ? DMA_HOLD : DMA_TOPOLOGY);
        if (rc) return rc;
        shortcut_owner=BUTTON_NONE;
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
replaced:
    llp_missing &= ~bit;
    for (unsigned i=0;i<8;++i) {
        LlpMapping *m=&llp_edit.midi[i];
        if (m->slot==slot && (m->used>=2 || m->control!=LLP_BYPASS_CONTROL)) midi_remove(i);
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

static int same_fork(unsigned parallel,unsigned pre,unsigned mid,unsigned end)
{
    return parallel && fx_live.parallel && pre==fx_live.pre &&
           mid==route_mid(&fx_live) && end==route_end(&fx_live);
}

static unsigned chain_routing(FxSetup *next,unsigned parallel,unsigned pre,unsigned mid,unsigned end)
{
    if (parallel && !fx_live.parallel && chain_count()>FX_SLOTS-2) return FX_SLOT_USED;
    if (parallel>1 || pre>mid || mid>end || end>FX_SLOTS || pre==end) return FX_BOUNDS;
    next->parallel=parallel;
    next->pre=parallel ? pre : 0;
    next->mid=parallel ? mid : 0;
    next->end=parallel ? end : 0;
    if (!parallel) next->mode=next->manual=next->mix_code=0;
    if (!same_fork(parallel,pre,mid,end)) return fx_publish_route(next,DMA_TOPOLOGY);
    struct EffectGains target=route_gains(next);
    TailLevel tail=wet.active ? route_level(next,wet.owner) : (TailLevel){{0,0}};
    fm1_irq_off();
    if (fx_live.mode!=next->mode) scene_arm=1;
    fx_live=*next;
    guitar_route.mode=next->mode ? next->mode : ROUTE_STEREO;
    guitar_route.target=target;
    if (wet.active) wet.tail_gain=tail;
    fm1_irq_on();
    return FX_OK;
}

// Legacy editor command. New clients send mode plus the four controls.
static unsigned chain_split(unsigned parallel,unsigned pre,unsigned mid,unsigned end,unsigned balance)
{
    if (balance>100) return FX_BOUNDS;
    FxSetup next=fx_live;
    next.mix_code=balance+1;
    if (!fx_live.parallel && parallel && balance==50) route_defaults(&next,ROUTE_SUM);
    else if (balance!=route_balance(&fx_live)) next.mode=next.manual=0;
    return chain_routing(&next,parallel,pre,mid,end);
}

static unsigned chain_mix(unsigned mode,unsigned pre,unsigned mid,unsigned end,const uint8_t *mix,int manual)
{
    if (!mode || mode>ROUTE_STEREO || (unsigned)manual>1) return FX_BOUNDS;
    FxSetup next=fx_live;
    next.mix_code=51;
    next.manual=manual;
    for (unsigned i=0;i<4;++i) {
        if (mix[i]>200) return FX_BOUNDS;
        next.mix[i]=mix[i];
    }
    route_defaults(&next,mode);
    return chain_routing(&next,1,pre,mid,end);
}

static unsigned chain_route(unsigned parallel)
{
    return chain_split(parallel,fx_live.pre,route_mid(&fx_live),route_end(&fx_live),route_balance(&fx_live));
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
