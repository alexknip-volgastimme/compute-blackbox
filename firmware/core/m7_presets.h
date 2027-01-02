// SPDX-License-Identifier: GPL-3.0-only
#include "m7_store.h"
#if COMPUTE_LIB6
#include "dma_cache.h"
#endif
enum { MIDI_RX_CHANNEL, MIDI_SELECT, MIDI_SCENE_PREV, MIDI_SCENE_NEXT, MIDI_PRESET_PREV,
       MIDI_PRESET_NEXT, MIDI_TAP, MIDI_TUNER, MIDI_BANK_PREV, MIDI_BANK_NEXT, MIDI_GLOBALS, MIDI_OFF=128, MIDI_LEARN=129 };
typedef struct { uint8_t value[MIDI_GLOBALS]; } MidiGlobal;
#define MIDI_FACTORY {{0,16,20,21,22,23,17,24,MIDI_OFF,MIDI_OFF}}
static const MidiGlobal midi_defaults=MIDI_FACTORY;
static MidiGlobal midi_global=MIDI_FACTORY;
static uint8_t midi_saved;
static uint8_t midi_down[2][16] __attribute__((section(".fx_states")));
static uint8_t midi_bank[2][16];
static int midi_save(void);
enum { LEARN_TARGET=1, LEARN_GLOBAL, LEARN_FOOT, LEARN_ROW };
static void midi_remove(unsigned i);

static LlpPreset llp_edit;
// Canonical working representation at the last successful recall/save. The bank
// cache can change groups on a USB read, so it cannot serve as the baseline.
static LlpPreset saved_sound;
static int llp_active = -1;
static int llp_has_working(void) { return llp_active!=-1; }
static unsigned preset_epoch; // successful recall, save or content import
static void preset_changed(void)
{
    live_target=0;
    gate_listening=0;
    ++preset_epoch;
}
static unsigned llp_missing, llp_learn_slot, llp_learn_control;
static uint8_t recall_raw;
static struct {
    int from,to;
    unsigned stage,status,requested,largest,recovery,retry_status;
} recall_diagnostic;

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
            fx_contact(inst,1,0,0);
            if (inst->contacts) continue;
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
                    rank+=layout[j*2+1] && fx_bit(layout+2*j)<fx_bit(layout+2*k);
                if (rank==field) {index=k; break;}
            }
            field=index;
        }
        const uint8_t *d=fx_metadata_control(inst->image,field);
        if (d && d[1]) {llp_stable_mapping(m,d);}
    }
}

static void llp_capture(LlpPreset *p)
{
    p->parallel=fx_live.parallel;
    p->mix_code=fx_live.parallel ? route_balance(&fx_live)+1 : fx_live.mix_code;
    p->pre=fx_live.pre;
    p->mid=p->mix_code ? route_mid(&fx_live) : 0;
    p->end=p->mix_code ? route_end(&fx_live) : 0;
    p->route_mode=fx_live.parallel ? fx_live.mode : 0;
    p->manual=p->vol_hi=p->pan_a=p->vol_b=p->pan_b=0;
    if (p->route_mode) {
        p->manual=fx_live.manual;
        p->mix_code=fx_live.mix[0]&127;
        p->vol_hi=fx_live.mix[0]>>7;
        p->pan_a=fx_live.mix[1];
        p->vol_b=fx_live.mix[2];
        p->pan_b=fx_live.mix[3];
    }
    p->latency=latency_index();
    p->limit=dsp_limit;
    p->gate_on=gate.enabled;
    p->threshold=gate.threshold;
    p->attack=gate.attack;
    p->release=gate.release;
    p->usb_flags=(p->usb_flags&0xf8) | (send_gated==SEND_GATE) |
                 ((usb_return==RETURN_OUTPUT)<<1) | (midi_bpm_on<<2);
    p->usb_extra=(send_gated==SEND_OUTPUT) | ((usb_return==RETURN_INPUT)<<1);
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
        if (s->id!=id) for (unsigned j=0;j<8;++j) {
            LlpMapping *m=&p->midi[j];
            if (m->slot==i && (m->used>=2 || m->control!=LLP_BYPASS_CONTROL)) {
                *m=(LlpMapping){0};
                p->custom&=~(1u<<j);
                p->range[j].lo=p->range[j].hi=0;
            }
        }
        if (inst && s->id==id && !stable && !layout &&
            (fx_has_stable(inst->image) || llp_slot_schema(s,inst->image))) continue;
        if (inst && s->id==id && stable) {
            if (!fx_has_stable(inst->image)) continue; // Do not erase an unreadable snapshot.
            uint8_t bytes[LLFX_SNAPSHOT64_BYTES]={0};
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
            uint8_t bytes[LLFX_SNAPSHOT64_BYTES]={0};
            unsigned schema=fx_stable_schema(inst->image);
            s->reserved[0]=schema ? 'Y' : fx_sequence(inst->image) ? 'Q' : 'S';
            s->reserved[1]='4';
            if (schema) {s->count=schema; fx_stable_pack_wide(inst,bytes,0);}
            else fx_stable_pack(inst,bytes,0);
            memcpy(s->parameter,bytes,FX_CONTROL_BYTES);
            memcpy(p->extra[i],bytes+FX_CONTROL_BYTES,sizeof p->extra[i]);
        } else if (inst->image[6]>=4) {
            s->reserved[0]=inst->image[33]==3 ? 'N' : 'P'; s->reserved[1]='4';
            const uint8_t *values=inst->value+fx_parameter_offset(inst->image);
            unsigned width=fx_snapshot_bytes(inst->image);
            if (fx_wide(inst->image)) s->reserved[0]=width==64 ? 'Z' : 'X';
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
        if (llp_edit.midi[j].slot==i) midi_remove(j);
    for (unsigned j=0;j<4;++j) llp_edit.enabled[j]&=~(1u<<i);
}

static int llp_pause(void) { return store_supported ? store_pause_audio() : -2; }

// KEEP owns the quiet counter while checkpointing. Track scene changes
// separately so leaving a preset can still flush them during the same pause.
static uint8_t llp_scene_pending;
static void llp_track_scene(void)
{
    llp_scene_pending=recall_last && llp_active>=0 &&
        (!llp_ready || llp_last_scene(llp_active)!=llp_edit.scene);
    if (!keep_last_state) llp_quiet_frames=llp_scene_pending ? 0 : -1;
}

// Foreground, with Flash already safe to access.
static unsigned llp_flush_scene(void)
{
    if (!llp_scene_pending || !recall_last || llp_active<0) return FX_OK;
    unsigned rc=llp_write(llp_active,llp_edit.scene,0);
    if (!rc) llp_track_scene();
    return rc;
}

static void llp_work_idle(void);
static int llp_work_usb_active(void);
#if COMPUTE_LIB6
static void hint_idle(void);
#endif
static void llp_idle_service(void)
{
    if (live_target) return;
#if COMPUTE_LIB6
    if (hint_log.dirty || hint_log.observing) hint_idle();
#endif
    if (keep_last_state) {llp_work_idle(); return;}
    if (!llp_scene_pending || !recall_last || llp_quiet_frames < LLP_QUIET_FRAMES || adaptive_usb_request ||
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
        if (slot==(unsigned)llp_active || n>FX_SLOTS || color>=PRESET_COLORS) return FX_BOUNDS;
        for (unsigned i=0;i<n;++i) if (name[i]<32 || name[i]>126) return FX_FORMAT;
    }
    int previous=store_supported ? park_preset_audio() : -2;
    if (previous==-2) return FX_IO;
    unsigned rc=llp_ready ? FX_OK : llp_mount();
    if (!rc && (slot>=LLP_SLOTS || (create && llp_exists(slot)))) rc=FX_ORDER;
    if (!rc && (int)slot!=llp_active) rc=llp_flush_scene();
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
        if (!rc) {
            if ((int)slot!=llp_active) fx_drop_contacts(1);
            preset_changed(); llp_active=slot; saved_sound=llp_edit=p; llp_track_scene();
        }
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
    unsigned bit=fx_bit(d+20), width=fx_width(d+20);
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
    if ((slot->reserved[0]=='X' || slot->reserved[0]=='Z') && slot->count>image[32]) return FX_ABI;
    if (slot->reserved[0]=='W' && fx_wide(image) && fx_sequence(image) && fx_foot_fields(image)) return FX_OK;
    if ((slot->reserved[0]=='Z') != !!fx_service_shift(image) ||
        (slot->reserved[0]=='X' || slot->reserved[0]=='Z') != fx_wide(image) ||
        (!fx_wide(image) && (slot->reserved[0]=='W') != fx_sequence(image))) return FX_ABI;
    if (slot->reserved[0]=='N' && image[33]!=3) return FX_ABI;
    if (llp_packed(slot) && image[6]<4 &&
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

static unsigned llp_module_entry(unsigned id)
{
    unsigned entry=0;
    while (entry<STORE_SLOTS && (library.entries[entry].kind || library.entries[entry].id!=id)) ++entry;
    return entry;
}

#if COMPUTE_LIB6
// A mount or overlapping allocation clears provenance. Even an idle
// descriptor must still match this exact installed library object.
static const uint8_t *llp_resident(unsigned entry)
{
    const StoreEntry *e=library.entries+entry;
    if (active_mode>=0 || worker_busy() || store_damaged[entry] || !e->generation) return NULL;
    for (unsigned j=0;j<FX_BANKS;++j) {
        const FxInstance *inst=fx_instances+j;
        if (fx_generation[j]!=e->generation || inst->crc!=e->file_crc) continue;
        const uint8_t *image=inst->image;
        if (fx_u32(image+8)==e->size && fx_u32(image+12)==e->id &&
            fx_u32(image+16)==e->version) return image;
    }
    return NULL;
}

// Keep the useful, verified prefix of a hot load. If even the next
// distinct package cannot fit, go to cold preflight before reading it
// twice. Leave matching leases and reclaimable IR to the normal allocator.
static int llp_needs_repack(const FxSetup *next,unsigned entry)
{
    const StoreEntry *e=library.entries+entry;
    if (spl.ir || spl.running || spl.job_owner || wet.inflight || worker_busy() ||
        store_damaged[entry] || e->size>FX_CAPACITY ||
        fx_scan_room(next,e->size,0,0,NULL)) return 0;
    for (unsigned j=0;j<fx_reserved_count();++j) {
        const FxInstance *inst=fx_reserved(next,j);
        if (inst && fx_u32(inst->image+12)==e->id) return 0;
    }
    return 1;
}
#endif

static unsigned llp_stage(const LlpPreset *p, FxSetup *next, unsigned *missing,unsigned *request)
{
    if (!store_ready && store_mount()) return FX_IO;
    fx_upload.id=0; // The module loader and LLP recall share the foreground transfer buffer.
    for (unsigned i=0;i<FX_SLOTS;++i) {
        unsigned id=p->slot[i].id;
        if (!id || next->slot[i]) continue; // Rollback can already own the exact live image.
        unsigned entry=llp_module_entry(id);
        const uint8_t *image=NULL;
#if COMPUTE_LIB6
        if (entry<STORE_SLOTS) image=llp_resident(entry);
        if (request && !image && entry<STORE_SLOTS && llp_needs_repack(next,entry)) {
            *request=library.entries[entry].size;
            return FX_CODE_RAM;
        }
#endif
        unsigned rc=entry==STORE_SLOTS ? FX_DAMAGED : image ? FX_OK : store_file(entry,fx_transfer,0);
        if (rc==FX_DAMAGED || rc==FX_ABI) {
            if (entry<STORE_SLOTS) store_damaged[entry]=rc==FX_ABI ? 2 : 1;
            *missing|=1u<<i; continue;
        }
        if (rc) return rc;
        // STORE_FX only. Use the resident image or the just-validated transfer
        // buffer. Both go through the same instance and tail ownership checks.
        FxCheckedImage checked={.bytes=image ? image : fx_transfer,.resident=image!=NULL,.defer=1};
        image=checked.bytes;
        rc=fx_stage_image(next,checked,i,p->parallel);
        if (rc) {
            if (request) *request=rc==FX_INSTANCES ? 1 :
                rc==FX_STATE_RAM ? fx_state_bytes(image) : library.entries[entry].size;
            return rc;
        }
#if COMPUTE_LIB6
        fx_generation[next->slot[i]-fx_instances]=library.entries[entry].generation;
#endif
    }
    // Give an outgoing sync return its own state only after all mandatory
    // slots have leases. Reorder active voices in place. Do not duplicate
    // effects that declare shared resources or instance constraints.
    if (request) {
        uint32_t active=sync_active(&fx_live);
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *old=next->slot[i];
            if (!old || old->image[35] || !fx_u16(old->image+62)) continue;
            uint32_t bit=1u<<(old-fx_instances);
            if (!(sync_tails.ringing&bit) &&
                (!(active&bit) || (p->enabled[p->scene]&(1u<<i)) || !fx_tails_on(old))) continue;
            if (fx_resources(old->image) ||
                !fx_scan_room(next,fx_state_bytes(old->image),1,0,NULL)) continue;
            FxCheckedImage copy={.bytes=old->image,.resident=1,.defer=1,.distinct=1};
            if (fx_stage_image(next,copy,i,p->parallel)) continue;
#if COMPUTE_LIB6
            fx_generation[next->slot[i]-fx_instances]=fx_generation[old-fx_instances];
#endif
        }
    }
    // A legacy one-slot "parallel" actually ran in series.
    next->parallel=p->parallel && (p->mix_code || (p->slot[0].id && p->slot[1].id));
    next->mode=p->route_mode;
    next->manual=p->manual;
    next->mix_code=p->route_mode ? 51 : p->mix_code;
    if (p->route_mode) {
        next->parallel=1;
        next->mix[0]=p->mix_code|(p->vol_hi<<7);
        next->mix[1]=p->pan_a;
        next->mix[2]=p->vol_b;
        next->mix[3]=p->pan_b;
    }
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
    send_gated=(p->usb_extra&1) ? SEND_OUTPUT : p->usb_flags&1;
    unsigned monitor=p->bpm<=1 ? p->bpm : (p->usb_flags>>1)&1;
    usb_return=(p->usb_extra&2) ? RETURN_INPUT : monitor ? RETURN_OUTPUT : RETURN_OFF;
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
        unsigned prior=0;
        while (prior<s && p->enabled[prior]!=p->enabled[s]) ++prior;
        if (prior<s) continue;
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
    uint8_t packed[LLFX_SNAPSHOT64_BYTES]={0};
    memcpy(packed,p->slot[i].parameter,FX_CONTROL_BYTES);
    memcpy(packed+FX_CONTROL_BYTES,p->extra[i],sizeof p->extra[i]);
    const LlpInstance *saved=&p->slot[i];
    unsigned tag=saved->reserved[0];
    int stable=tag=='S' || tag=='Q' || tag=='Y';
    const uint8_t *layout=fx_legacy_layout(inst->image,tag,saved->count,0);
    // X is already the native 32-byte layout, including for clock-aware
    // effects. The legacy clock decoder only has the first 128 bits.
    int old_clock=inst->image[33]==3 && tag!='N' && tag!='X' && tag!='Z';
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
            if (inst->image[6]>=4 && k<saved->count)
                v=old_clock ?
                    llp_clock_value(inst,saved,k) : fx_packed_get(inst->image,packed,k);
            else if (saved->id==FX_RITMIK_ID && inst->image[6]==1 && saved->count==9) {
                const uint8_t *bytes=(const uint8_t *)saved->parameter;
                v=k ? bytes[k] : 2*bytes[0]+bytes[8];
            }
        } else if (saved->id==FX_RITMIK_ID && inst->image[6]>=4 && saved->count==8 && (k==0 || k==8))
            v=k==0 ? saved->parameter[0]>>1 : saved->parameter[0]&1;
        else if (!k && saved->id==0x4841524d && inst->image[6]>=4 && saved->count==2)
            v=saved->parameter[0]*10u/101u;
        else if (k<saved->count) v=saved->parameter[k];
        if (!stable && !layout && readable && c.unit==LLFX_UNIT_SYNC_ENABLE &&
            k>=saved->count && inst->sync_field && inst->sync_field<=saved->count)
            v=!!fx_packed_get(inst->image,packed,inst->sync_field-1);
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
        // llp_module_update validated this exact upload before scanning slots.
        unsigned rc=fx_stage_image(next,(FxCheckedImage){.bytes=file},i,fx_live.parallel);
        if (rc) return rc;
        unsigned bit=1u<<i;
        unsigned enabled=old ? fx_live.enabled : llp_edit.enabled[llp_edit.scene];
        next->enabled=(next->enabled&~bit) | (enabled&bit);
        *affected|=bit;
    }
    return FX_OK;
}

// Single foreground transaction. Never start another erase during recovery.
static uint8_t library_audible;
static int library_park(void)
{
    library_audible=amp_state==AMP_READY;
    return park_preset_audio();
}

// Wait for actual DMA progress. If warm validation forced a full open,
// use the ordinary amp sequence only for a previously audible session.
static unsigned library_fade(unsigned rc)
{
    if (master.maintenance) return rc; // DMA resumed; the lease owns the fade-in.
    if (active_mode>=0 && library_audible && amp_state==AMP_OFF) {
        uint32_t start=fm1_ticks();
        do {
            if (!wait_silent()) goto stalled;
        } while (!restore_output((fm1_ticks()-start)/(1000u*FM1_TICKS_PER_US),0,master.position));
        store_audio_restarted=STORE_AUDIO_AUDIBLE;
    } else fade_from_silence();
    if (active_mode>=0 && amp_state==AMP_READY) {
        uint32_t start=fm1_ticks();
        while (((volatile Master *)&master)->remaining) {
            if (fm1_ticks()-start>=12000u*FM1_TICKS_PER_US) goto stalled;
        }
    }
    return rc;
stalled:
    recover_stalled_stream();
    return FX_RESUME_FAILED;
}

static unsigned library_resume(int mode,unsigned rc)
{
    if (!store_resume_audio(mode)) return rc ? rc : FX_RESUME_FAILED;
    return library_fade(rc);
}

static unsigned llp_module_update(uint8_t *file,unsigned size)
{
    if (resume_mode>=0) return FX_RESUME_FAILED;
    unsigned rc=fx_validate(file,size);
    if (rc) return rc;
    FxSetup next=fx_live;
    unsigned affected=0;
    rc=llp_stage_update(&next,file,size,&affected);
    int pending=rc==FX_CODE_RAM || rc==FX_STATE_RAM || rc==FX_INSTANCES;
    if (rc && !pending) return rc;
    if (pending) affected=0; // Discard the whole candidate and keep the live graph.
    if (affected) {
        llp_capture(&llp_edit);
        for (unsigned i=0;i<FX_SLOTS;++i) {
            if (!(affected&(1u<<i))) continue;
            FxInstance *old=fx_live.slot[i], *fresh=next.slot[i];
            if (!old || fx_has_stable(fresh->image) || (nam_effect(old) && nam_effect(fresh)))
                llp_restore_controls(fresh,&llp_edit,i);
        }
    }
    if (affected && !midi_room(&next)) return FX_MODE;
    if (FX_SPL2 && affected && fixed_mode>=0 &&
        dma_minimum(&next,adaptive_services).frames>modes[fixed_mode].frames) {
        adaptive_notice("LLFX minimum DMA");
        return FX_MODE;
    }
    int mode=library_park();
    if (mode==-2) return FX_AUDIO_BUSY;
    rc=store_ready ? FX_OK : store_mount();
    if (!rc) rc=store_change(fx_u32(file+12),file,size,0);
    if (rc) return library_resume(mode,rc);
    // NOR has sealed the new generation. A lost ACK must never re-run
    // publication or misreport an admission failure as a failed write.
    if (!store_resume_audio(mode)) return FX_STORED_OFFLINE;
    if (affected) {
        if (fx_publish_edit(&next)) rc=FX_STORED_REJECTED;
        else {
            llp_missing &= ~affected;
            llp_capture(&llp_edit);
            preset_changed();
            panel_dirty=1;
        }
    }
    if (library_fade(FX_OK) || resume_mode>=0) return FX_STORED_OFFLINE;
    return pending ? FX_UPDATE_PENDING : rc;
}

static int llp_ram_error(unsigned rc)
{
    return rc==FX_CODE_RAM || rc==FX_STATE_RAM || rc==FX_INSTANCES;
}

static __attribute__((noinline,minsize)) void llp_note_failure(int slot,unsigned stage,unsigned rc,
    const FxSetup *next,unsigned requested)
{
#if DMA_EVIDENCE
    ++dma_load_failures;
#endif
    recall_diagnostic=(__typeof__(recall_diagnostic)){
        .from=llp_active,.to=slot,.stage=stage,.status=rc,.requested=llp_ram_error(rc) ? requested : 0,
    };
    if (!requested || (rc!=FX_CODE_RAM && rc!=FX_STATE_RAM)) return;
    int state=rc==FX_STATE_RAM;
    unsigned lo=0,hi=requested;
    while (lo+1<hi) {
        unsigned mid=(lo+hi)/2;
        if (fx_scan_room(next,mid,state,0,NULL)) lo=mid;
        else hi=mid;
    }
    recall_diagnostic.largest=lo;
}

static unsigned llp_recall_limits(const LlpPreset *p,const FxSetup *next)
{
    if (!midi_room(next)) return FX_MODE;
    int mode=effective_fixed(latency_modes[p->latency]);
    unsigned wet_max=latency_override!=LATENCY_PRESET && mode>=0 ? wet_dma_max(next,wet_requested(next)) : 0;
    if (FX_SPL2 && mode>=0 && dma_minimum(next,0).frames>modes[mode].frames)
        adaptive_notice("LLFX minimum DMA");
    else if (wet_max && modes[mode].frames>wet_max) adaptive_notice("Wet block limit");
    else return FX_OK;
    return FX_MODE;
}

// Cold retry validates every package before dropping any reference. Count each
// distinct code image once and each slot's aligned state separately.
static unsigned llp_preflight(const LlpPreset *p)
{
    unsigned code=0,state=0,voices=0;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        unsigned id=p->slot[i].id;
        if (!id) continue;
        unsigned entry=llp_module_entry(id);
        if (entry==STORE_SLOTS) continue;
        unsigned j=0;
        while (j<i && p->slot[j].id!=id) ++j;
        // The entire candidate is still private. Read and verify a distinct
        // package once, charging state and MIDI voices for every instance.
        if (i!=j) continue;
        const uint8_t *image=NULL;
#if COMPUTE_LIB6
        image=llp_resident(entry);
#endif
        unsigned rc=image ? FX_OK : store_file(entry,fx_transfer,0);
        if (rc==FX_DAMAGED || rc==FX_ABI) continue; // Same silent missing slot as ordinary recall.
        if (rc) return rc;
        if (!image) image=fx_transfer;
        code+=(library.entries[entry].size+15u)&~15u;
        unsigned bytes=(fx_state_bytes(image)+15u)&~15u;
        const uint8_t *midi=fx_midi_meta(image);
        for (;j<FX_SLOTS;++j) if (p->slot[j].id==id) {
            state+=bytes;
            if (midi && (p->enabled[p->scene]&(1u<<j))) voices+=midi[0]>>4;
        }
    }
    if (voices>LLFX_MIDI_VOICES) return FX_MODE;
    if (code>FX_POOL_BYTES) return FX_CODE_RAM;
    return state>sizeof fx_state_pool ? FX_STATE_RAM : FX_OK;
}

// IRQs and the worker are quiescent. Invalidate readers before these ranges
// can be reused. No empty audio graph is started during this operation.
static void llp_displace(const FxSetup *retained)
{
    fm1_irq_off();
    midi_graph_commit(retained,1,0,1);
    wet_cut();
    if (wet.inflight) wet_boundary();
    sync_tails.ringing=0;
    nam_detach();
    split_commit(NULL,0,1);
    split_collect();
    spl.candidates=0;
    guitar_route=(EffectRoute){0};
    fx_live=*retained;
    fm1_irq_on();
}

// A directory-only edit may advance the allocator watermark without
// changing the current sound, its UID or its work checkpoint.
static unsigned llp_sound_epoch(void)
{
#if COMPUTE_LIB6
    return journal.tick;
#else
    return llp_generation;
#endif
}

// llp_stage has cancelled uploads and copied all code to executable
// banks. During admission the transfer prefix is exclusively ours.
// Never borrow the micro-preset cache or an editor upload outside recall.
static __attribute__((noinline,minsize)) unsigned llp_publish(const FxSetup *next)
{
    // ALNK is parked. Expose candidate tails before the first muted IRQ.
    // The full probe has its own sample-state snapshot. For direct opens
    // preserve ownership and control tags until validation succeeds.
    __typeof__(wet) prior_wet=wet;
    // A real open can replace worker bank descriptors. Share the
    // transaction's existing wet backup with probe_with_storage.
    if (wet.owner) memcpy(fx_transfer+sizeof fx_instances,wet_banks,sizeof wet_banks);
    __typeof__(sync_tails) prior_sync=sync_tails;
    __typeof__(sync_quiet) quiet;
    uint8_t reset[FX_BANKS];
    memcpy(quiet,sync_quiet,sizeof quiet);
    for (unsigned i=0;i<FX_BANKS;++i) reset[i]=fx_instances[i].value[LLFX_RESET];
    recall_probing=1;
    unsigned rc=fx_publish(next);
    recall_probing=0;
    if (rc && active_mode<0) {
        fm1_cpu1_wait();
        if (worker_busy()) { recall_optional=0; return FX_AUDIO_BUSY; }
        wet=prior_wet;
        if (wet.owner) memcpy(wet_banks,fx_transfer+sizeof fx_instances,sizeof wet_banks);
        // A shared ringing bank without room for a distinct voice can
        // have been scrubbed on direct start. Never revive erased audio.
        prior_sync.ringing&=~(sync_active(next)&next->retire&~sync_tails.ringing);
        sync_tails=prior_sync;
        memcpy(sync_quiet,quiet,sizeof quiet);
        for (unsigned i=0;i<FX_BANKS;++i) fx_instances[i].value[LLFX_RESET]=reset[i];
    }
    return rc;
}

// The clean target sets policy, including all pins, before an optional
// return is considered. Only start a combined graph at that same size.
static __attribute__((noinline,minsize,section(".xip_cold"))) unsigned llp_start_candidate(FxSetup *next)
{
    if (spill_plan(next,1)) {
        spill_plan(next,0);
        recall_probing=1;
        DmaDecision clean=plan_graph(next,requested_services(),fixed_mode,dsp_limit);
        recall_probing=0;
        if (clean.mode>=0 && !clean.over_period && !clean.warning) {
            spill_plan(next,1);
            recall_optional=modes[clean.mode].frames;
            unsigned rc=llp_publish(next);
            int retry=rc && recall_optional && active_mode<0;
            recall_optional=0;
            if (!retry) return rc;
            spill_plan(next,0);
        }
    }
    return llp_publish(next);
}

// A cursor write parks a graph that has already passed admission. Keep
// its muted restart out of steady qualification, retaining hardware stats.
static int llp_cursor_resume(int mode)
{
    adaptive_busy=1;
    int ok=store_resume_audio(mode);
    fm1_irq_off();
    if (ok) {
        memset(&dma_meter,0,sizeof dma_meter);
        dma_meter.fault_base=dma.stats->faults;
    }
    adaptive_busy=0;
    fm1_irq_on();
    return ok;
}

static __attribute__((noinline,minsize)) unsigned llp_cold_cursor(unsigned slot,unsigned scene,unsigned target_scene,const LlpPreset *create)
{
    unsigned old_slot=llp_selected;
    unsigned old_scene=llp_exists(old_slot) ? llp_last_scene(old_slot) : 0;
    if (!create && old_slot==slot && scene==old_scene && !(keep_last_state && llp_has_working())
#if COMPUTE_LIB6
        && journal.active==library.bank[bank_active].uid
#endif
        ) return FX_OK;
    uint32_t generation=llp_sound_epoch();
    int mode=park_audio(0,PARK_STARTED);
    if (mode<0) return FX_MODE;
    LlpWorking checkpoint;
    unsigned rc=FX_OK;
    if (keep_last_state) rc=llp_work_mount(&checkpoint);
    if (rc) return rc;
    int force=keep_last_state && old_slot==slot && llp_has_working();
    rc=llp_write_cursor(slot,scene,create,force);
    if (rc || llp_cursor_resume(mode)) return rc;
    if (resume_pressure && !worker_busy() && spill_detach()) {
        budget_changed|=1;
        if (llp_cursor_resume(mode)) return FX_OK;
    }

    // Audio restart failed after moving the cursor. Restore both the bank
    // selection and the eligibility of the previously saved working record.
    if (llp_exists(old_slot) && (old_slot!=slot || target_scene!=scene) &&
        (llp_write(slot,old_slot==slot ? old_scene : target_scene,NULL) ||
         llp_write(old_slot,old_scene,NULL))) return FX_IO;
    if (keep_last_state && checkpoint.magic && checkpoint.bank==generation && llp_sound_epoch()!=generation) {
        checkpoint.bank=llp_sound_epoch();
        if (llp_work_write(&checkpoint)) return FX_IO;
    }
    return FX_MODE;
}

#if COMPUTE_BLE
__attribute__((section(".xip_cold")))
#endif
static __attribute__((noinline,minsize)) unsigned llp_recall_cold(int slot,const LlpPreset *p,const LlpPreset *prior,
    int old_mode,int remember,unsigned cursor_scene,unsigned target_scene,FxSetup *next,unsigned *missing,
    uint8_t values[][sizeof fx_instances[0].value],FxProfileBackup *profiles)
{
    unsigned rc=llp_preflight(p);
    if (rc || worker_busy()) {
        recall_diagnostic.retry_status=rc ? rc : FX_AUDIO_BUSY;
        if (store_resume_audio(old_mode) && active_mode>=0) {
            recall_diagnostic.recovery=1;
            return recall_diagnostic.retry_status;
        }
        recall_diagnostic.recovery=5;
        return FX_MODE;
    }
    FxSetup retained={.enabled=0};
    LlpPreset restore=*prior;
    SmartGate prior_gate=gate;
    unsigned prior_clock=clock_domain,prior_missing=llp_missing;
    __typeof__(tap) prior_tap=tap;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *inst=fx_live.slot[i];
        if (!inst) {
            restore.slot[i].id=0; // A missing slot was silent in the original chain.
            continue;
        }
        memcpy(values[i],inst->value,sizeof values[i]);
        unsigned entry=llp_module_entry(fx_u32(inst->image+12));
        if (entry==STORE_SLOTS || library.entries[entry].size!=fx_u32(inst->image+8) ||
            library.entries[entry].file_crc!=inst->crc || store_file(entry,NULL,inst->image))
            retained.slot[i]=inst; // Never overwrite an image we cannot reconstruct.
    }

    llp_displace(&retained);
    *missing=0;
    rc=llp_stage(p,next,missing,NULL);
    if (llp_ram_error(rc)) {
        // The partial candidate may straddle holes left by the old preset.
        // Pack it from scratch only if the existing placements do not fit.
        *next=(FxSetup){.enabled=0};
        *missing=0;
        rc=llp_stage(p,next,missing,NULL);
    }
    if (!rc) {
        for (unsigned i=0;i<FX_SLOTS;++i)
            if (next->slot[i]) llp_restore_controls(next->slot[i],p,i);
        rc=llp_recall_limits(p,next);
    }
    if (!rc) {
        llp_settings(p);
        fx_graph_tempo(next);
        fx_profile_recall(next,profiles);
        preset_clock_set(recall_clock(p,next));
        rc=llp_publish(next);
        if (rc==FX_MODE && !worker_busy() && clock_domain==396 && active_mode<0) {
            preset_clock_set(360);
            if (clock_domain==360) rc=llp_publish(next);
        }
    }
    // Admission has completed. The foreground has not raised Master yet.
    // Keep Flash writes in a parked epoch and only move the real cursor.
    if (!rc && remember) rc=llp_cold_cursor(slot,cursor_scene,target_scene,NULL);
    if (!rc) { recall_diagnostic.recovery=2; return FX_OK; }
    recall_diagnostic.retry_status=rc;

    const char *reason=adaptive_warning ? adaptive_reason : "Preset rejected";
    if (active_mode>=0) stop_audio(); // The attempted graph is still muted.
    fm1_cpu1_wait();
    if (worker_busy()) { recall_diagnostic.recovery=5; return FX_MODE; }
    fx_profile_rollback(next,profiles);
    llp_displace(&retained);
    preset_clock_set(prior_clock);
    llp_settings(prior);
    gate=prior_gate;
    tap=prior_tap;
    FxSetup back=retained;
    unsigned lost=0;
    unsigned restored=llp_stage(&restore,&back,&lost,NULL);
    if (!restored && !lost) {
        for (unsigned i=0;i<FX_SLOTS;++i)
            if (back.slot[i]) {
                FxInstance *inst=back.slot[i];
                memcpy(inst->value,values[i],sizeof values[i]);
                // A repacked sequence may now live at a different address.
                if (fx_sequence(inst->image)) fx_bind_patterns(inst);
            }
        fx_graph_tempo(&back);
        fx_profile_recall(&back,NULL);
        restored=llp_publish(&back);
        if (!restored) {
            llp_missing=prior_missing;
            recall_diagnostic.recovery=3;
            if (rc==FX_MODE) adaptive_notice(reason);
            return rc;
        }
    }

    // Keep any irreplaceable images pinned and mute the effect graph. Follow
    // the normal hardware/Master fade and leave intentional tuner mute in place.
    llp_edit=*prior;
    llp_missing=prior_missing;
    for (unsigned i=0;i<FX_SLOTS;++i)
        if (restore.slot[i].id && !retained.slot[i]) llp_missing|=1u<<i;
    gate.enabled=0;
    FxSetup dry={.enabled=0};
    recall_diagnostic.recovery=llp_publish(&dry) ? 5 : 4;
    recall_raw=1;
    // Retain the protected allocations while playing the admitted dry route.
    fm1_irq_off();
    fx_live=retained;
    fm1_irq_on();
    adaptive_notice(recall_diagnostic.recovery==4 ? "Preset rejected; RAW THRU" : "Preset rejected; audio offline");
    return FX_MODE;
}

// ALNK is muted and the shared worker is idle. Reused instances keep their
// histories. Restore their control bytes too if the new route cannot start.
// The caller owns a private mutable working copy. Never pass the bank cache.
static __attribute__((minsize)) unsigned llp_recall(int slot,LlpPreset *p,int old_mode,int remember,int create_empty)
{
    unsigned target_scene=remember ? llp_last_scene(slot) : 0;
    // Loading A changes only the working copy. Preserve the bank cursor's
    // scene, and never override a recovered working snapshot.
    unsigned cursor_scene=p->scene;
    if (remember && !recall_last) p->scene=0;
    LlpPreset prior=llp_edit;
    llp_capture(&prior);
    FxSetup next={.enabled=0};
    unsigned missing=0,requested=0;
    if (worker_busy()) return store_resume_audio(old_mode) ? FX_AUDIO_BUSY : FX_MODE;
    spill_park();
    unsigned rc=llp_stage(p,&next,&missing,&requested);
    if (rc) llp_note_failure(slot,2,rc,&next,requested);
    FxProfileBackup profiles={0};
    uint8_t backup[FX_SLOTS][sizeof fx_instances[0].value];
    if (llp_ram_error(rc) && !create_empty) {
repack:
        memset(&profiles,0,sizeof profiles);
        rc=llp_recall_cold(slot,p,&prior,old_mode,remember,cursor_scene,target_scene,&next,&missing,backup,&profiles);
        if (rc) return rc;
        goto recalled;
    }
    if (!rc) {
        // Snapshot by source slot. The same LLFX can move or disappear,
        // and publication writes reset tags even to departing instances.
        for (unsigned i=0;i<FX_SLOTS;++i)
            if (fx_live.slot[i]) memcpy(backup[i],fx_live.slot[i]->value,sizeof backup[i]);
        for (unsigned i=0;i<FX_SLOTS;++i)
            if (next.slot[i]) llp_restore_controls(next.slot[i],p,i);
        SmartGate previous_gate=gate;
        __typeof__(tap) previous_tap=tap;
        unsigned previous_clock=clock_domain;
        FxSetup previous=fx_live;
        spill_plan(&next,0);
        rc=llp_recall_limits(p,&next);
        if (!rc) {
            llp_settings(p);
            fx_graph_tempo(&next);
            fx_profile_recall(&next,&profiles);
#if COMPUTE_LIB6
            if (remember && hint_log.dirty>=(hint_log.pages ? 12 : 4) && !llp_work_usb_active())
                hint_flush();
#endif
            preset_clock_set(recall_clock(p,&next));
            rc=llp_start_candidate(&next);
            if (rc==FX_MODE && !worker_busy() && clock_domain==396 && active_mode<0) {
                preset_clock_set(360);
                if (clock_domain==360) {
                    rc=llp_start_candidate(&next);
                    if (!rc) clock_notice="Stock: route retry";
                }
            }
        }
        // No selection log entry until the candidate actually ran. The
        // old slots remain intact until the next foreground allocation.
        int published=!rc;
        if (published && remember)
            rc=llp_cold_cursor(slot,cursor_scene,target_scene,create_empty ? p : NULL);
        if (rc) {
            llp_note_failure(slot,3,rc,NULL,0);
            if (published) {
                if (active_mode>=0) stop_audio();
                fm1_cpu1_wait();
                if (worker_busy()) { recall_diagnostic.recovery=5; return FX_MODE; }
                llp_displace(&previous);
            }
            if (clock_domain!=previous_clock && active_mode<0) preset_clock_set(previous_clock);
            llp_settings(&prior);
            fx_profile_rollback(&next,&profiles);
            gate=previous_gate;
            tap=previous_tap;
            for (unsigned i=0;i<FX_SLOTS;++i)
                if (previous.slot[i]) memcpy(previous.slot[i]->value,backup[i],sizeof backup[i]);
            fx_controls_written();
            if (published) {
                recall_diagnostic.recovery=llp_publish(&previous) ? 5 : 1;
                return recall_diagnostic.recovery==1 ? rc : FX_MODE;
            }
            // A late CAB lease or optional trial snapshot can fail even
            // after every slot was staged. Repack once, like early OOM.
            if (llp_ram_error(rc) && !create_empty && active_mode<0) {
                next=(FxSetup){0};
                goto repack;
            }
        }
    }
    if (rc) {
        recall_diagnostic.recovery=store_resume_audio(old_mode) ? 1 : 5;
        return recall_diagnostic.recovery==1 ? rc : FX_MODE;
    }
recalled:
    recall_raw=0;
    fx_drop_contacts(7);
    fm1_irq_off();
    midi_voice_clear(midi_voice_instances);
    // Both recall paths have committed, including cursor persistence. Keep
    // the event on bypassed instances until their next synchronous call.
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *inst=fx_live.slot[i];
        if (!inst || inst->image[35] || fx_parameter_offset(inst->image) ||
            (inst->image[33]!=2 && inst->image[33]!=3)) continue;
        uint16_t seq=llfx_recall_seq(inst->value)+1;
        if (!seq) seq=1; // Zero means no saved snapshot (also older hosts).
        memcpy(inst->value+LLFX_RECALL_VALUES,inst->value,FX_CONTROL_BYTES);
        memcpy(inst->value+LLFX_RECALL_SEQ,&seq,sizeof seq);
    }
    fm1_irq_on();
    preset_changed();
    llp_active=slot;
    llp_edit=*p;
    llp_track_scene();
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
    if (old_mode>=0 && store_audio_restarted) store_audio_restarted=STORE_AUDIO_RECALLED;
    if (page==DIRECT_VIEW) panel_home();
    chain_recalled();
    if (page==FX_VIEW || page==FX_EDIT) {
        if (fx_live.slot[fx_selected]) panel_effect_open(fx_selected);
        else panel_select_remaining();
    }
    return rc;
}

static unsigned llp_load_transaction(unsigned slot,int create_empty)
{
    int old_mode=store_supported ? park_preset_audio() : -2;
    if (old_mode==-2) {
        llp_note_failure(slot,1,FX_AUDIO_BUSY,NULL,0);
        recall_diagnostic.recovery=active_mode>=0 ? 1 : 5;
        return FX_IO;
    }
    unsigned rc=llp_ready ? FX_OK : llp_mount();
    if (!rc && (slot>=LLP_SLOTS || llp_exists(slot)==create_empty)) rc=FX_ORDER;
    if (!rc) rc=llp_flush_scene();
    if (!rc) rc=llp_cache(slot);
    if (rc) {
        llp_note_failure(slot,1,rc,NULL,0);
        recall_diagnostic.recovery=store_resume_audio(old_mode) ? 1 : 5;
        return recall_diagnostic.recovery==1 ? rc : FX_MODE;
    }
    LlpPreset preset;
    if (create_empty) llp_empty_defaults(&preset);
    else preset=LLP_VALUE(slot);
    return llp_recall(slot,&preset,old_mode,1,create_empty);
}

static __attribute__((noinline,minsize)) unsigned llp_load(unsigned slot,int create_empty)
{
    live_target=0;
#if DMA_EVIDENCE
    unsigned serial=dma_serial,from=llp_active+1,previous=dma_frames(active_mode);
    DmaSource source=dma_source();
    unsigned failures=dma_load_failures;
#endif
    unsigned rc=llp_load_transaction(slot,create_empty);
#if DMA_EVIDENCE
    int failed=failures!=dma_load_failures;
    // A cold restore may itself publish a graph. Keep its decision intact
    // and append a separate transaction result for the rejected target.
    if (serial==dma_serial || (rc && recall_diagnostic.recovery>=3)) {
        DmaEvent e={.previous=previous,.actual=dma_frames(active_mode)};
        dma_log_event(&e,source,NULL);
    }
    DmaEntry *r=dma_last();
    r->from=from;
    r->to=slot+1;
    r->status=rc;
    r->event.actual=dma_frames(active_mode);
    if (failed) {
        r->stage=recall_diagnostic.stage | (recall_diagnostic.status<<2);
        r->rollback=recall_diagnostic.recovery;
        r->retry=recall_diagnostic.retry_status;
    }
#endif
    return rc;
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
    *work=(LlpWorking){.origin=llp_active<0 ? LLP_SLOTS : llp_active,.bank=llp_sound_epoch(),.preset=llp_edit};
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

#if COMPUTE_LIB6
// Single effects and edits may never be followed by another recall. Use
// the checkpoint silence detector without altering its threshold or
// consuming the observation belonging to a scene or working snapshot.
static __attribute__((noinline,minsize,section(".xip_cold"))) void hint_idle(void)
{
    if (!llp_scene_pending && !llp_work_quiet_limit && hint_log.dirty && hint_log.scope && hint_available() && hint_log.pages<HINT_PAGES &&
        usb_ms-hint_log.written>=WORK_WRITE_MS && !llp_work_usb_active() && active_mode>=0 &&
        !wet.owner && !sync_tails.ringing && !spl.candidates && !spl.owner && !nam_lane.owner) {
        if (llp_quiet_frames<0) {
            hint_log.observing=1;
            llp_quiet_frames=0;
        }
        if (!llp_work_can_park()) return;
        llp_work_parking=1;
        int mode=park_audio(llp_work_can_park,0);
        if (mode>=0) {
            hint_flush();
            if (!store_resume_audio(mode)) adaptive_notice(audio_stop_reason);
            else fade_from_silence();
        }
        llp_work_parking=0;
    }
    if (hint_log.observing && !llp_scene_pending && !llp_work_quiet_limit) llp_quiet_frames=-1;
    hint_log.observing=0;
}
#endif

// Reuse a foreground Flash pause when one is already in effect. Otherwise
// wait for measured idle audio, then park and resume the same I2S stream.
static __attribute__((noinline,minsize)) void llp_work_checkpoint(int flash_ready)
{
    if (!keep_last_state) return;
    if (recall_raw) {
        work_wait="Preset recovery required";
        return;
    }
    if (!store_supported || !llp_ready) {work_wait="Storage unavailable"; return;}
    uint32_t now=usb_ms;
    LlpWorking work;
    llp_capture_work(&work);
    work_unsaved=llp_active==LLP_TEMP || work.dirty;
    uint32_t hash=llp_work_hash(&work);
    int known=work_known && work_saved_bank==work.bank;
    int bank_has_state=llp_active>=0 && llp_selected==(unsigned)llp_active &&
        (recall_last ? llp_last_scene(llp_active) : 0)==work.preset.scene && !work.dirty;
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
        mode=park_audio(llp_work_can_park,0);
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
static unsigned llp_restore_work(LlpWorking *work,int mode)
{
    int slot=work->origin==LLP_SLOTS ? LLP_TEMP : work->origin;
    LlpPreset baseline;
    if (slot>=0 && !llp_exists(slot)) return store_resume_audio(mode) ? FX_ORDER : FX_MODE;
    if (work->dirty && slot>=0) {
        unsigned rc=llp_cache(slot);
        if (rc) return store_resume_audio(mode) ? rc : FX_MODE;
        baseline=LLP_VALUE(slot);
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
    if (!rc && work.bank!=llp_sound_epoch()) {work_restore="Checkpoint outdated"; rc=FX_ORDER;}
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
    live_target=0;
    if (scene>=4 || !llp_has_working()) return FX_ORDER;
    if (scene==llp_edit.scene) return FX_OK;
    llp_capture(&llp_edit);
    FxSetup next=fx_live;
    next.enabled=llp_edit.enabled[scene] & ~llp_missing;
    if (next.enabled!=fx_live.enabled) {
        unsigned rc=fx_publish_route(&next,DMA_HOLD);
        if (rc) return rc;
    }
    fx_drop_contacts(1);
    fm1_irq_off();
    midi_voice_clear(midi_voice_instances);
    fm1_irq_on();
    llp_edit.scene=scene;
    llp_learning=0;
    llp_track_scene();
    return FX_OK;
}

static int llp_start(int startup)
{
    (void)startup;
    memset(&auto_tap,0,sizeof auto_tap);
    preset_bpm=LLFX_DEFAULT_BPM;
    fx_set_tempo(preset_bpm);
    midi_bpm_on=0;
    memset(&tempo_clock,0,sizeof tempo_clock);
    memset(midi_bank,0,sizeof midi_bank);
    memset(midi_down,0,sizeof midi_down);
    llp_empty_defaults(&llp_edit);
    preset_fixed_mode=-1;
    fixed_mode=effective_fixed(preset_fixed_mode);
    saved_sound=llp_edit;
    llp_active=-1;
    llp_scene_pending=0;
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
#if COMPUTE_LIB6
    if (startup) hint_mount();
#endif
    if (keep_last_state && !llp_recover_work()) return 1;
    if (!llp_exists(llp_selected)) {
#if COMPUTE_LIB6
        llp_active=LLP_TEMP;
#endif
        return 0;
    }
    unsigned rc=llp_apply(llp_selected);
    if (rc) adaptive_notice("Preset load failed");
    return 1;
}

static int llp_boot(void) { return llp_start(0); }
static int llp_boot_chain(void)
{
    int restored=llp_start(1);
    if (!midi_saved && llp_ready && (!restored || llp_has_working())) {
        // Pre-global firmware stored channel and Scene Select in the preset.
        // Keep its other commands off, even if the old scene CC is now a default.
        if (restored) midi_global=(MidiGlobal){{llp_edit.channel,llp_edit.scene_cc,
            MIDI_OFF,MIDI_OFF,MIDI_OFF,MIDI_OFF,MIDI_OFF,MIDI_OFF,MIDI_OFF,MIDI_OFF}};
        if (midi_save()) adaptive_notice("MIDI save failed");
    }
    // Recall mounts the library when it stages a preset. With no preset
    // to stage, mount the catalog for the empty chain.
    if (!restored && store_supported && !store_ready) store_mount();
    return restored;
}

#include "midi_commands.h"
