// SPDX-License-Identifier: GPL-3.0-only
#include "m7_store.h"
static LlpPreset llp_edit __attribute__((section(".fx_states")));
// Canonical working representation at the last successful recall/save. The bank
// cache can change groups on a USB read, so it cannot serve as the baseline.
static LlpPreset saved_sound __attribute__((section(".noinit")));
static int llp_active = -1;
static int llp_has_working(void) { return llp_active!=-1; }
static unsigned preset_epoch; // successful recall, save or content import
static unsigned llp_missing, llp_learning, llp_learn_slot, llp_learn_control;

static unsigned preset_bpm=LLFX_DEFAULT_BPM, midi_bpm_on;
static struct {
    uint32_t start, last;
    unsigned active, intervals, bpm;
} tempo_clock;

static void tempo_update(void)
{
    unsigned bpm=midi_bpm_on && tempo_clock.bpm ? tempo_clock.bpm : preset_bpm;
    if (master_bpm==bpm) return;
    fm1_irq_off();
    fx_set_tempo(bpm);
    fx_graph_tempo(&fx_live);
    fm1_irq_on();
    panel_dirty=1;
}

static void tempo_mode_toggle(void)
{
    fm1_irq_off();
    auto_tap.mode=auto_tap.attenuation ? AUTO_RAMP : 0;
    budget_changed=1;
    fm1_irq_on();
    tap_mode=!tap_mode;
    tap_reset();
    if (tap_mode) {
        fm1_irq_off();
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *inst=fx_live.slot[i];
            if (!inst) continue;
            inst->claimed_contacts=0;
            inst->value[LLFX_FOOT_HELD]=0;
            ++inst->value[LLFX_HOLD_CANCEL];
        }
        fm1_irq_on();
    }
    panel_dirty=1;
}

static void auto_tap_begin(void)
{
    tap_reset();
    fm1_irq_off();
    auto_tap.pending=0;
    auto_tap.start_frame=clock_frame;
    auto_tap.mode=AUTO_LISTEN | (llp_edit.long_tap_unmuted ? 0 : AUTO_RAMP);
    budget_changed=1;
    fm1_irq_on();
    panel_dirty=1;
}

static __attribute__((noinline,minsize)) void auto_tap_service(void)
{
    if (!auto_tap.pending) return;
    fm1_irq_off();
    uint32_t frame=auto_tap.onset_frame;
    auto_tap.pending=0;
    fm1_irq_on();
    if (midi_bpm_on && tempo_clock.active) {
        tap_reset();
        return;
    }
    if (tap_press((frame-auto_tap.start_frame)/48u)) {
        // Phase units are frames times BPM. Anchor to the actual onset,
        // including the frames that arrived while computing the new BPM.
        fm1_irq_off();
        uint32_t late=(clock_frame-frame)%CLOCK_BEAT;
        clock_phase=(late*master_bpm)%CLOCK_BEAT;
        fm1_irq_on();
        tap_display_anchor=TAP_CLOCK_ACCEPT;
    }
}

static void tempo_tap(uint32_t ms)
{
    fm1_irq_off();
    fx_retrig();
    unsigned external=midi_bpm_on && tempo_clock.active;
    if (!external) clock_phase=0;
    fm1_irq_on();
    if (external) tap_reset();
    else tap_display_anchor=tap_press(ms) ? TAP_CLOCK_ACCEPT : TAP_CLOCK_IGNORE;
}

// Use USB receipt timestamps even if the foreground drains a batch later.
static void tempo_clock_idle(uint32_t ms)
{
    if (tempo_clock.active && ms-tempo_clock.last>=250) {
        memset(&tempo_clock,0,sizeof tempo_clock);
        tempo_update();
    }
}

static void tempo_clock_tick(uint32_t ms,uint32_t now)
{
    tempo_clock_idle(ms);
    if (!tempo_clock.active) {
        tempo_clock.active=1;
        tempo_clock.start=ms;
    } else if (++tempo_clock.intervals==24) {
        unsigned elapsed=ms-tempo_clock.start;
        unsigned bpm=elapsed ? (60000u+elapsed/2)/elapsed : 0;
        tempo_clock.bpm=bpm>=LLFX_MIN_BPM && bpm<=LLFX_MAX_BPM ? bpm : 0;
        tempo_clock.start=ms;
        tempo_clock.intervals=0;
        tempo_update();
    }
    if (midi_bpm_on) {
        fm1_irq_off();
        // Ticks may be drained together after an LCD transaction. Advance
        // from the receipt time to the current audio boundary.
        unsigned late=now-ms;
        if (late<250) clock_phase=(tempo_clock.intervals*(CLOCK_BEAT/24)+late*48*master_bpm)%CLOCK_BEAT;
        fm1_irq_on();
    }
    tempo_clock.last=ms;
}

static unsigned llp_slot_schema(const LlpInstance *slot,const uint8_t *image);

static __attribute__((noinline,minsize)) void llp_stabilize_midi(LlpPreset *p,unsigned slot,const FxInstance *inst,const uint8_t *layout)
{
    for (unsigned i=0;i<8;++i) {
        LlpMapping *m=&p->midi[i];
        if (m->used!=1 || m->slot!=slot || m->control==LLP_BYPASS_CONTROL) continue;
        unsigned field=m->control-(m->control>LLP_BYPASS_CONTROL);
        if (layout) {
            unsigned old_count=0,index=inst->image[32];
            for (unsigned k=0;k<inst->image[32];++k) old_count+=!!layout[k*2+1];
            if (old_count!=p->slot[slot].count) continue;
            for (unsigned k=0;k<inst->image[32];++k) {
                if (!layout[k*2+1]) continue;
                unsigned rank=0;
                for (unsigned j=0;j<inst->image[32];++j)
                    rank+=layout[j*2+1] && layout[j*2]<layout[k*2];
                if (rank==field) {index=k; break;}
            }
            field=index;
        }
        const uint8_t *d=fx_metadata_control(inst->image,field);
        if (d && d[1]) {m->used=2; m->control=d[0];}
    }
}

static void llp_capture(LlpPreset *p)
{
    p->parallel=fx_live.parallel;
    p->mix_code=fx_live.parallel ? route_balance(&fx_live)+1 : fx_live.mix_code;
    p->pre=fx_live.pre;
    p->mid=p->mix_code ? route_mid(&fx_live) : 0;
    p->end=p->mix_code ? route_end(&fx_live) : 0;
    p->latency=latency_index();
    p->limit=dsp_limit;
    p->gate_on=gate.enabled;
    p->threshold=gate.threshold;
    p->attack=gate.attack;
    p->release=gate.release;
    p->usb_flags=(p->usb_flags&0xf8) | send_gated | (reamp<<1) | (midi_bpm_on<<2);
    p->bpm=preset_bpm;
    unsigned mask=p->enabled[p->scene] & llp_missing;
    unsigned overrides=0;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        overrides |= slot_buttons(&p->slot[i]);
        FxInstance *inst=fx_live.slot[i];
        if (!inst && (llp_missing & (1u<<i))) continue;
        LlpInstance *s=&p->slot[i];
        unsigned buttons=slot_buttons(s);
        unsigned tag=s->reserved[0];
        int stable=tag=='S' || tag=='Q' || tag=='Y';
        const uint8_t *layout=inst ? fx_legacy_layout(inst->image,tag,s->count,0) : NULL;
        unsigned id=inst ? fx_u32(inst->image+12) : 0;
        if (inst) {
            unsigned bit=1u<<i;
            llp_missing &= ~bit;
            mask=(mask&~bit) | (fx_live.enabled&bit);
        }
        if (inst && s->id==id && !stable && !layout &&
            (fx_has_stable(inst->image) || llp_slot_schema(s,inst->image))) continue;
        if (inst && s->id==id && stable) {
            if (!fx_has_stable(inst->image)) continue; // Do not erase an unreadable snapshot.
            uint8_t bytes[LLFX_SNAPSHOT32_BYTES];
            memcpy(bytes,s->parameter,FX_CONTROL_BYTES);
            memcpy(bytes+FX_CONTROL_BYTES,p->extra[i],sizeof p->extra[i]);
            unsigned schema=fx_stable_schema(inst->image);
            if (tag=='Y' || schema) {
                unsigned previous=tag=='Y' ? s->count : 0;
                if (tag=='Y') fx_stable_pack_wide(inst,bytes,previous);
                else {
                    uint8_t legacy[sizeof bytes];
                    memcpy(legacy,bytes,sizeof legacy);
                    memset(bytes,0,sizeof bytes);
                    fx_stable_expand(inst,bytes,legacy,tag=='Q' ? 192 : FX_CONTROL_BITS);
                }
                s->reserved[0]='Y';
                if (schema>previous) s->count=schema;
            } else fx_stable_pack(inst,bytes,1);
            memcpy(s->parameter,bytes,FX_CONTROL_BYTES);
            memcpy(p->extra[i],bytes+FX_CONTROL_BYTES,sizeof p->extra[i]);
            continue;
        }
        if (inst && fx_has_stable(inst->image))
            llp_stabilize_midi(p,i,inst,layout);
        memset(p->extra[i],0,sizeof p->extra[i]);
        *s=(LlpInstance){.name_char=s->name_char};
        if (!inst) {
            if (buttons) slot_set_buttons(s,buttons);
            for (unsigned j=0;j<4;++j) p->enabled[j]&=~(1u<<i);
            continue;
        }
        s->id=id;
        s->count=inst->image[32];
        if (fx_has_stable(inst->image)) {
            uint8_t bytes[LLFX_SNAPSHOT32_BYTES]={0};
            unsigned schema=fx_stable_schema(inst->image);
            s->reserved[0]=schema ? 'Y' : fx_sequence(inst->image) ? 'Q' : 'S';
            s->reserved[1]='4';
            if (schema) {s->count=schema; fx_stable_pack_wide(inst,bytes,0);}
            else fx_stable_pack(inst,bytes,0);
            memcpy(s->parameter,bytes,FX_CONTROL_BYTES);
            memcpy(p->extra[i],bytes+FX_CONTROL_BYTES,sizeof p->extra[i]);
        } else if (inst->image[6]==4) {
            s->reserved[0]=inst->image[33]==3 ? 'N' : 'P'; s->reserved[1]='4';
            const uint8_t *values=inst->value+fx_parameter_offset(inst->image);
            unsigned width=fx_snapshot_bytes(inst->image);
            if (fx_wide(inst->image)) s->reserved[0]='X';
            else if (fx_sequence(inst->image)) s->reserved[0]='W';
            memcpy(s->parameter,values,sizeof s->parameter);
            if (width>FX_CONTROL_BYTES) memcpy(p->extra[i],values+FX_CONTROL_BYTES,width-FX_CONTROL_BYTES);
        } else for (unsigned k=0;k<s->count;++k) s->parameter[k]=fx_get(inst,k);
        if (buttons) slot_set_buttons(s,buttons);
    }
    // A complete table distinguishes deliberate overrides from older sparse
    // category masks. Keep the existing per-slot encoding for older readers.
    if (overrides) for (unsigned i=0;i<FX_SLOTS;++i)
        slot_set_buttons(&p->slot[i],slot_buttons(&p->slot[i]));
    p->enabled[p->scene]=mask;
}

static int sound_changed(void)
{
    LlpPreset current=llp_edit;
    llp_capture(&current);
    current.scene=saved_sound.scene; // the last played scene has its own journal
    return memcmp(&current,&saved_sound,sizeof current)!=0;
}

static void llp_removing(unsigned id)
{
    llp_capture(&llp_edit);
    for (unsigned i=0;i<FX_SLOTS;++i)
        if (llp_edit.slot[i].id==id) {llp_missing|=1u<<i; shortcut_owner=BUTTON_NONE;}
}

static void llp_forget(unsigned i)
{
    shortcut_owner=BUTTON_NONE;
    llp_missing &= ~(1u<<i);
    if (llp_learn_slot==i) llp_learning=0;
    memset(llp_edit.extra[i],0,sizeof llp_edit.extra[i]);
    llp_edit.slot[i]=(LlpInstance){.name_char=llp_edit.slot[i].name_char};
    for (unsigned j=0;j<8;++j)
        if (llp_edit.midi[j].slot==i) llp_edit.midi[j].used=0;
    for (unsigned j=0;j<4;++j) llp_edit.enabled[j]&=~(1u<<i);
}

static int llp_pause(void) { return store_supported ? store_pause_audio() : -2; }

// Foreground, with Flash already safe to access.
static unsigned llp_flush_scene(void)
{
    if (keep_last_state || llp_quiet_frames<0 || llp_active<0) return FX_OK;
    unsigned rc=llp_write(llp_active,llp_edit.scene,0);
    if (!rc) llp_quiet_frames=-1;
    return rc;
}

static void llp_work_idle(void);
static void llp_idle_service(void)
{
    if (keep_last_state) {llp_work_idle(); return;}
    if (llp_quiet_frames < LLP_QUIET_FRAMES || adaptive_usb_request ||
        usb_audio.capture.enabled || usb_audio.playback.enabled) return;
    FxInstance *owner=wet.owner;
    if (owner && (!wet.active || llp_quiet_frames < (int)(48*fx_u16(owner->image+62) + 2*wet.frames))) return;
    int previous=llp_pause();
    unsigned rc=previous==-2 ? FX_IO : llp_flush_scene();
    if (previous!=-2 && !store_resume_audio(previous)) {
        adaptive_notice(audio_stop_reason);
        return;
    }
    if (rc) {
        llp_quiet_frames=0;
        adaptive_notice("Scene save failed");
    }
}

// Like preset recall, keep I2S repeating the drained zero banks while NOR
// owns the bus. A warm resume has already validated two new silent halves
// and the serializer. The amp never went cold, so start the normal fade now.
static unsigned preset_resume(int mode,unsigned result)
{
    if (!store_resume_audio(mode)) return FX_MODE;
    if (mode>=0) fade_from_silence();
    return result;
}

static unsigned store_working_preset(unsigned slot,int create,const uint8_t *name,unsigned n,unsigned color)
{
    if (name) {
        if (slot==(unsigned)llp_active || n>FX_SLOTS || color>=8) return FX_BOUNDS;
        for (unsigned i=0;i<n;++i) if (name[i]<32 || name[i]>126) return FX_FORMAT;
    }
    int previous=store_supported ? park_preset_audio() : -2;
    if (previous==-2) return FX_IO;
    unsigned rc=llp_ready ? FX_OK : llp_mount();
    if (!rc && (slot>=LLP_SLOTS || (create && llp_exists(slot)))) rc=FX_ORDER;
    if (!rc && !name && (int)slot!=llp_active) rc=llp_flush_scene();
    if (!rc) {
        LlpPreset p=llp_edit;
        llp_capture(&p);
        if (name) {
            for (unsigned i=0;i<FX_SLOTS;++i) p.slot[i].name_char=i<n ? name[i] : 0;
            set_preset_color(&p,color);
        }
        if (create && llp_active!=LLP_TEMP)
            for (unsigned j=0;j<4;++j) p.enabled[j]=p.enabled[p.scene];
        rc=llp_write(slot,p.scene,&p);
        if (!rc) { ++preset_epoch; llp_active=slot; saved_sound=llp_edit=p; llp_quiet_frames=-1; }
    }
    return preset_resume(previous,rc);
}

static unsigned llp_save(unsigned slot,int create)
{
    return store_working_preset(slot,create,0,0,0);
}

// Decode the old bit positions only for fields whose packing actually moved.
static __attribute__((noinline,minsize)) unsigned llp_clock_value(const FxInstance *inst,const LlpInstance *s,unsigned k)
{
    const uint8_t *v=(const uint8_t *)s->parameter;
    const uint8_t *d=fx_param(inst->image,k);
    unsigned bit=d[20], width=d[21];
    if (s->id==0x4e45424c) {
        if (k==12) width=2;
        if (k>12 && k<=21) ++bit;
        if (k==21) width=4;
    } else if (s->id==0x44444c59) {
        if (k==4) width=3;
        if (k>4) bit-=2;
    }
    return bit+width<=FX_CONTROL_BITS ? llfx_bits(v,bit,width) : fx_control(inst->image,k).initial;
}

static unsigned llp_slot_schema(const LlpInstance *slot,const uint8_t *image)
{
    uint32_t id=slot->id;
    // Packed snapshots require their schema. An older installed module cannot decode them.
    if ((slot->reserved[0]=='X') != fx_wide(image) ||
        (!fx_wide(image) && (slot->reserved[0]=='W') != fx_sequence(image))) return FX_ABI;
    if (slot->reserved[0]=='N' && image[33]!=3) return FX_ABI;
    if (llp_packed(slot) && image[6]!=4 &&
        !(id==FX_RITMIK_ID && image[6]==1 && fx_u32(image+16)==1 &&
          image[32]==8 && slot->count==9)) return FX_ABI;
    return FX_OK;
}

static unsigned llp_check_snapshots(const uint8_t *image,const uint8_t *data,unsigned n)
{
    if (n%sizeof(LlpInstance)) return FX_FORMAT;
    while (n) {
        LlpInstance slot;
        memcpy(&slot,data,sizeof slot);
        if (slot.id!=fx_u32(image+12)) return FX_ABI;
        n-=sizeof slot;
        data+=sizeof slot;
    }
    return FX_OK;
}

static const char *llp_unavailable(unsigned slot)
{
    for (unsigned i=0;i<STORE_SLOTS;++i)
        if (!library.entries[i].kind && library.entries[i].id && library.entries[i].id==llp_edit.slot[slot].id) {
            if (store_damaged[i]==2) return "Incompatible LLFX";
            if (store_damaged[i]) return "Damaged LLFX";
            return "LLFX not loaded";
        }
    return "Missing LLFX";
}

static unsigned llp_stage(const LlpPreset *p, FxSetup *next, unsigned *missing)
{
    if (!store_ready && store_mount()) return FX_IO;
    fx_upload.id=0; // The module loader and LLP recall share the foreground transfer buffer.
    for (unsigned i=0;i<FX_SLOTS;++i) {
        unsigned id=p->slot[i].id;
        if (!id) continue;
        unsigned entry=0;
        while (entry<STORE_SLOTS && (library.entries[entry].kind || library.entries[entry].id!=id)) ++entry;
        unsigned rc=entry==STORE_SLOTS ? FX_DAMAGED : store_file(entry,fx_transfer,0);
        if (rc==FX_DAMAGED || rc==FX_ABI) {
            if (entry<STORE_SLOTS) store_damaged[entry]=rc==FX_ABI ? 2 : 1;
            *missing|=1u<<i; continue;
        }
        if (rc) return rc;
        rc=fx_stage(next,fx_transfer,library.entries[entry].size,i,p->parallel);
        if (rc) return rc;
    }
    // A legacy one-slot "parallel" actually ran in series.
    next->parallel=p->parallel && (p->mix_code || (p->slot[0].id && p->slot[1].id));
    next->mix_code=p->mix_code;
    next->pre=p->pre;
    next->mid=p->mid;
    next->end=p->end;
    next->enabled=p->enabled[p->scene] & ~*missing;
    return FX_OK;
}

static unsigned llp_set_bpm(unsigned bpm)
{
    if (bpm<LLFX_MIN_BPM || bpm>LLFX_MAX_BPM) return FX_BOUNDS;
    preset_bpm=bpm;
    tempo_update();
    return FX_OK;
}

// Keep recent raw intervals so a sustained change of pace can replace
// the old tempo, while an isolated missed beat has little influence.
static struct {
    uint32_t last;
    unsigned started, count, next;
    unsigned interval[5];
} tap __attribute__((section(".noinit")));

static void tap_reset(void)
{
    memset(&tap,0,sizeof tap);
}

static void tempo_adjust(int step)
{
    if (midi_bpm_on && tempo_clock.active) return;
    if (llp_set_bpm((int)preset_bpm+step)==FX_OK) {
        fm1_irq_off();
        auto_tap.pending=0;
        fm1_irq_on();
        tap_reset();
    }
}

static int tap_press(uint32_t ms)
{
    int accepted=1;
    unsigned elapsed=ms-tap.last;
    if (!tap.started || elapsed>60000u/LLFX_MIN_BPM) {
        tap_reset();
        tap.started=1;
    } else {
        if (elapsed<60000u/LLFX_MAX_BPM) return 0;
        tap.interval[tap.next]=elapsed;
        tap.next=(tap.next+1)%5;
        if (tap.count<5) ++tap.count;
        unsigned sorted[5];
        for (unsigned i=0;i<tap.count;++i) {
            unsigned j=i, value=tap.interval[i];
            while (j && sorted[j-1]>value) { sorted[j]=sorted[j-1]; --j; }
            sorted[j]=value;
        }
        unsigned median=sorted[(tap.count-1)/2], sum=0, used=0;
        for (unsigned i=0;i<tap.count;++i) {
            if (sorted[i]*4<median*3 || sorted[i]*4>median*5) continue;
            sum+=sorted[i];
            ++used;
        }
        accepted=elapsed*4>=median*3 && elapsed*4<=median*5;
        llp_set_bpm((60000u*used+sum/2)/sum);
    }
    tap.last=ms;
    panel_dirty=1;
    return accepted;
}

static unsigned llp_set_midi_bpm(unsigned on)
{
    if (on>1) return FX_BOUNDS;
    midi_bpm_on=on;
    tempo_update();
    return FX_OK;
}

static void llp_settings(const LlpPreset *p)
{
    tap_reset();
    if (!gate.enabled) gate.floor=0.f;
    gate.prime=p->gate_on;
    gate.enabled=p->gate_on;
    gate.threshold=p->threshold;
    gate.attack=p->attack;
    gate.release=p->release;
    // Earlier LLP1 records use the last byte for the boolean reamp flag.
    send_gated=p->usb_flags&1;
    reamp=p->bpm<=1 ? p->bpm : (p->usb_flags>>1)&1;
    midi_bpm_on=p->bpm>1 && (p->usb_flags&4);
    preset_bpm=p->bpm<=1 ? LLFX_DEFAULT_BPM : p->bpm;
    fx_set_tempo(midi_bpm_on && tempo_clock.bpm ? tempo_clock.bpm : preset_bpm);
    preset_fixed_mode=latency_modes[p->latency];
    fixed_mode=effective_fixed(preset_fixed_mode);
    dsp_limit=p->limit;
}

static void llp_empty_defaults(LlpPreset *p)
{
    *p=(LlpPreset){.scene_cc=16,.limit=80,.bpm=LLFX_DEFAULT_BPM,.long_tap_unmuted=1};
    memcpy(p->scene_color,default_scene_colors,sizeof p->scene_color);
}

// Compare each scene with the nominal-clock deadline at the preset's DMA.
// Foreground only. A scene change never enters this path.
static unsigned recall_clock(const LlpPreset *p,const FxSetup *next)
{
    unsigned policy=preset_clock_mode(p);
    if (policy!=OC_AUTO) return policy==OC_ON ? 396 : 360;
    unsigned services=requested_services();
    int selected_mode=effective_fixed(latency_modes[p->latency]);
    int pinned=selected_mode>=0 || ((services&(LOAD_IN|LOAD_OUT)) && last_stream_mode>=0);
    int base_mode=selected_mode>=0 ? selected_mode : pinned ? last_stream_mode : minimal_floor_mode();
    FxSetup scene=*next;
    for (unsigned s=0;s<LLP_SCENES;++s) {
        scene.enabled=p->enabled[s];
        int mode=base_mode;
        if (FX_SPL2 && !pinned) {
            unsigned minimum=dma_minimum(&scene,services).frames;
            for (unsigned i=1;modes[mode].frames<minimum;++i)
                mode=latency_modes[i];
        }
        DmaDecision d=plan_graph(&scene,services,mode,100);
        unsigned used=(100-d.headroom)*clock_domain/360;
        // Prefer prior nominal-clock evidence if this preset was last played
        // while boosted. The measured window includes both interrupt halves.
        GraphKey nominal=d.key;
        nominal.mhz=360;
        GraphTiming *history=find_timing(&nominal);
        if (history && ((history->faults|history->budget)&(1u<<mode))) return 396;
        if (history && history->window[mode] &&
            history->demand[mode]>=history->window[mode]*80/100) return 396;
        if (d.warning || used>=80) return 396;

        // CPU1 is shared. Budget each asynchronous job against its own period,
        // even when that period spans several dry DMA interrupts. For cold
        // lanes use a provisional half-worker reservation until a peak exists.
        unsigned worker=0;
        FxInstance *w=(services&LOAD_REAMP) ? 0 : wet_requested(&scene);
        if (!w && wet.owner) w=wet.owner; // previous preset's surviving tail
        if (w) {
            unsigned deadline=w->image[60]*500u; // 24 MHz / 48 kHz
            worker=(w==wet.owner && wet.peak_ticks) ? wet.peak_ticks*100/deadline : 50;
        }
        FxInstance *inst=split_candidate(&scene,scene.enabled,services,w);
        if (!(services&LOAD_REAMP) && inst && fx_get(inst,split_desc(inst)[13]))
            worker+=inst==spl.owner && spl.peak && spl.due_ticks ? spl.peak*100/spl.due_ticks : 50;
        // ASRC borrows a free worker. A previous CAB can retire before this scene.
        else if (!w && !wet.inflight && !nam_requested(&scene))
            worker=12*(!!(services&LOAD_IN)+!!(services&LOAD_OUT));
        if (worker*clock_domain>=80*360) return 396;
    }
    return 360;
}

// Keep foreground recall away from ALNK on BLE images. On M8 the
// default ordering avoids cache conflicts during NAM bypass.
#if COMPUTE_BLE
__attribute__((section(".xip_cold")))
#endif
static __attribute__((noinline,minsize)) void llp_restore_controls(FxInstance *inst,const LlpPreset *p,unsigned i)
{
    uint8_t packed[LLFX_SNAPSHOT32_BYTES];
    memcpy(packed,p->slot[i].parameter,FX_CONTROL_BYTES);
    memcpy(packed+FX_CONTROL_BYTES,p->extra[i],sizeof p->extra[i]);
    const LlpInstance *saved=&p->slot[i];
    unsigned tag=saved->reserved[0];
    int stable=tag=='S' || tag=='Q' || tag=='Y';
    const uint8_t *layout=fx_legacy_layout(inst->image,tag,saved->count,0);
    // X is already the native 32-byte layout, including for clock-aware
    // effects. The legacy clock decoder only has the first 128 bits.
    int old_clock=inst->image[33]==3 && tag!='N' && tag!='X';
    int readable=!(fx_has_stable(inst->image) && !layout) && !llp_slot_schema(saved,inst->image);
    for (unsigned k=0;k<inst->image[32];++k) {
        FxControl c=fx_control(inst->image,k);
        unsigned v=c.initial;
        if (stable || layout)
            v=fx_snapshot_value(inst,packed,k,stable,layout,tag=='Y' ? saved->count : 0);
        else if (!readable) v=c.initial;
        else if (inst->image[33]==4 && saved->count==PS_NEW_COUNT && ps_historical_schema(inst)) {
            const uint8_t *d=fx_param(inst->image,k);
            v=llfx_bits(packed,d[20]+(k>PS_RATE),d[21]+(k==PS_RATE));
            v=fx_saved_value(c,v);
        } else if (inst->image[33]==6 && saved->count==PS_COUNT && ps_historical_schema(inst)) {
            // The new RATE high bit shifted subsequent fields by one.
            const uint8_t *d=fx_param(inst->image,k);
            if (k<PS_COUNT) v=llfx_bits(packed,d[20]-(k>PS_RATE),d[21]-(k==PS_RATE));
            if (k==PS_FALL) v=0; // original GLISS TIME for both ramps
        } else if (llp_packed(saved)) {
            if (inst->image[6]==4 && k<saved->count)
                v=old_clock ?
                    llp_clock_value(inst,saved,k) : fx_packed_get(inst->image,packed,k);
            else if (saved->id==FX_RITMIK_ID && inst->image[6]==1 && saved->count==9) {
                const uint8_t *bytes=(const uint8_t *)saved->parameter;
                v=k ? bytes[k] : 2*bytes[0]+bytes[8];
            }
        } else if (saved->id==FX_RITMIK_ID && inst->image[6]==4 && saved->count==8 && (k==0 || k==8))
            v=k==0 ? saved->parameter[0]>>1 : saved->parameter[0]&1;
        else if (!k && saved->id==0x4841524d && inst->image[6]==4 && saved->count==2)
            v=saved->parameter[0]*10u/101u;
        else if (k<saved->count) v=saved->parameter[k];
        if (!stable && !layout && readable && old_clock && k<saved->count)
            v=fx_migrate_clock(saved->id,k,v);
        fx_put(inst->image,inst->value,k,v>=c.min && v<=c.max && (v-c.min)%c.step==0 ? v : c.initial);
    }
    ps_unpack_factory(inst);
    if (!stable && !layout && readable && saved->reserved[0]!='N' && saved->count>=5 && saved->id==0x474c4954)
        fx_migrate_glitch_grid(inst->image,inst->value,fx_get(inst,4));
}

// Stage every copy as a unit. The old graph and its controls survive a
// rejected candidate, including when old and new need SRAM simultaneously.
static __attribute__((noinline,minsize)) unsigned llp_stage_update(FxSetup *next,const uint8_t *file,unsigned size,unsigned *affected)
{
    unsigned id=fx_u32(file+12);
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *old=fx_live.slot[i];
        if ((old ? fx_u32(old->image+12) : llp_edit.slot[i].id)!=id) continue;
        if (old && fx_u32(old->image+8)==size && old->crc==fx_u32(file+size-4) &&
            !memcmp(old->image,file,size)) continue;
        unsigned rc=fx_stage(next,file,size,i,fx_live.parallel);
        if (rc) return rc;
        FxInstance *fresh=next->slot[i];
        unsigned bit=1u<<i;
        if (!old || fx_has_stable(fresh->image) || (nam_effect(old) && nam_effect(fresh)))
            llp_restore_controls(fresh,&llp_edit,i);
        next->enabled=(next->enabled&~bit) | (llp_edit.enabled[llp_edit.scene]&bit);
        *affected|=bit;
    }
    return FX_OK;
}

static unsigned llp_module_update(uint8_t *file,unsigned size)
{
    unsigned rc=fx_validate(file,size);
    if (rc) return rc;
    FxSetup next=fx_live;
    unsigned affected=0;
    llp_capture(&llp_edit);
    rc=llp_stage_update(&next,file,size,&affected);
    if (rc) return rc;
    if (FX_SPL2 && affected && fixed_mode>=0 &&
        dma_minimum(&next,adaptive_services).frames>modes[fixed_mode].frames) {
        adaptive_notice("LLFX minimum DMA");
        return FX_MODE;
    }
    int mode=park_preset_audio();
    if (mode==-2) return FX_AUDIO_BUSY;
    rc=store_ready ? FX_OK : store_mount();
    if (!rc) rc=store_change(fx_u32(file+12),file,size,0);
    if (!store_resume_audio(mode)) return FX_MODE;
    if (!rc && affected) rc=fx_publish_edit(&next) ? FX_UPDATE_PENDING : FX_OK;
    fade_from_silence();
    if (rc || !affected) return rc;
    llp_missing &= ~affected;
    llp_capture(&llp_edit);
    ++preset_epoch;
    panel_dirty=1;
    return FX_OK;
}

// ALNK is muted and the shared worker is idle. Reused instances keep their
// histories. Restore their control bytes too if the new route cannot start.
static __attribute__((minsize)) unsigned llp_recall(int slot,const LlpPreset *preset,int old_mode,int remember,int create_empty)
{
    LlpPreset p=*preset;
    unsigned target_scene=remember ? llp_last_scene(slot) : 0;
    LlpPreset prior=llp_edit;
    llp_capture(&prior);
    FxSetup next={.enabled=0};
    unsigned missing=0;
    unsigned rc=llp_stage(&p,&next,&missing);
    uint8_t backup[FX_SLOTS][sizeof fx_instances[0].value];
    if (!rc) {
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *inst=next.slot[i];
            if (!inst) continue;
            memcpy(backup[i],inst->value,sizeof backup[i]);
            llp_restore_controls(inst,&p,i);
        }
        // Persist while both cores are already quiescent, then start exactly
        // one new audio epoch. A rejected route restores the previous cursor.
        unsigned old_slot=llp_selected;
        unsigned old_scene=llp_exists(old_slot) ? llp_last_scene(old_slot) : 0;
        int changed=remember && (old_slot!=(unsigned)slot || target_scene!=p.scene);
        SmartGate previous_gate=gate;
        // A successful explicit reload of the same slot invalidates an
        // earlier working snapshot of its discarded edits.
        int force=remember && keep_last_state && old_slot==(unsigned)slot &&
                  llp_has_working();
        int target_mode=effective_fixed(latency_modes[p.latency]);
        unsigned target_services=(p.bpm<=1 ? p.bpm : (p.usb_flags>>1)&1) ? LOAD_REAMP : 0;
        unsigned wet_max=latency_override!=LATENCY_PRESET && target_mode>=0 ?
                         wet_dma_max(&next,wet_requested(&next)) : 0;
        if (FX_SPL2 && target_mode>=0 && dma_minimum(&next,target_services).frames>modes[target_mode].frames) {
            adaptive_notice("LLFX minimum DMA");
            rc=FX_MODE;
        } else if (wet_max && modes[target_mode].frames>wet_max) {
            adaptive_notice("Wet block limit");
            rc=FX_MODE;
        } else rc=remember ? llp_write_cursor(slot,p.scene,create_empty ? &p : NULL,force) : FX_OK;
        if (!rc) {
            llp_settings(&p);
            unsigned previous_clock=clock_domain;
            preset_clock_set(recall_clock(&p,&next));
            rc=fx_publish(&next);
            if (rc && clock_domain==396 && active_mode<0) {
                preset_clock_set(360);
                if (clock_domain==360) {
                    rc=fx_publish(&next);
                    if (!rc) clock_notice="Stock: route retry";
                }
            }
            if (rc && clock_domain!=previous_clock && active_mode<0)
                preset_clock_set(previous_clock);
            if (rc && changed && llp_exists(old_slot)) {
                // Restore the target preset's remembered scene as well.
                unsigned restored=create_empty ? FX_OK : llp_write(slot,old_slot==(unsigned)slot ? old_scene : target_scene,0);
                if (restored || llp_write(old_slot,old_scene,0)) rc=FX_IO;
            }
        }
        if (rc) {
            llp_settings(&prior);
            gate=previous_gate;
            for (unsigned i=0;i<FX_SLOTS;++i)
                if (next.slot[i]) memcpy(next.slot[i]->value,backup[i],sizeof backup[i]);
            fx_controls_written();
        }
    }
    if (rc) return store_resume_audio(old_mode) ? rc : FX_MODE;
    fx_foot(LLFX_FOOT_UP,0);
    fx_foot(LLFX_FOOT_DOWN,0);
    fm1_irq_off();
    midi_voice_clear(midi_voice_instances);
    fm1_irq_on();
    ++preset_epoch;
    llp_active=slot;
    llp_edit=p;
    // Old releases saved inferred category bindings and manual choices
    // identically. Discard incomplete tables only in the working copy.
    for (unsigned i=0;i<FX_SLOTS;++i) {
        if (slot_has_binding(&llp_edit.slot[i])) continue;
        for (unsigned j=0;j<FX_SLOTS;++j) {
            LlpInstance *s=&llp_edit.slot[j];
            if (slot_has_binding(s)) s->reserved[1]=llp_packed(s) ? '4' : 0;
        }
        break;
    }
    llp_missing=missing;
    panel_fx_notice=0;
    saved_sound=llp_edit;
    llp_capture(&saved_sound); // normalize legacy controls
    llp_learning=0;
    if (page==DIRECT_VIEW) panel_home();
    chain_recalled();
    if (page==FX_VIEW || page==FX_EDIT) {
        if (fx_live.slot[fx_selected]) panel_effect_open(fx_selected);
        else panel_select_remaining();
    }
    return rc;
}

static unsigned llp_load(unsigned slot,int create_empty)
{
    int old_mode=store_supported ? park_preset_audio() : -2;
    if (old_mode==-2) return FX_IO;
    unsigned rc=llp_ready ? FX_OK : llp_mount();
    if (!rc && (slot>=LLP_SLOTS || llp_exists(slot)==create_empty)) rc=FX_ORDER;
    if (!rc) rc=llp_flush_scene();
    if (!rc) rc=llp_cache(slot);
    if (rc) return store_resume_audio(old_mode) ? rc : FX_MODE;
    LlpPreset preset;
    if (create_empty) llp_empty_defaults(&preset);
    else preset=llp_bank.preset[slot%LLP_PER_GROUP];
    return llp_recall(slot,&preset,old_mode,1,create_empty);
}

// Separate infrequent preset operations from the ALNK hot path in the XIP cache.
#if COMPUTE_BLE
__attribute__((section(".xip_cold")))
#endif
static unsigned llp_new(void)
{
    int mode=store_supported ? park_preset_audio() : -2;
    if (mode==-2) return FX_IO;
    unsigned rc=llp_flush_scene();
    if (rc) return store_resume_audio(mode) ? rc : FX_MODE;
    LlpPreset preset;
    llp_empty_defaults(&preset);
    return llp_recall(LLP_TEMP,&preset,mode,0,0);
}

static __attribute__((noinline,minsize)) void llp_capture_work(LlpWorking *work)
{
    *work=(LlpWorking){.origin=llp_active<0 ? LLP_SLOTS : llp_active,.bank=llp_generation,.preset=llp_edit};
    llp_capture(&work->preset);
    unsigned scene=work->preset.scene;
    work->preset.scene=saved_sound.scene;
    work->dirty=memcmp(&work->preset,&saved_sound,sizeof saved_sound)!=0;
    work->preset.scene=scene;
}

// Same FNV-1a fold for checkpoints, Micro schema and editor revisions.
static __attribute__((noinline,minsize)) uint32_t preset_hash(uint32_t hash,const void *data,unsigned n)
{
    const uint8_t *p=data;
    while (n--) hash=(hash ^ *p++)*16777619u;
    return hash;
}

static uint32_t llp_work_hash(const LlpWorking *work)
{
    return preset_hash(2166136261u,&work->bank,sizeof *work-12);
}

enum { WORK_POLL_MS=1000, WORK_WRITE_MS=30000, WORK_QUIET_LIMIT=4096 };
static uint32_t work_saved, work_saved_bank, work_polled_at, work_attempted_at, work_written_at;
static uint8_t work_known, work_attempted, work_written, work_unsaved, work_failed;
static const char *work_wait, *work_restore;

static int llp_work_usb_active(void)
{
    return adaptive_usb_request || usb_audio.capture.enabled || usb_audio.playback.enabled;
}

static int llp_work_can_park(void)
{
    return !llp_work_usb_active() && llp_quiet_frames>=LLP_QUIET_FRAMES;
}

static void llp_work_observe(int on)
{
    fm1_irq_off();
    llp_work_quiet_limit=on ? WORK_QUIET_LIMIT : 0;
    llp_quiet_frames=on ? 0 : -1;
    fm1_irq_on();
}

// Reuse a foreground Flash pause when one is already in effect. Otherwise
// wait for measured idle audio, then park and resume the same I2S stream.
static __attribute__((noinline,minsize)) void llp_work_checkpoint(int flash_ready)
{
    if (!keep_last_state) return;
    if (!store_supported || !llp_ready) {work_wait="Storage unavailable"; return;}
    uint32_t now=usb_ms;
    LlpWorking work;
    llp_capture_work(&work);
    work_unsaved=llp_active==LLP_TEMP || work.dirty;
    uint32_t hash=llp_work_hash(&work);
    int known=work_known && work_saved_bank==work.bank;
    int bank_has_state=llp_active>=0 && llp_selected==(unsigned)llp_active &&
        llp_last_scene(llp_active)==work.preset.scene && !work.dirty;
    if ((known && hash==work_saved) || (!known && bank_has_state)) {
        work_wait="Up to date";
        if (llp_work_quiet_limit) llp_work_observe(0);
        return;
    }
    if (!llp_has_working() && !work.dirty) {work_wait="No working preset"; return;}
    if (llp_work_usb_active()) {work_wait="USB Audio active"; return;}
    if (work_attempted && now-work_attempted_at<WORK_WRITE_MS) {
        work_wait=work_failed ? "Flash error / retry" : "30 s write interval";
        return;
    }

    if (active_mode<0 && worker_busy()) {work_wait="CPU1 job pending"; return;}
    int mode=-1;
    if (!flash_ready && active_mode>=0) {
        if (!llp_work_quiet_limit) llp_work_observe(1);
        if (!llp_work_can_park()) {work_wait="Input or output audible"; return;}
        llp_work_parking=1;
        if (!llp_work_can_park()) {
            llp_work_parking=0;
            work_wait="Audio pause deferred";
            return;
        }
        mode=park_audio(llp_work_can_park);
        if (mode==-2) {
            llp_work_parking=0;
            work_wait="Audio pause deferred";
            return;
        }
    }
    work_attempted=1;
    work_attempted_at=now;
    work_failed=llp_work_write(&work)!=FX_OK;
    if (work_failed) {
        work_wait="Checkpoint failed";
    } else {
        work_saved=hash;
        work_saved_bank=work.bank;
        work_written_at=usb_ms;
        work_known=work_written=1;
        work_wait="Up to date";
    }
    if (llp_work_quiet_limit) llp_work_observe(0);
    if (!flash_ready && mode>=0 && !store_resume_audio(mode))
        adaptive_notice(audio_stop_reason);
    llp_work_parking=0;
}

static void llp_work_idle(void)
{
    uint32_t now=usb_ms;
    if (now-work_polled_at<WORK_POLL_MS) return;
    work_polled_at=now;
    llp_work_checkpoint(0);
}

// Apply without moving a bank cursor or committing to a user slot.
static unsigned llp_restore_work(const LlpWorking *work,int mode)
{
    int slot=work->origin==LLP_SLOTS ? LLP_TEMP : work->origin;
    LlpPreset baseline;
    if (slot>=0 && !llp_exists(slot)) return store_resume_audio(mode) ? FX_ORDER : FX_MODE;
    if (work->dirty && slot>=0) {
        unsigned rc=llp_cache(slot);
        if (rc) return store_resume_audio(mode) ? rc : FX_MODE;
        baseline=llp_bank.preset[slot%LLP_PER_GROUP];
    } else llp_empty_defaults(&baseline);
    unsigned rc=llp_recall(slot,&work->preset,mode,0,0);
    if (!rc && work->dirty) saved_sound=baseline;
    return rc;
}

static unsigned llp_recover_work(void)
{
    work_restore="Recovery I/O failed";
    int mode=store_supported ? park_preset_audio() : -2;
    if (mode==-2) return FX_IO;
    LlpWorking work;
    unsigned rc=llp_work_mount(&work);
    if (!rc && !work.magic) {work_restore="No checkpoint"; rc=FX_ORDER;}
    if (!rc && work.bank!=llp_generation) {work_restore="Checkpoint outdated"; rc=FX_ORDER;}
    if (rc) return store_resume_audio(mode) ? rc : FX_MODE;
    rc=llp_restore_work(&work,mode);
    if (rc) work_restore="Recall failed";
    else {
        work_restore=llp_active==LLP_TEMP ? "Restored TEMP" : "Restored preset";
        llp_capture_work(&work);
        work_polled_at=usb_ms;
        work_saved=llp_work_hash(&work);
        work_saved_bank=work.bank;
        work_unsaved=llp_active==LLP_TEMP || work.dirty;
        work_known=1;
        work_wait="Up to date";
    }
    return rc;
}

static unsigned llp_apply(unsigned slot) { return llp_load(slot,0); }

static unsigned llp_scene(unsigned scene)
{
    if (scene>=4 || !llp_has_working()) return FX_ORDER;
    if (scene==llp_edit.scene) return FX_OK;
    llp_capture(&llp_edit);
    FxSetup next=fx_live;
    next.enabled=llp_edit.enabled[scene] & ~llp_missing;
    if (next.enabled!=fx_live.enabled) {
        unsigned rc=fx_publish_route(&next,DMA_HOLD);
        if (rc) return rc;
    }
    fm1_irq_off();
    midi_voice_clear(midi_voice_instances);
    fm1_irq_on();
    llp_edit.scene=scene;
    llp_learning=0;
    if (!keep_last_state)
        llp_quiet_frames=llp_active<0 || (llp_ready && llp_last_scene(llp_active)==scene) ? -1 : 0;
    return FX_OK;
}

static int llp_boot(void)
{
    memset(&auto_tap,0,sizeof auto_tap);
    preset_bpm=LLFX_DEFAULT_BPM;
    fx_set_tempo(preset_bpm);
    midi_bpm_on=0;
    memset(&tempo_clock,0,sizeof tempo_clock);
    llp_empty_defaults(&llp_edit);
    preset_fixed_mode=-1;
    fixed_mode=effective_fixed(preset_fixed_mode);
    saved_sound=llp_edit;
    llp_active=-1;
    llp_quiet_frames=-1;
    llp_missing=llp_learning=0;
    memset(llp_groups,0,sizeof llp_groups);
    memset(&llp_bank,0,sizeof llp_bank);
    work_known=work_attempted=work_written=work_unsaved=work_failed=0;
    work_polled_at=usb_ms;
    work_restore=work_wait=NULL;
    llp_work_quiet_limit=0;
    llp_work_reset();
    if (!store_supported || llp_mount()) return 0;
    if (keep_last_state && !llp_recover_work()) return 1;
    if (!llp_exists(llp_selected)) return 0;
    unsigned rc=llp_apply(llp_selected);
    if (rc) adaptive_notice("Preset load failed");
    return 1;
}

static int llp_boot_chain(void)
{
    int restored=llp_boot();
    // Recall mounts the library when it stages a preset. With no preset
    // to stage, mount the catalog for the empty chain.
    if (!restored && store_supported && !store_ready) store_mount();
    return restored;
}

static void llp_learn(unsigned slot, unsigned control)
{
    llp_learning=1;
    llp_learn_slot=slot;
    llp_learn_control=control;
    panel_fx_notice=0;
    panel_dirty=1;
}

static unsigned llp_bind(unsigned cc)
{
    if (cc==llp_edit.scene_cc) return FX_ORDER;
    unsigned control=llp_learn_control, kind=1;
    FxInstance *inst=fx_live.slot[llp_learn_slot];
    if (inst && control!=LLP_BYPASS_CONTROL) {
        const uint8_t *d=fx_metadata_control(inst->image,control-(control>LLP_BYPASS_CONTROL));
        if (d && d[1]) {kind=2; control=d[0];}
    }
    LlpMapping *chosen=0;
    for (unsigned i=0;i<8;++i) {
        LlpMapping *m=&llp_edit.midi[i];
        if (m->used && (m->cc==cc || (m->slot==llp_learn_slot && m->used==kind && m->control==control)))
            m->used=0;
        if (!m->used && !chosen) chosen=m;
    }
    if (!chosen) return FX_FULL;
    *chosen=(LlpMapping){kind,cc,llp_learn_slot,control};
    return FX_OK;
}

static unsigned llp_set_scene_cc(unsigned cc)
{
    if (cc>127) return FX_BOUNDS;
    for (unsigned i=0;i<8;++i)
        if (llp_edit.midi[i].used && llp_edit.midi[i].cc==cc) return FX_ORDER;
    llp_edit.scene_cc=cc;
    return FX_OK;
}

static void llp_midi(unsigned pkt)
{
    unsigned st=(pkt>>8)&255, key=(pkt>>16)&127, value=(pkt>>24)&127;
    if ((st&15)!=llp_edit.channel) return;
    unsigned rc=0;
    if ((st>>4)==12 && key<LLP_SLOTS && llp_exists(key)) {
        if (page==CONFIRM_VIEW) return;
        rc=preset_change!=PRESET_AUTO_DISCARD && sound_changed() ? request_preset(ASK_LOAD,key) : llp_apply(key);
    } else if ((st>>4)!=11) return;
    else if (llp_learning) {
        rc=llp_bind(key);
        llp_learning=0;
        panel_notice(rc==FX_ORDER ? "Scene CC in use" : rc ? "CC slots full" : "CC learned");
        return;
    } else if (key==llp_edit.scene_cc) {
        if (value<4) rc=llp_scene(value);
    } else {
        for (unsigned i=0;i<8;++i) {
            LlpMapping m=llp_edit.midi[i];
            if (!m.used || m.cc!=key) continue;
            FxInstance *inst=fx_live.slot[m.slot];
            if (!inst) return;
            unsigned field=m.control-(m.control>LLP_BYPASS_CONTROL); // LLP1 reserves index 8 for bypass.
            if (m.used==2) {
                for (field=0;field<inst->image[32];++field) {
                    const uint8_t *d=fx_metadata_control(inst->image,field);
                    if (d && d[1] && d[0]==m.control) break;
                }
            }
            if (m.used==1 && m.control==LLP_BYPASS_CONTROL) {
                if (!!(fx_live.enabled & (1u<<m.slot)) != (value>=64)) rc=fx_toggle(m.slot);
            } else if (field<inst->image[32] && fx_writable(inst,field)) {
                FxControl c=fx_view_control(inst,field);
                unsigned steps=(c.max-c.min)/c.step;
                rc=fx_edit_control(inst,field,c.min+c.step*((steps*value+63)/127),0);
            }
            break;
        }
    }
    if (rc && rc!=FX_MODE) adaptive_notice("Preset MIDI failed");
    panel_dirty=1;
}
