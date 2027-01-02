// SPDX-License-Identifier: GPL-3.0-only
static const char *const llp_labels[LLP_MENU_COUNT]={
    "SAVE","LOAD","NEW EMPTY","SAVE AS","RENAME","COLOR","SCENE","COPY SCENE TO","BACK"
};
static unsigned llp_field, llp_value, llp_editing;
static const char *llp_message;
static char preset_receipt[34] __attribute__((section(".noinit")));

static uint32_t receipt_at;

static const char *playing_receipt(void)
{
    if (llp_message!=preset_receipt) return 0;
    if (fm1_ticks()-receipt_at<1200000u*FM1_TICKS_PER_US) return preset_receipt;
    llp_message=0;
    return 0;
}

static void pref_saved(unsigned logo,unsigned value)
{
    const char *result=logo ? (value ? "Logo saved: ON" : "Logo saved: OFF") :
                              (value ? "Default saved: Live" : "Default saved: Chain");
    char *end=preset_receipt;
    while ((*end++=*result++)) {}
    receipt_at=fm1_ticks();
    llp_message=preset_receipt;
}

static char *slot_number(char *out,unsigned slot)
{
    if (slot<LLP_SLOTS) {
        *out++='0'+slot/10;
        *out++='0'+slot%10;
    } else { *out++='-'; *out++='-'; }
    *out=0;
    return out;
}

static unsigned first_free_preset(void)
{
    unsigned slot=0;
    while (slot<LLP_SLOTS && llp_exists(slot)) ++slot;
    return slot;
}
static char name_draft[FX_SLOTS+1] __attribute__((section(".noinit")));
static uint8_t name_at, draft_color;
static uint32_t draft_epoch;
static unsigned save_then_origin;
enum { AS_SLOT=1, AS_OPTIONS, AS_NAME, AS_COLOR };
static uint8_t copy_action;
enum { DIRECT_EMPTY, DIRECT_MISSING, DIRECT_MANAGE, DIRECT_ADD, DIRECT_REPLACE, DIRECT_MICRO, DIRECT_MICRO_NAME };
enum { MANAGE_REPLACE, MANAGE_REMOVE, MANAGE_PRESET, MANAGE_BACK, MANAGE_COUNT };
static unsigned direct_level, direct_slot, direct_choice, direct_action;
static unsigned direct_id, direct_revision;
static uint8_t quick_replace, manage_origin;
static const char *direct_message;

static void micro_panel_save(void);
static MicroRecord micro_original __attribute__((section(".fx_states")));
static MicroRecord micro_last __attribute__((section(".fx_states")));
// Both pickers rebuild their index on entry and cannot be open together.
static union {
    uint8_t micro[32+MICRO_USERS];
    uint8_t modules[STORE_SLOTS];
} panel_index __attribute__((section(".panel.scratch")));
static unsigned micro_count;
static FxInstance *micro_target;
static uint32_t micro_target_crc;
static int editing_copy_name(void) {return llp_field==LLP_SAVE_AS && llp_editing==AS_NAME;}
static const char letters[]=" ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.";

static int has_chain(void)
{
    for (unsigned i=0;i<FX_SLOTS;++i) if (fx_live.slot[i]) return 1;
    return llp_missing!=0;
}

static void llp_panel_open(void)
{
    save_then_load=-1;
    page=LLP_VIEW;
    llp_editing=0;
    llp_field=llp_active<0 ? LLP_SAVE_AS : LLP_SAVE;
    llp_message=0;
}

// An unaddressed preset offers SAVE AS in place of SAVE, once.
static unsigned preset_rows(void)
{
    return LLP_MENU_COUNT-(llp_active<0);
}

static unsigned preset_action(unsigned row)
{
    if (llp_active>=0) return row;
    return row==0 ? LLP_SAVE_AS : row+(row>=LLP_SAVE_AS);
}

static unsigned preset_row(void)
{
    if (llp_active>=0) return llp_field;
    return llp_field==LLP_SAVE_AS ? 0 : llp_field-(llp_field>LLP_SAVE_AS);
}

static void llp_panel_turn(int step, int shifted)
{
    llp_message=0;
    if ((llp_editing && llp_field==LLP_NAME) || editing_copy_name()) {
        unsigned i=0;
        while (letters[i] && letters[i]!=name_draft[name_at]) ++i;
        unsigned n=sizeof letters;
        i=(i+n+step*(shifted ? 10 : 1))%n;
        name_draft[name_at]=letters[i];
        return;
    }
    if (llp_field==LLP_SAVE_AS && llp_editing==AS_OPTIONS) {copy_action=wrapped(copy_action,step,3); return;}
    if (llp_field==LLP_SAVE_AS && llp_editing==AS_COLOR) {draft_color=wrapped(draft_color,step,PRESET_COLORS); return;}
    if (llp_editing && llp_field==LLP_OVERCLOCK) {llp_value=wrapped(llp_value,step,3); return;}
    if (llp_editing && llp_field==LLP_COLOR) {llp_value=wrapped(llp_value,step,PRESET_COLORS); return;}
    if (llp_editing && (llp_field==LLP_LONG_TAP_MUTE || llp_field==LLP_MIDI_BPM)) {llp_value^=1; return;}
    if (llp_editing && llp_field==LLP_BPM) {
        int value=(int)llp_value+step*(shifted?10:1);
        llp_value=value<LLFX_MIN_BPM ? LLFX_MIN_BPM : value>LLFX_MAX_BPM ? LLFX_MAX_BPM : value;
        return;
    }
    if (!llp_editing) {
        llp_field=preset_action(wrapped(preset_row(),step,preset_rows()));
    }
    else {
        unsigned count=(llp_field==LLP_SCENE || llp_field==LLP_COPY_SCENE) ? 4 : llp_field==LLP_CHANNEL ? 16 : llp_field==LLP_CC ? 128 : LLP_SLOTS;
        if (shifted && count >= 10) step *= 10;
        llp_value=wrapped(llp_value,step,count);
    }
}

static __attribute__((noinline,minsize)) const char *module_result(unsigned rc)
{
    switch (rc) {
    case FX_OK: return "OK";
    case FX_FORMAT: return "Invalid LLFX file";
    case FX_ABI: return "LLFX incompatible";
    case FX_BOUNDS: return "Invalid slot or bounds";
    case FX_CRC: return "Checksum mismatch";
    case FX_ORDER: return "Slot or library changed";
    case FX_MODE: return adaptive_warning ? adaptive_reason : "Audio mode rejected";
    case FX_FULL: return "Flash storage full";
    case FX_IO: return "Flash I/O error";
    case FX_DAMAGED: return "Damaged module";
    case FX_STATE_RAM: return "No contiguous state RAM";
    case FX_CODE_RAM: return "No contiguous code RAM";
    case FX_INSTANCES: return "No free FX instances";
    case FX_SLOT_USED: return "Slot already occupied";
    case FX_PARALLEL: return "Check Split / Merge";
    case FX_INSTANCE_LIMIT: return "Instance limit";
    case FX_AUX_BUSY: return "AUX port occupied";
    case FX_UPDATE_PENDING: return "Installed; reload preset";
    case FX_NOT_INSTALLED: return "Module missing/changed";
    case FX_AUDIO_BUSY: return "Audio did not stop";
    default: return "Unknown load error";
    }
}

static void llp_panel_result(unsigned rc)
{
    llp_message=rc==FX_OK ? "OK" : rc==FX_ORDER ? "Check preset slot" :
                rc==FX_FULL ? "Preset bank full" : module_result(rc);
    panel_dirty=1;
}

static int name_is_open(void)
{
    return (page==DIRECT_VIEW && direct_level==DIRECT_MICRO_NAME) || (page==LLP_VIEW && ((llp_field==LLP_NAME && llp_editing) || editing_copy_name()));
}

static void name_done(void)
{
    if (page==DIRECT_VIEW && direct_level==DIRECT_MICRO_NAME) {micro_panel_save(); return;}
    if (editing_copy_name()) {copy_action=0; llp_editing=AS_OPTIONS; panel_dirty=1; return;}
    unsigned length=0;
    while (length<FX_SLOTS && name_draft[length]) ++length;
    llp_panel_result(rename_preset((const uint8_t *)name_draft,length));
    llp_editing=0;
}

static unsigned llp_panel_push(void)
{
    unsigned rc=FX_OK;
    if (llp_field==LLP_BACK) {panel_home(); service=PRESET_SERVICE; return FX_OK;}
    if (llp_field==LLP_SAVE && llp_active<0) llp_field=LLP_SAVE_AS;
    if (llp_field==LLP_SAVE_AS) {
        if (!llp_editing) {
            llp_value=first_free_preset();
            if (llp_value==LLP_SLOTS) llp_value=llp_active<0 ? 0 : wrapped(llp_active,1,LLP_SLOTS);
            llp_editing=AS_SLOT;
        } else if (llp_editing==AS_SLOT) {
            if ((int)llp_value==save_then_load) {llp_message="Choose another slot"; return FX_ORDER;}
            if ((int)llp_value==llp_active) {llp_message="Use Save for this slot"; return FX_ORDER;}
            preset_name(&llp_edit,name_draft);
            name_at=0; draft_color=preset_color(&llp_edit); draft_epoch=preset_epoch;
            llp_editing=AS_OPTIONS; copy_action=0;
        } else if (llp_editing==AS_OPTIONS && copy_action) {
            name_at=0; llp_editing=copy_action==1 ? AS_NAME : AS_COLOR;
        } else if (llp_editing==AS_COLOR) {
            llp_editing=AS_OPTIONS; copy_action=0;
        } else if (llp_editing==AS_NAME) {
            if (!name_draft[name_at] || name_at+1==FX_SLOTS) name_done();
            else ++name_at;
        } else if (draft_epoch!=preset_epoch) {
            llp_editing=AS_SLOT; llp_message="Bank changed: reselect"; return FX_ORDER;
        } else return request_preset(ASK_SAVE_AS,llp_value);
        llp_message=0; panel_dirty=1;
        return FX_OK;
    }
    if (llp_field==LLP_NAME) {
        if (!llp_editing) {
            preset_name(&llp_edit,name_draft);
            name_at=0; llp_editing=1; llp_message=0;
        } else if (!name_draft[name_at] || name_at+1==FX_SLOTS) {
            unsigned length=name_at+!!name_draft[name_at];
            rc=rename_preset((const uint8_t *)name_draft,length);
            llp_panel_result(rc);
            llp_editing=0;
        } else ++name_at;
        return rc;
    }
    if (llp_field==LLP_NEW_EMPTY) {
        return request_preset(ASK_NEW,LLP_SLOTS);
    } else if (llp_field==LLP_SAVE) rc=sound_changed() ? llp_save(llp_active,0) : FX_OK;
    else if (!llp_editing) {
        llp_editing=1;
        llp_message=0;
        llp_value=llp_field==LLP_OVERCLOCK ? preset_clock_mode(&llp_edit) : llp_field==LLP_COLOR ? preset_color(&llp_edit) : (llp_field==LLP_SCENE || llp_field==LLP_COPY_SCENE) ? llp_edit.scene : llp_field==LLP_CHANNEL ? llp_edit.channel :
                  llp_field==LLP_LONG_TAP_MUTE ? !llp_edit.long_tap_unmuted : llp_field==LLP_MIDI_BPM ? midi_bpm_on : llp_field==LLP_BPM ? preset_bpm : llp_field==LLP_CC ? llp_edit.scene_cc : llp_active<0 ? 0 : (unsigned)llp_active;
        return rc;
    } else {
        llp_editing=0;
        if (llp_field==LLP_LOAD) return request_preset(llp_exists(llp_value) ? ASK_LOAD : ASK_CREATE,llp_value);
        if (llp_field==LLP_OVERCLOCK) set_preset_clock_mode(&llp_edit,llp_value);
        if (llp_field==LLP_COLOR) set_preset_color(&llp_edit,llp_value);
        if (llp_field==LLP_SCENE) rc=llp_scene(llp_value);
        if (llp_field==LLP_LONG_TAP_MUTE) llp_edit.long_tap_unmuted=!llp_value;
        if (llp_field==LLP_MIDI_BPM) rc=llp_set_midi_bpm(llp_value);
        if (llp_field==LLP_BPM) rc=llp_set_bpm(llp_value);
        if (llp_field==LLP_CHANNEL) llp_edit.channel=llp_value;
        if (llp_field==LLP_CC) rc=llp_set_scene_cc(llp_value);
        if (llp_field==LLP_COPY_SCENE) {
            if (!llp_has_working()) rc=FX_ORDER;
            else {
                llp_capture(&llp_edit);
                llp_edit.enabled[llp_value]=llp_edit.enabled[llp_edit.scene];
            }
        }
    }
    llp_panel_result(rc);
    if (!rc && llp_field==LLP_SAVE) {
        panel_home();
        memcpy(preset_receipt,"Saved ",6);
        slot_number(preset_receipt+6,llp_active);
        receipt_at=fm1_ticks();
        llp_message=preset_receipt;
    }
    return rc;
}

enum { LOGO_OFF_MARKER=0x46464f4c, LIVE_LOGO_ON=0x4c495601, LIVE_LOGO_OFF=0x4c495600 };
_Static_assert(PANEL_PREFS_HI<=0xa3000,"panel preferences must fit below VM");
static int prefs_read(uint32_t *word);
static int prefs_write(uint32_t word);
#if !COMPUTE_BLE
static int prefs_write_eq(uint32_t marker,const MasterEqPrefs *eq);
#endif
static void master_eq_prefs_read(void);
static int master_eq_prefs_write(void);

enum { PANEL_PREFS_TAG=0x43540000, PREFS_CHANGE=8, PREFS_KEEP=10, PREFS_CLOCK=11, PREFS_THRU=13, PREFS_RANGE=14, PREFS_LATENCY=17, GLOBAL_LATENCY=5 };
static const char *const preset_change_labels[]={"0 AUTO DISCARD","1 FOOT CONFIRM","2 MANUAL CONFIRM"};

// The legacy marker encodes PRESET. Other codes use three bits of
// the marker within the existing preferences word.
static unsigned prefs_latency(uint32_t word)
{
    return ((word^PANEL_PREFS_TAG)>>PREFS_LATENCY)&7;
}

static int prefs_tagged(uint32_t word)
{
    return ((word^PANEL_PREFS_TAG)&0xfff00000u)==0 && prefs_latency(word)<LATENCY_OVERRIDE_COUNT && ((word>>PREFS_RANGE)&7)<MASTER_RANGE_COUNT && ((word>>PREFS_CHANGE)&3)<3 && ((word>>PREFS_CLOCK)&3)<3 &&
           ((word&255)>>2)<=TUNE_A4_MAX-TUNE_A4_MIN;
}

static int prefs_valid(uint32_t word)
{
    return word==UINT32_MAX || word==LOGO_OFF_MARKER || word==LIVE_LOGO_ON ||
           word==LIVE_LOGO_OFF || prefs_tagged(word);
}

static void prefs_decode(uint32_t word)
{
    logo_enabled=word!=LOGO_OFF_MARKER && word!=LIVE_LOGO_OFF;
    default_live=word==LIVE_LOGO_ON || word==LIVE_LOGO_OFF;
    unsigned offset=(word&255u)>>2;
    tuner.reference_offset=0;
    preset_change=PRESET_FOOT_CONFIRM;
    keep_last_state=midi_clock_source=midi_thru=0;
    master_range=MASTER_RANGE_UNITY;
    latency_override=LATENCY_PRESET;
    if (prefs_tagged(word)) {
        latency_override=prefs_latency(word);
        // Zero in this field is the legacy setting, which migrates to unity.
        master_range=(((word>>PREFS_RANGE)&7)+MASTER_RANGE_UNITY)%MASTER_RANGE_COUNT;
        preset_change=(((word>>PREFS_CHANGE)&3)+1)%3;
        keep_last_state=(word>>PREFS_KEEP)&1;
        midi_clock_source=(word>>PREFS_CLOCK)&3;
        midi_thru=(word>>PREFS_THRU)&1;
        logo_enabled=word&1;
        default_live=(word>>1)&1;
        tuner.reference_offset=(int)offset+TUNE_A4_MIN-TUNE_A4_DEFAULT;
    }
    midi_reset_clock();
    saved_reference_offset=tuner.reference_offset;
    live_mode=default_live;
}

static void prefs_load(void)
{
    uint32_t word;
    if (!store_supported || prefs_read(&word)) word=UINT32_MAX;
    prefs_decode(word);
    master_eq_prefs_read();
    master_eq_prefs=master_eq_saved;
    master_eq_publish();
}

static uint32_t prefs_word(unsigned logo,unsigned live,unsigned change,unsigned keep,unsigned clock,unsigned thru,unsigned range,unsigned override)
{
    uint32_t word=PANEL_PREFS_TAG | ((TUNE_A4_DEFAULT+tuner.reference_offset-TUNE_A4_MIN)<<2) | (live<<1) | logo;
    word |= ((change+2)%3)<<PREFS_CHANGE | keep<<PREFS_KEEP | clock<<PREFS_CLOCK | thru<<PREFS_THRU;
    word |= ((range+MASTER_RANGE_COUNT-MASTER_RANGE_UNITY)%MASTER_RANGE_COUNT)<<PREFS_RANGE;
    return word ^ (override<<PREFS_LATENCY);
}

static int prefs_save_config(unsigned logo,unsigned live,unsigned change,unsigned keep,unsigned clock,unsigned thru,unsigned range)
{
    int mode=llp_pause();
    if (mode==-2) return -1;
    uint32_t word;
    uint32_t desired=prefs_word(logo,live,change,keep,clock,thru,range,latency_override);
    int rc=prefs_write(desired) || prefs_read(&word) || word!=desired;
    if (!rc) {
        logo_enabled=logo; default_live=live; saved_reference_offset=tuner.reference_offset;
        preset_change=change;
        master_range=range;
        if (midi_clock_source!=clock) {
            midi_clock_source=clock;
            midi_reset_clock();
        }
        midi_thru=thru;
        if (keep_last_state!=keep) {
            keep_last_state=keep;
            llp_work_observe(0);
            if (!keep) llp_quiet_frames=llp_scene_pending ? 0 : -1;
        }
    }
    if (!rc) llp_work_checkpoint(1);
    return store_resume_audio(mode) ? rc : 1;
}

// Keep the Flash write and DMA switch in the same muted transaction.
static __attribute__((noinline,minsize)) unsigned prefs_apply_latency(unsigned value,uint32_t desired)
{
    if (!store_supported) return FX_IO;
    unsigned prior=latency_override, clock=clock_domain;
    int mode=llp_pause();
    if (mode==-2) return FX_AUDIO_BUSY;
    uint32_t before, after;
    unsigned rc=FX_IO;
    if (prefs_read(&before)) goto resume;

    int fixed=effective_fixed(preset_fixed_mode);
    if (value!=prior) {
        latency_override=value;
        fixed=effective_fixed(preset_fixed_mode);
        if (preset_clock_mode(&llp_edit)==OC_AUTO) {
            llp_capture(&llp_edit);
            preset_clock_set(recall_clock(&llp_edit,&fx_live));
        }
        unsigned services=requested_services();
        DmaDecision decision=plan_graph_for(&fx_live,services,fixed,dsp_limit,0,DMA_EDIT);
        if (decision.mode<0 && !dma_can_probe(&decision,services)) {
            adaptive_notice(decision.reason);
            rc=FX_MODE;
            goto rollback;
        }
    }

    if (!prefs_write(desired) && !prefs_read(&after) && after==desired) {
        if (value==prior) {
            if (store_resume_audio(mode)) return FX_OK;
            rc=FX_MODE;
        } else {
            rc=commit_latency(&fx_live,&guitar_route,fixed,dsp_limit,DMA_EDIT);
            if (!rc) return FX_OK;
        }
        fm1_cpu1_wait();
    }
    if (prefs_write(before)) rc=FX_IO;

rollback:
    latency_override=prior;
    if (clock!=clock_domain) preset_clock_set(clock);
resume:
    if (!store_resume_audio(mode)) {
        adaptive_notice(audio_stop_reason);
        return FX_MODE;
    }
    if (rc==FX_IO) adaptive_notice("Flash write failed");
    return rc;
}

static unsigned set_latency_override(unsigned value)
{
    if (value>=LATENCY_OVERRIDE_COUNT) return FX_BOUNDS;
    if (value==latency_override) return FX_OK;
    uint32_t word=prefs_word(logo_enabled,default_live,preset_change,keep_last_state,
                             midi_clock_source,midi_thru,master_range,value);
    return prefs_apply_latency(value,word);
}

#if COMPUTE_BLE
static unsigned editor_midi_config(unsigned clock,unsigned thru)
{
    if (clock==midi_clock_source && thru==midi_thru) return FX_OK;
    return prefs_save_config(logo_enabled,default_live,preset_change,keep_last_state,clock,thru,master_range) ? FX_IO : FX_OK;
}
#endif

static int prefs_save_all(unsigned logo,unsigned live,unsigned change,unsigned keep)
{
    return prefs_save_config(logo,live,change,keep,midi_clock_source,midi_thru,master_range);
}

#if COMPUTE_LIB6
#include "bank_control.h"
#endif
static unsigned global_value(unsigned item)
{
    switch (item) {
#if COMPUTE_LIB6
    case GLOBAL_BANK: return bank_active;
#endif
    case 0: return preset_change;
    case 1: return keep_last_state;
    case 2: return midi_clock_source;
    case 3: return midi_thru;
    case GLOBAL_VIEW: return live_numbers;
    case GLOBAL_FSW: return live_fsw;
    case GLOBAL_RECALL: return recall_last;
    case GLOBAL_LATENCY: return latency_override;
    default: return master_range;
    }
}

static const char *global_label(unsigned item,unsigned value)
{
    static const char *const clocks[]={"USB","Internal",
#if COMPUTE_BLE
                                      "BLE"
#else
                                      "BLE (reserved)"
#endif
    };
    static const char *const feet[]={"SCENES","PRESETS","PRESETS IF EXT","SCENES IF EXT"};
    if (item==GLOBAL_VIEW) return value ? "NUMBERS" : "SCENES";
    if (item==GLOBAL_FSW) return feet[value];
    if (item==GLOBAL_RECALL) return value ? "LAST USED" : "ALWAYS A";
#if COMPUTE_LIB6
    if (item==GLOBAL_BANK) return value<BANK_COUNT && library.bank[value].uid ? library.bank[value].name : "DEFAULT";
#endif
    if (item==0) return preset_change_labels[value];
    if (item==2) return clocks[value];
    static const char *const ranges[]={"-12 dB","-6 dB","0 dB","+6 dB","+12 dB"};
    if (item==4) return ranges[value];
    if (item==GLOBAL_LATENCY)
        return value==LATENCY_PRESET ? "PRESET" : value==LATENCY_SAFE ? "AUTO SAFE" : latency_labels[value+1];
    return value ? "ON" : "OFF";
}

static int prefs_save(unsigned logo,unsigned live)
{
    return prefs_save_all(logo,live,preset_change,keep_last_state);
}

// Batch encoder detents into one global Flash write, or flush on leaving the tuner.
static void tuner_prefs_service(void)
{
    if (page==TUNER && fm1_ticks()-tuner_adjusted_at<1000000u*FM1_TICKS_PER_US) return;
    if (prefs_save(logo_enabled,default_live)) {
        tuner.reference_offset=saved_reference_offset;
        adaptive_notice("Tuner save failed");
        panel_dirty=1;
    }
}

static unsigned next_used_preset(unsigned slot,int step)
{
    for (unsigned n=0;n<LLP_SLOTS;++n) {
        slot=wrapped(slot,step,LLP_SLOTS);
        if (llp_exists(slot)) return slot;
    }
    return LLP_SLOTS;
}

static void live_bank_turn(int step)
{
    unsigned candidate=next_used_preset(llp_value,step);
    if (candidate<LLP_SLOTS) llp_value=candidate;
    llp_message=0;
}

// One detent at a time, using only the resident directory. The working
// sound, scene, DSP graph and PRESET CHANGE policy stay with the caller.
static void live_turn(int step)
{
    unsigned start=live_target ? live_target-1 : llp_active>=0 ? (unsigned)llp_active :
                   step<0 ? 0 : LLP_SLOTS-1;
    unsigned slot=next_used_preset(start,step);
    live_target=slot<LLP_SLOTS && (int)slot!=llp_active ? slot+1 : 0;
    live_turned=fm1_ticks();
    panel_dirty=1;
}

static void live_commit(void)
{
    unsigned slot=live_target-1;
    live_target=0;
    panel_dirty=1;
    if (live_mode && page==PLAY && !tap_mode && llp_exists(slot))
        request_preset(ASK_LOAD,slot);
}

static void live_service(uint32_t ticks)
{
    if (!live_mode || page!=PLAY || tap_mode
#if COMPUTE_BLE
        || bt.prompt
#endif
    ) live_target=0;
    else if (ticks-live_turned>=150000u*FM1_TICKS_PER_US) live_commit();
}

static void live_bank_open(void)
{
    llp_panel_open();
    if (llp_active<0 && next_used_preset(0,1)==LLP_SLOTS) {panel_dirty=1; return;}
    llp_field=LLP_LOAD;
    llp_editing=1;
    llp_value=llp_active>=0 ? (unsigned)llp_active : 0;
    page=LIVE_BANK;
    if (llp_active<0) {
        llp_value=LLP_SLOTS-1;
        live_bank_turn(1);
    }
    panel_dirty=1;
}

static void preset_step(int step)
{
    unsigned start=llp_active<0 ? (step>0 ? LLP_SLOTS-1 : 0) : (unsigned)llp_active;
#if COMPUTE_BLE
    if (bt.refused_slot_plus_one && bt.refused_epoch==preset_epoch && !worker_online())
        start=bt.refused_slot_plus_one-1;
#endif
    unsigned slot=next_used_preset(start,step);
#if COMPUTE_BLE
    if ((int)slot==llp_active) bt.refused_slot_plus_one=0;
#endif
    if (slot<LLP_SLOTS && (int)slot!=llp_active) {
        request_preset(ASK_LOAD,slot);
        if (page==CONFIRM_VIEW) confirm_foot=step>0 ? FOOT_UP : FOOT_DOWN;
    }
    panel_dirty=1;
}

static int llp_active_for_feet(void) { return llp_has_working(); }

static void llp_panel_foot(int step)
{
    if (page!=LIVE_BANK) llp_editing=0;
    unsigned rc=llp_scene(wrapped(llp_edit.scene,step,4));
    if (rc) llp_panel_result(rc);
    else {llp_message=0; panel_dirty=1;}
}

enum { CH_PARAMS, CH_BYPASS, CH_MOVE, CH_REPLACE, CH_REMOVE, CH_ADD, CH_BACK, CH_ACTIONS };
enum { CH_BLOCKS, CH_ACTION, CH_LIBRARY, CH_DEST, CH_POINT, CH_BOUNDARY, CH_MIX, CH_GAIN };
static const char *const chain_actions[]={"Parameters","Toggle bypass","Move to slot","Replace FX","Remove from chain","Insert before","Back"};
static unsigned chain_level, chain_cursor, chain_field, chain_choice;
static const char *chain_message;

static int chain_present(unsigned slot)
{
    return slot<FX_SLOTS && (fx_live.slot[slot] || ((llp_missing>>slot)&1));
}

static int library_choice(unsigned i)
{
    return i<STORE_SLOTS && store_ready && library.entries[i].id && !library.entries[i].kind && !store_damaged[i] &&
        library.entries[i].id!=0x4e414d32 && !((library.entries[i].id>>31) && !memcmp(STORE_NAME(&library.entries[i]),"NAM ",4));
}

// The picker is shared by CHAIN, empty shortcuts and all replacement flows.
_Static_assert(STORE_SLOTS<=UINT8_MAX,"library picker stores directory indices");

static uint8_t add_offsets[LLFX_CAT_COUNT+1] __attribute__((section(".noinit")));
static unsigned add_category __attribute__((section(".noinit")));
static uint32_t add_revision __attribute__((section(".noinit")));
static int picking_category __attribute__((section(".noinit")));

static unsigned folded_name(unsigned c)
{
    return c>='a' && c<='z' ? c-'a'+'A' : c;
}

static __attribute__((noinline,minsize)) int library_name_before(const StoreEntry *a,const StoreEntry *b)
{
    for (unsigned i=0;i<sizeof STORE_NAME(a);++i) {
        unsigned x=folded_name(STORE_NAME(a)[i]), y=folded_name(STORE_NAME(b)[i]);
        if (x!=y) return x<y;
        if (!x) break;
    }
    return a->id<b->id;
}

static __attribute__((noinline,minsize)) unsigned add_menu_open(uint32_t exclude)
{
    uint8_t groups[STORE_SLOTS];
    unsigned count=0;
    for (unsigned i=0;i<STORE_SLOTS;++i) {
        const StoreEntry *entry=&library.entries[i];
        if (!library_choice(i) || entry->id==exclude) continue;
        unsigned category=llfx_category(STORE_NAME(entry));
        unsigned copies=0,limit=0;
        for (unsigned slot=0;slot<FX_SLOTS;++slot) {
            FxInstance *inst=fx_live.slot[slot];
            if (inst && fx_u32(inst->image+12)==entry->id) {
                ++copies;
                const uint8_t *d=fx_resources(inst->image);
                if (d && d[0] && (!limit || d[0]<limit)) limit=d[0];
            }
        }
        if (limit && copies>=limit) continue;
        unsigned at=count++;
        while (at && (category<groups[at-1] ||
               (category==groups[at-1] && library_name_before(entry,&library.entries[panel_index.modules[at-1]])))) {
            panel_index.modules[at]=panel_index.modules[at-1];
            groups[at]=groups[at-1];
            --at;
        }
        panel_index.modules[at]=i;
        groups[at]=category;
    }
    unsigned at=0, first=LLFX_CAT_COUNT;
    for (unsigned c=0;c<LLFX_CAT_COUNT;++c) {
        add_offsets[c]=at;
        while (at<count && groups[at]==c) ++at;
        if (at!=add_offsets[c] && first==LLFX_CAT_COUNT) first=c;
    }
    add_offsets[LLFX_CAT_COUNT]=count;
    picking_category=1;
    add_revision=library.revision;
    return first;
}

static int offer_split(void)
{
    return page==CHAIN_VIEW && !fx_live.parallel && chain_count()<=FX_SLOTS-2;
}

static int add_candidate(unsigned choice)
{
    if (add_revision!=library.revision) return 0;
    if (picking_category)
        return choice==LLFX_CAT_COUNT ? offer_split() : choice<LLFX_CAT_COUNT && add_offsets[choice]!=add_offsets[choice+1];
    return choice>=add_offsets[add_category] && choice<add_offsets[add_category+1];
}

static unsigned add_step(unsigned choice,int step)
{
    if (!add_candidate(choice)) return choice;
    if (!picking_category) {
        unsigned start=add_offsets[add_category], n=add_offsets[add_category+1]-start;
        return start+wrapped(choice-start,step,n);
    }
    do choice=wrapped(choice,step,LLFX_CAT_COUNT+offer_split()); while (!add_candidate(choice));
    return choice;
}

static __attribute__((noinline,minsize)) void add_select_category(unsigned *choice)
{
    add_category=*choice;
    picking_category=0;
    *choice=add_offsets[add_category];
}

static __attribute__((noinline,minsize)) void add_back_to_category(unsigned *choice)
{
    picking_category=1;
    *choice=add_category;
}

static void replace_from_chain(unsigned slot);

static void chain_panel_open(void)
{
    page=CHAIN_VIEW;
    live_mode=0;
    chain_level=CH_BLOCKS;
    chain_cursor=fx_selected;
    chain_message=0;
}

static void chain_recalled(void)
{
    chain_cursor=CH_TITLE;
    if (page==CHAIN_VIEW) {
        chain_level=CH_BLOCKS;
        chain_message=0;
        panel_dirty=1;
    }
}

static int working_screen(void)
{
    return page==PLAY || (page==CHAIN_VIEW && chain_level==CH_BLOCKS);
}

static void working_page(void)
{
    if (page==MIDI_VIEW || page==FX_EDIT || page==FX_VIEW) llp_learning=0;
    if ((page==FX_VIEW || page==FX_EDIT) && !live_mode) chain_cursor=fx_selected;
    page=live_mode ? PLAY : CHAIN_VIEW;
    service=CHAIN_SERVICE;
    chain_level=CH_BLOCKS;
    chain_message=0;
}

static void panel_default_page(void)
{
    live_mode=default_live;
    panel_home();
    chain_cursor=CH_TITLE;
}

// Keep physical indices for edits. Navigation visits real instances and
// one insertion point per lane, irrespective of holes in the saved preset.
static unsigned chain_step(unsigned cursor,int step,int moving)
{
    uint8_t list[CH_ITEMS+2];
    unsigned n=0, pos=0, slot=0;
    int room=chain_room();
    if (!moving) list[n++]=CH_TITLE;
    unsigned edge[]={fx_live.pre,route_mid(&fx_live),route_end(&fx_live),FX_SLOTS};
    for (unsigned part=fx_live.parallel ? 0 : 3;part<4;++part) {
        while (slot<edge[part]) {
            if (chain_present(slot)) list[n++]=slot;
            ++slot;
        }
        if (fx_live.parallel) {
            if (moving || (room && (part || n>1))) list[n++]=CH_INSERT+part;
            if (!moving && (part==0 || part==2)) list[n++]=part ? CH_MERGE : CH_SPLIT;
        } else if (room) list[n++]=chain_gap(0,FX_SLOTS);
    }
    if (!moving) list[n++]=CH_INPUT;
    for (unsigned i=0;i<n;++i) if (list[i]==cursor) pos=i;
    return list[wrapped(pos,step,n)];
}

static void chain_library(void)
{
    chain_choice=add_menu_open(0);
    if (!add_candidate(chain_choice)) chain_message="Install LLFX in editor";
    else chain_level=CH_LIBRARY;
}

static unsigned create_split(unsigned at)
{
    unsigned mid=at,end=at;
    for (unsigned i=at;i<FX_SLOTS;++i) if (chain_present(i)) {
        end=i+1;
        if (mid!=at) break;
        mid=end;
    }
    if (mid==at) mid=end=at+1;
    return chain_split(1,at,mid,end,50);
}

static unsigned chain_clamp(int value,int low,int high)
{
    return value<low ? low : value>high ? high : value;
}

static __attribute__((noinline,minsize)) void chain_panel_turn(int step)
{
    chain_message=0;
    switch (chain_level) {
    case CH_BLOCKS:
        chain_cursor=chain_step(chain_cursor,step,0);
        if (chain_cursor<FX_SLOTS && fx_live.slot[chain_cursor]) fx_selected=chain_cursor;
        break;
    case CH_ACTION:
        do chain_field=wrapped(chain_field,step,CH_ACTIONS);
        while ((!fx_live.slot[chain_cursor] && chain_field<CH_MOVE) ||
               (chain_field==CH_ADD && !chain_room()));
        break;
    case CH_LIBRARY:
        if (add_revision!=library.revision) chain_choice=add_menu_open(0);
        else chain_choice=add_step(chain_choice,step);
        break;
    case CH_DEST: chain_choice=chain_step(chain_choice,step,1); break;
    case CH_POINT: chain_choice^=1; break;
    case CH_BOUNDARY: {
        int mid=route_mid(&fx_live), width=route_end(&fx_live)-mid;
        int value=(int)chain_choice+step;
        chain_choice=chain_cursor==CH_SPLIT ? chain_clamp(value,0,mid-!width) :
            chain_clamp(value,fx_live.pre+!width,FX_SLOTS-width);
        break;
    }
    case CH_MIX:
        chain_choice=wrapped(chain_choice,step,4);
        break;
    case CH_GAIN: {
        FxSetup g=fx_live;
        if (!g.mode) {
            unsigned b=route_balance(&g);
            g.mode=ROUTE_STEREO;
            g.manual=b!=50;
            memcpy(g.mix,(uint8_t[]){100-b,100,b,100},4);
        }
        if (chain_cursor==CH_SPLIT) g.mode=chain_clamp((int)g.mode+step,1,3);
        else {
            g.mix[chain_choice]=chain_clamp((int)g.mix[chain_choice]+step,0,200);
            g.manual=1;
        }
        chain_mix(g.mode,g.pre,route_mid(&g),route_end(&g),g.mix,g.manual);
        break;
    }
    }
}

enum { CABINET_ID=0x4341424e };

static __attribute__((noinline,minsize,section(".xip_cold"))) unsigned cabinet_entry(uint32_t id)
{
    for (unsigned i=0;i<STORE_SLOTS;++i)
        if (library.entries[i].id==id && !library.entries[i].kind &&
            llfx_category(STORE_NAME(&library.entries[i]))==LLFX_CAT_CAB) return i;
    return STORE_SLOTS;
}

// Only the physical CHAIN and shortcut pickers call this after admission.
static __attribute__((noinline,minsize,section(".xip_cold"))) void offer_cabinet(void)
{
    FxInstance *amp=fx_live.slot[fx_selected];
    if (!amp || amp->category!=LLFX_CAT_AMP || fx_nam(amp->image) || !chain_room()) return;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *inst=fx_live.slot[i];
        if (inst && inst->category==LLFX_CAT_CAB) return;
        if (((llp_missing>>i)&1) && cabinet_entry(llp_edit.slot[i].id)<STORE_SLOTS) return;
    }
    if (!library_choice(cabinet_entry(CABINET_ID))) return;
    if (page==CHAIN_VIEW) chain_level=CH_BLOCKS;
    confirm_open(ASK_CABINET,fx_selected);
}

static __attribute__((noinline,minsize)) void chain_panel_push(void)
{
    unsigned rc=FX_ORDER;
    chain_message=0;
    switch (chain_level) {
    case CH_BLOCKS:
        if (chain_cursor==CH_TITLE) {llp_panel_open(); return;}
        if (chain_cursor==CH_INPUT) {
            service=GATE_SERVICE; field=GATE_LEARN; page=SETTINGS; in_setup=0;
            return;
        }
        if (chain_cursor==CH_MERGE || chain_cursor==CH_SPLIT) {
            chain_choice=0;
            chain_level=chain_cursor==CH_MERGE ? CH_MIX : CH_GAIN;
        } else if (chain_cursor>=CH_INSERT || !chain_present(chain_cursor)) {
            if (chain_room()) chain_library();
        } else {
            chain_field=fx_live.slot[chain_cursor] ? CH_PARAMS : CH_MOVE;
            chain_level=CH_ACTION;
        }
        return;
    case CH_ACTION:
        if (chain_field==CH_BACK) {chain_panel_back(); return;}
        if (chain_field==CH_PARAMS && fx_live.slot[chain_cursor]) {
            panel_effect_open(chain_cursor);
            return;
        }
        if (chain_field==CH_MOVE) {
            chain_choice=chain_cursor;
            chain_level=CH_DEST;
            return;
        }
        if (chain_field==CH_ADD) {chain_library(); return;}
        if (chain_field==CH_BYPASS && fx_live.slot[chain_cursor]) rc=fx_toggle(chain_cursor);
        if (chain_field==CH_REPLACE) {replace_from_chain(chain_cursor); return;}
        if (chain_field==CH_REMOVE) {confirm_open(ASK_CHAIN_REMOVE,chain_cursor); return;}
        break;
    case CH_LIBRARY:
        if (add_revision!=library.revision) {chain_choice=add_menu_open(0); return;}
        if (!add_candidate(chain_choice)) {chain_message="No modules available"; return;}
        if (picking_category && chain_choice==LLFX_CAT_COUNT) {
            rc=create_split(chain_cursor);
            if (!rc) chain_cursor=CH_SPLIT;
        } else {
            if (picking_category) {add_select_category(&chain_choice); return;}
            unsigned at=chain_present(chain_cursor) ? CH_BEFORE+chain_cursor : chain_cursor;
            if (at>=CH_INSERT && at<CH_ITEMS) at=CH_AUTO+at-CH_INSERT;
            else if (!fx_live.parallel && at<FX_SLOTS && at==chain_gap(0,FX_SLOTS)) at=CH_AUTO;
            rc=chain_add(panel_index.modules[chain_choice],at);
            if (!rc) {
                chain_cursor=fx_selected;
                offer_cabinet();
            }
        }
        break;
    case CH_DEST:
        rc=chain_move(chain_cursor,chain_choice);
        if (!rc) fx_selected=chain_cursor;
        break;
    case CH_POINT:
        if (!chain_choice) {
            chain_choice=chain_cursor==CH_SPLIT ? fx_live.pre : route_mid(&fx_live);
            chain_level=CH_BOUNDARY;
            return;
        }
        confirm_open(ASK_SERIAL,0); return;
    case CH_BOUNDARY:
        rc=chain_cursor==CH_SPLIT ?
            chain_split(1,chain_choice,route_mid(&fx_live),route_end(&fx_live),route_balance(&fx_live)) :
            chain_merge(chain_choice);
        break;
    case CH_MIX:
        chain_level=CH_GAIN;
        return;
    case CH_GAIN:
        if (chain_cursor==CH_MERGE) {chain_level=CH_MIX; return;}
        rc=FX_OK;
        break;
    }
    if (page==CHAIN_VIEW) {
        chain_message=rc ? module_result(rc) : chain_level==CH_DEST ? "Moved" :
            chain_level==CH_LIBRARY ? "Added to chain" : 0;
        chain_level=CH_BLOCKS;
    }
}

// A loaded tile keeps the same target from press through release.
static int chain_para_gesture(int down,unsigned gesture)
{
    static FxInstance *pressed;
    static unsigned slot;
    static int preset;
    int browsing=page==CHAIN_VIEW && chain_level==CH_BLOCKS;
    if (down) {
        pressed=NULL;
        if (browsing && chain_cursor<FX_SLOTS) {
            slot=chain_cursor;
            pressed=fx_live.slot[slot];
            preset=llp_active;
        }
        return !!pressed;
    }
    if (browsing && (chain_cursor==CH_SPLIT || chain_cursor==CH_MERGE) && gesture==PARA_LONG) {
        chain_choice=0;
        chain_level=CH_POINT;
        panel_dirty=1;
        return 1;
    }
    if (!pressed) return 0;
    if (browsing && chain_cursor==slot && fx_live.slot[slot]==pressed && llp_active==preset) {
        if (gesture==PARA_LONG) chain_panel_push();
        else if (gesture==PARA_CLICK) {
            unsigned rc=fx_toggle(slot);
            chain_message=rc ? module_result(rc) : 0;
        }
        panel_dirty=1;
    }
    pressed=NULL;
    return 1;
}

static const char *chain_action_label(void)
{
    if (chain_level==CH_LIBRARY) return "Add from library";
    if (chain_level==CH_POINT && chain_choice) return "Remove parallel";
    if (chain_level==CH_POINT || chain_level==CH_BOUNDARY)
        return chain_cursor==CH_SPLIT ? "Move split" : "Move merge";
    if (chain_level==CH_MIX || chain_level==CH_GAIN) return "Mix";
    if (chain_level==CH_BLOCKS && chain_cursor==CH_SPLIT) return "SPLIT";
    if (chain_level==CH_BLOCKS && chain_cursor==CH_MERGE) return "MERGE";
    if (chain_cursor==CH_TITLE) return "Presets";
    if (chain_cursor==CH_INPUT) return "Smart Gate";
    if (chain_level==CH_BLOCKS && chain_cursor>=CH_INSERT) return "+ ADD FX";
    if (chain_level==CH_DEST) return "Move to slot";
    return chain_level==CH_ACTION ? chain_actions[chain_field] : "Select block";
}

static void chain_panel_draw(void)
{
    panel_line(69,"CHAIN");
    panel_line(96,chain_action_label());
    panel_line(196,chain_message ? chain_message : "PARA select  HOME back");
}

enum { MEQ_SLOT, MEQ_LOW, MEQ_MID, MEQ_FREQ, MEQ_Q, MEQ_HIGH, MEQ_SAVE, MEQ_FIELDS };
static const char *const master_eq_fields[]={"Master EQ","LOW","MID","MID FREQ","MID Q","HIGH","Save"};
static const char *const master_eq_positions[]={"OFF","1","2","3"};
static uint8_t master_eq_field, master_eq_edit;

static void master_eq_turn(int step)
{
    unsigned count=master_eq_prefs.selected ? MEQ_FIELDS : 2;
    if (!master_eq_edit) {
        unsigned index=master_eq_field==MEQ_SAVE ? count-1 : master_eq_field;
        index=wrapped(index,step,count);
        master_eq_field=index==count-1 ? MEQ_SAVE : index;
        return;
    }
    if (master_eq_field==MEQ_SLOT) {
        unsigned selected=wrapped(master_eq_prefs.selected,step,MASTER_EQ_SLOTS+1);
        fm1_irq_off();
        if (selected && !master_eq_reserved() && !dma_master_eq_admit()) {
            fm1_irq_on();
            llp_message="Master EQ: DMA budget";
            return;
        }
        if (selected!=master_eq_prefs.selected) budget_changed|=1;
        master_eq_prefs.selected=selected;
        fm1_irq_on();
    } else {
        ThreeBandControls *p=&master_eq_prefs.slot[master_eq_prefs.selected-1];
        uint8_t *value;
        int min=0, max=MASTER_GAIN_MAX;
        switch (master_eq_field) {
        case MEQ_LOW: value=&p->low; break;
        case MEQ_MID: value=&p->mid; break;
        case MEQ_HIGH: value=&p->high; break;
        case MEQ_FREQ: value=&p->freq; max=EQ_FREQ_MAX; break;
        default: value=&p->q; min=EQ_Q_MIN; max=EQ_Q_MAX; break;
        }
        int next=*value+step;
        *value=next<min ? min : next>max ? max : next;
    }
    llp_message=0;
    master_eq_publish();
}

static int master_eq_save(void)
{
    if (!memcmp(&master_eq_prefs,&master_eq_saved,sizeof master_eq_prefs)) return 1;
    int mode=llp_pause();
    if (mode==-2) {llp_message="Audio busy"; return 0;}
    int rc=master_eq_prefs_write();
    if (!rc) master_eq_saved=master_eq_prefs;
    if (!store_resume_audio(mode)) {llp_message=audio_stop_reason; return 0;}
    if (rc) llp_message="Flash write failed";
    return !rc;
}

static void master_eq_open(void)
{
    llp_message=0;
    master_eq_field=MEQ_SLOT;
    master_eq_edit=1;
    page=MASTER_EQ_VIEW;
}

static void master_eq_back(void)
{
    if (master_eq_save()) {page=SETTINGS_HUB; llp_message=0;}
    panel_dirty=1;
}

static void master_eq_push(void)
{
    if (master_eq_field==MEQ_SAVE) master_eq_back();
    else master_eq_edit^=1;
}

static const char *master_eq_label(unsigned field,char *buf)
{
    if (field==MEQ_SLOT) return master_eq_positions[master_eq_prefs.selected];
    if (field==MEQ_SAVE) return "";
    const ThreeBandControls *p=&master_eq_prefs.slot[master_eq_prefs.selected-1];
    if (field==MEQ_FREQ) memcpy(number(buf,eq_center(p->freq))," Hz",4);
    else if (field==MEQ_Q) {
        char *end=number(buf,p->q/10);
        *end++='.';
        *end++='0'+p->q%10;
        *end=0;
    } else {
        int db=(int)(field==MEQ_LOW ? p->low : field==MEQ_MID ? p->mid : p->high)-MASTER_GAIN_ZERO;
        char *end=buf;
        if (db) *end++=db<0 ? '-' : '+';
        memcpy(number(end,db<0 ? -db : db)," dB",4);
    }
    return buf;
}

#include "midi_panel.h"

// Single-value entries open their value picker directly; composite entries
// (Gate and button bindings) retain their field selector.
static void setup_open_item(void)
{
    const SetupItem *item=setup_item(setup_cursor);
    llp_message=0;
    if (item->service==BACK_SETTING) {chain_panel_back(); return;}
    if (item->service==MIDI_SETTING) {
        page=MIDI_VIEW;
        midi_panel_open();
        return;
    }
    if (item->service==GLOBAL_PICK) {
        page=SETTING_PICK;
        llp_value=global_value(item->field);
        return;
    }
    if (item->service==LLP_SETTING) {
        page=SETTING_PICK;
        llp_field=item->field; llp_editing=0; llp_panel_push();
        return;
    }
    service=item->service;
    field=item->field;
    switch (service) {
    case LATENCY_SERVICE:
        latency_edit=latency_index(); limit_edit=dsp_limit; page=EDIT_VALUE; break;
    case USB_SERVICE: page=EDIT_VALUE; break;
    case LOGO_SERVICE: case DEFAULT_PAGE_SERVICE:
        pref_edit=service==LOGO_SERVICE ? logo_enabled : default_live;
        pref_error=0; page=EDIT_VALUE; break;
    case TUNER_SERVICE: panel_open_tuner(); break;
    case CPU_SERVICE: page=CPU_VIEW; break;
    default: page=SETTINGS; break;
    }
}

#if COMPUTE_BLE
static void bt_mode_open(unsigned index)
{
    llp_value=index;
    page=SETTING_PICK;
}
#endif

static void setup_pick_turn(int step,int shifted)
{
#if COMPUTE_BLE
    if (setup_group==BT_ENTRY) {
        llp_value=wrapped(llp_value,step,BT_ROLE_COUNT);
        llp_message=0;
        return;
    }
#endif
    const SetupItem *item=setup_item(setup_cursor);
#if COMPUTE_LIB6
    if (item->service==GLOBAL_PICK && item->field==GLOBAL_BANK) {
        for (unsigned i=0;i<BANK_COUNT;++i) {
            llp_value=wrapped(llp_value,step<0 ? -1 : 1,BANK_COUNT);
            if (library.bank[llp_value].uid) break;
        }
        return;
    }
#endif
    if (item->service==GLOBAL_PICK) llp_value=wrapped(llp_value,step,item->field==GLOBAL_LATENCY ? LATENCY_OVERRIDE_COUNT : item->field==4 ? MASTER_RANGE_COUNT : item->field==GLOBAL_FSW ? 4 : item->field%2 ? 2 : 3);
    else llp_panel_turn(step,shifted);
    llp_message=0;
}

static void setup_pick_apply(void)
{
#if COMPUTE_BLE
    if (setup_group==BT_ENTRY) {
        bt_mode_apply(llp_value);
        page=BT_VIEW;
        return;
    }
#endif
    const SetupItem *item=setup_item(setup_cursor);
#if COMPUTE_LIB6
    if (item->service==GLOBAL_PICK && item->field==GLOBAL_BANK) {
        if (llp_value!=bank_active && preset_change!=PRESET_AUTO_DISCARD && sound_changed()) {
            confirm_open(ASK_BANK,llp_value);
            return;
        }
        unsigned rc=bank_switch(llp_value);
        if (rc) {llp_panel_result(rc); return;}
    } else
#endif
    if (item->service==GLOBAL_PICK && item->field>=GLOBAL_LATENCY) {
        unsigned rc=item->field==GLOBAL_LATENCY ? set_latency_override(llp_value) : set_panel_option(item->field,llp_value);
        if (rc) {llp_panel_result(rc); return;}
    } else if (item->service==GLOBAL_PICK) {
        unsigned change=item->field==0 ? llp_value : preset_change;
        unsigned keep=item->field==1 ? llp_value : keep_last_state;
        unsigned clock=item->field==2 ? llp_value : midi_clock_source;
        unsigned thru=item->field==3 ? llp_value : midi_thru;
        unsigned range=item->field==4 ? llp_value : master_range;
        if (llp_value!=global_value(item->field) &&
            prefs_save_config(logo_enabled,default_live,change,keep,clock,thru,range)) {
            llp_message="Flash write failed";
            return;
        }
    } else {
        if (llp_panel_push()) {
            llp_editing=1;
            return;
        }
    }
    page=SETTINGS_GROUP;
}

static void direct_back(void);

static __attribute__((noinline,minsize)) void chain_panel_back(void)
{
    if (page==SEQUENCE_VIEW) {
        if (seq.mode==SEQ_VALUE) seq.mode=SEQ_SELECT;
        else if (seq_current()) panel_effect_turn(-1-(int)seq.cursor,0);
        panel_dirty=1;
    } else if (page==CONFIRM_VIEW) {
        page=confirm_origin;
        if (page==LLP_VIEW && confirm_kind==ASK_SAVE_AS) llp_editing=AS_OPTIONS;
        else if (page==LIVE_BANK || (page==LLP_VIEW && llp_field==LLP_LOAD)) llp_editing=1;
        panel_dirty=1;
    } else if (page==LLP_VIEW && llp_field==LLP_SAVE_AS && llp_editing>AS_SLOT) {
        llp_editing=llp_editing==AS_OPTIONS ? AS_SLOT : AS_OPTIONS; panel_dirty=1;
    } else if (page==LIVE_BANK) {live_mode=1; panel_home();}
    else if (page==DIRECT_VIEW) direct_back();
#if COMPUTE_BLE
    else if (page==SETTING_PICK && setup_group==BT_ENTRY) {page=BT_VIEW; panel_dirty=1;}
#endif
    else if ((page==MIDI_VIEW || page==FX_EDIT || page==FX_VIEW) && llp_learning) {
        llp_learning=0; panel_dirty=1;
    } else if (page==MIDI_VIEW) {
        if (mp.editing) mp.editing=0;
        else page=SETTINGS_GROUP;
        panel_dirty=1;
    }
    else if (page==SETTING_PICK) {llp_editing=0; page=SETTINGS_GROUP; panel_dirty=1;}
    else if (page==MASTER_EQ_VIEW && master_eq_edit) {master_eq_edit=0; panel_dirty=1;}
    else if (page==MASTER_EQ_VIEW) master_eq_back();
#if COMPUTE_BLE
    else if (page==BT_VIEW) bt_menu_back();
#endif
    else if (page==ABOUT_VIEW) {page=SETTINGS_HUB; panel_dirty=1;}
    else if (page==SETTINGS_GROUP) {page=SETTINGS_HUB; service=SETUP_SERVICE; panel_dirty=1;}
    else if (page==EDIT_VALUE) {
        page=in_setup && service!=GATE_SERVICE && service!=BUTTON_SERVICE ? SETTINGS_GROUP : SETTINGS;
        panel_dirty=1;
    }
    else if (!in_setup && page==SETTINGS && service==GATE_SERVICE) {
        panel_home();
    } else if (in_setup && (page==SETTINGS || page==CPU_VIEW || page==TUNER)) {
        panel_home(); in_setup=1; page=SETTINGS_GROUP; service=SETUP_SERVICE;
    } else if (page==LLP_VIEW && llp_editing) { save_then_load=-1; llp_editing=0; panel_dirty=1; }
    else if (page==CHAIN_VIEW && chain_level!=CH_BLOCKS) {
        if (chain_level==CH_LIBRARY && !picking_category) {
            add_back_to_category(&chain_choice);
        } else if (chain_level==CH_BOUNDARY) {chain_level=CH_POINT; chain_choice=0;}
        else if (chain_level==CH_GAIN && chain_cursor==CH_MERGE) chain_level=CH_MIX;
        else if (chain_level==CH_DEST || (chain_level==CH_LIBRARY && chain_cursor<FX_SLOTS && chain_present(chain_cursor)))
            chain_level=CH_ACTION;
        else chain_level=CH_BLOCKS;
        chain_message=0;
        panel_dirty=1;
    } else if (page==CHAIN_VIEW && in_setup) {
        page=SETTINGS_GROUP; panel_dirty=1;
    } else if (page==FX_EDIT) {
        page=FX_VIEW;
        panel_dirty=1;
    } else if (page==FX_VIEW && fx_menu && fx_live.slot[fx_selected]) {
        fx_field=FX_BACK;
        fx_menu_press(fx_live.slot[fx_selected]);
        panel_dirty=1;
    } else if (page==FX_VIEW && fx_from_chain) {
        unsigned action=chain_level==CH_ACTION && chain_cursor==fx_selected;
        chain_panel_open();
        if (action) chain_level=CH_ACTION;
        panel_dirty=1;
    } else if (working_screen()) {
        llp_panel_open();
        panel_dirty=1;
    } else panel_home();
}

// A manual assignment takes precedence over the native category.
static int assigned_slot(unsigned key)
{
    for (unsigned i=0;i<FX_SLOTS;++i)
        if (slot_buttons(&llp_edit.slot[i]) & (1u<<key)) return i;
    return -1;
}

static int shortcut_match(unsigned slot,unsigned key)
{
    return fx_live.slot[slot] && llfx_categories[fx_live.slot[slot]->category].button==key;
}

static unsigned shortcut_slot(unsigned key)
{
    int saved=assigned_slot(key);
    if (saved>=0) return saved;
    if ((page==FX_VIEW || page==FX_EDIT) && direct_key==key && shortcut_match(fx_selected,key))
        return fx_selected;
    for (unsigned i=0;i<FX_SLOTS;++i) if (shortcut_match(i,key)) return i;
    return FX_SLOTS;
}

static void panel_slots_moved(const ChainOrder *order)
{
    if (chain_cursor<FX_SLOTS) chain_cursor=order->dest[chain_cursor];
    if (page==DIRECT_VIEW && direct_slot<FX_SLOTS) direct_slot=order->dest[direct_slot];
    if (button_target && button_target<=FX_SLOTS) button_target=1+order->dest[button_target-1];
    panel_dirty=1;
}

static unsigned slot_id(unsigned slot)
{
    return fx_live.slot[slot] ? fx_u32(fx_live.slot[slot]->image+12) : llp_edit.slot[slot].id;
}

static void direct_page(unsigned level)
{
    direct_level=level;
    direct_message=0;
    page=DIRECT_VIEW;
    panel_dirty=1;
}

static void shortcut_open(unsigned key,unsigned slot)
{
    if (!chain_present(slot) && !chain_room()) {adaptive_notice("Chain full"); return;}
    if (page==TUNER) panel_home();
    direct_key=key;
    fx_from_chain=in_setup=0;
    direct_slot=slot;
    if (!chain_present(slot)) {
        if (slot==FX_SLOTS) direct_slot=chain_gap(0,FX_SLOTS);
        direct_page(DIRECT_EMPTY); return;
    }
    if (!fx_live.slot[slot]) {
        direct_id=slot_id(slot);
        direct_page(DIRECT_MISSING);
        return;
    }
    panel_effect_open(slot);
    direct_key=key;
    fx_from_chain=0;
}

static void panel_shortcut(unsigned key)
{
    shortcut_open(key,shortcut_slot(key));
}

static void shortcut_tap(unsigned key)
{
    if (key==direct_key && (page==FX_VIEW || page==FX_EDIT)) {
        if (assigned_slot(key)>=0) return;
        for (unsigned n=1;n<FX_SLOTS;++n) {
            unsigned next=(fx_selected+n)%FX_SLOTS;
            if (shortcut_match(next,key)) {shortcut_open(key,next); return;}
        }
        return;
    }
    panel_shortcut(key);
}

static void direct_manage(void)
{
    if (!fx_live.slot[fx_selected]) {panel_home(); return;}
    direct_slot=fx_selected;
    direct_id=slot_id(direct_slot);
    direct_action=MANAGE_REPLACE;
    manage_origin=page;
    quick_replace=0;
    direct_page(DIRECT_MANAGE);
}

static void direct_library(unsigned level)
{
    direct_page(level);
    direct_choice=add_menu_open(level==DIRECT_REPLACE && fx_live.slot[direct_slot] ? direct_id : 0);
    if (level==DIRECT_ADD && assigned_slot(direct_key)<0) {
        for (unsigned c=0;c<LLFX_CAT_COUNT;++c) {
            if (llfx_categories[c].button==direct_key && add_candidate(c)) {
                direct_choice=c;
                break;
            }
        }
    }
    if (direct_choice==LLFX_CAT_COUNT) direct_message="No modules available";
}

static void quick_replace_open(unsigned slot,unsigned key,int from_chain)
{
    direct_slot=slot;
    direct_id=slot_id(slot);
    direct_action=MANAGE_REPLACE;
    direct_key=key;
    quick_replace=1;
    fx_from_chain=from_chain;
    in_setup=0;
    direct_library(DIRECT_REPLACE);
}

static void replace_from_chain(unsigned slot)
{
    quick_replace_open(slot,BUTTON_NONE,1);
}

static void shortcut_hold(unsigned key,unsigned slot)
{
    if (slot<FX_SLOTS && fx_live.slot[slot]) {
        if (fx_toggle(slot)) panel_notice(adaptive_reason);
        panel_dirty=1;
    } else panel_shortcut(key);
}

// MOD defers its standalone action until release so it can still act as Shift.
static __attribute__((noinline,minsize)) void shortcut_gesture(unsigned key,int down,int released,uint32_t duration)
{
    // A second panel key supersedes the first. Chords have already been
    // claimed by the special handlers before arriving here.
    static unsigned epoch;
    static uint8_t target,pressed_effect,toggled;
    static FxInstance *pressed;
    unsigned effect=(page==FX_VIEW || page==FX_EDIT) ? fx_selected : FX_SLOTS;
    unsigned slot=shortcut_slot(key);
    // An effect opened from CHAIN can be a later instance of the same category.
    if (effect<FX_SLOTS && slot!=effect && assigned_slot(key)<0 && shortcut_match(effect,key))
        slot=effect;
    FxInstance *inst=slot<FX_SLOTS ? fx_live.slot[slot] : NULL;
    if (down) {
        shortcut_owner=key;
        target=slot;
        pressed_effect=effect;
        toggled=0;
        epoch=preset_epoch;
        pressed=inst;
        return;
    }
    if (shortcut_owner!=key) return;
    if (target!=slot || pressed_effect!=effect || epoch!=preset_epoch || pressed!=inst) {
        shortcut_owner=BUTTON_NONE;
        if (key==2) mod_replace_preview=0;
        return;
    }
    int replace=effect==FX_SLOTS && chain_present(slot);
    unsigned threshold=replace ? REPLACE_HOLD_TICKS : PANEL_HOLD_TICKS;
    if (duration<threshold) {
        if (released) {
            shortcut_owner=BUTTON_NONE;
            shortcut_tap(key);
        }
        return;
    }
    int current=slot==effect && inst;
    if (current && duration>=REPLACE_HOLD_TICKS) replace=1;
    if (key==2 && !released) {
        if (replace) {
            mod_replace_slot=slot;
            mod_replace_preview=1;
        }
        return;
    }
    if (current) {
        // Keep ownership after bypass so the same hold can reach Replace FX.
        if (!toggled) {
            toggled=1;
            shortcut_hold(key,slot);
        }
        if (!released && !replace) return;
    }
    shortcut_owner=BUTTON_NONE;
    if (replace) {
        if (page==TUNER) panel_home();
        quick_replace_open(slot,key,page==CHAIN_VIEW || fx_from_chain);
    } else if (!current) panel_shortcut(key);
}

static int micro_panel_current(void)
{
    FxInstance *inst=fx_live.slot[direct_slot];
    return inst && inst==micro_target && inst->crc==micro_target_crc &&
        !memcmp(inst->value+fx_parameter_offset(inst->image),
                micro_last.values,micro_width(inst->image));
}

static unsigned micro_preview(unsigned choice)
{
    if (!micro_panel_current() || library.revision!=direct_revision) return FX_ORDER;
    unsigned opened=micro_open();
    if (opened) return opened;
    MicroRecord next=micro_original;
    unsigned rc=choice==micro_count ? FX_OK : micro_row(micro_target,panel_index.micro[choice],&next);
    if (!rc) rc=micro_apply(micro_target,&next);
    if (!rc) micro_capture_native(micro_target,&micro_last);
    return rc;
}

static void micro_panel_open(void)
{
    micro_target=fx_live.slot[direct_slot];
    if (!micro_target) {direct_message="Module missing"; return;}
    unsigned rc=micro_open();
    if (rc) {direct_message=module_result(rc); return;}
    micro_target_crc=micro_target->crc;
    micro_capture_native(micro_target,&micro_original);
    micro_resource(micro_target,&micro_original);
    micro_last=micro_original;
    direct_revision=library.revision;
    micro_count=micro_indices(micro_target,panel_index.micro);
    direct_choice=0;
    direct_page(DIRECT_MICRO);
    if (micro_count) {
        rc=micro_preview(0);
        if (rc) direct_message=module_result(rc);
    }
}

static void micro_panel_save(void)
{
    if (!micro_panel_current() || direct_revision!=library.revision) {direct_message="Slot changed"; return;}
    if (!fx_label((const uint8_t *)name_draft,16)) {direct_message="Enter name";return;}
    MicroRecord r;
    micro_capture(micro_target,&r);
    micro_resource(micro_target,&r);
    memcpy(r.name,name_draft,16);
    unsigned rc=micro_open();
    if (!rc) rc=micro_check(micro_target,&r);
    if (!rc) rc=micro_write(micro_bank.count,&r);
    if (rc) {direct_message=module_result(rc);return;}
    panel_effect_open(direct_slot);
}

static void direct_turn(int step)
{
    if (direct_level==DIRECT_MICRO_NAME) {
        unsigned i=0;
        while (letters[i] && letters[i]!=name_draft[name_at]) ++i;
        name_draft[name_at]=letters[wrapped(i,step,sizeof letters)];
        direct_message=0; return;
    }
    if (direct_level==DIRECT_MICRO) {
        direct_choice=wrapped(direct_choice,step,micro_count+1);
        unsigned rc=micro_preview(direct_choice);
        direct_message=rc ? module_result(rc) : NULL;
        return;
    }
    if (direct_level==DIRECT_MANAGE) {
        direct_action=wrapped(direct_action,step,MANAGE_COUNT);
        return;
    }
    if (direct_level!=DIRECT_ADD && direct_level!=DIRECT_REPLACE) return;
    if (add_revision!=library.revision) {direct_library(direct_level); return;}
    direct_choice=add_step(direct_choice,step);
    direct_message=0;
}

static void direct_back(void)
{
    if (direct_level==DIRECT_MICRO_NAME) {direct_page(DIRECT_MICRO); return;}
    if (direct_level==DIRECT_MICRO) {
        if (micro_panel_current()) {
            unsigned off=fx_parameter_offset(micro_target->image);
            uint8_t port[LLFX_SNAPSHOT32_PATTERNS+32];
            memcpy(port+off,micro_original.values,micro_width(micro_target->image));
            unsigned rc=fx_admit_controls(micro_target,port);
            if (rc) { direct_message=module_result(rc); return; }
            fm1_irq_off();
            fx_expire_dma_replies(micro_target,port);
            memcpy(micro_target->value+off,port+off,micro_width(micro_target->image));
            fx_controls_written();
            ps_unpack_factory(micro_target);
            fm1_irq_on();
        }
        direct_page(DIRECT_MANAGE); return;
    }
    if ((direct_level==DIRECT_ADD || direct_level==DIRECT_REPLACE) && !picking_category) {
        add_back_to_category(&direct_choice); panel_dirty=1;
    }
    else if (direct_level==DIRECT_ADD) direct_page(DIRECT_EMPTY);
    else if (direct_level==DIRECT_REPLACE && quick_replace && fx_from_chain && direct_key==BUTTON_NONE &&
             chain_level==CH_ACTION && chain_cursor==direct_slot) {
        page=CHAIN_VIEW; panel_dirty=1;
    }
    else if (direct_level==DIRECT_REPLACE && !quick_replace) direct_page(DIRECT_MANAGE);
    else if ((direct_level==DIRECT_MANAGE || direct_level==DIRECT_REPLACE) && chain_present(direct_slot) && slot_id(direct_slot)==direct_id) {
        if (fx_live.slot[direct_slot]) {
            if (!quick_replace && fx_selected==direct_slot) {
                page=manage_origin==FX_EDIT ? FX_EDIT : FX_VIEW;
                panel_dirty=1;
            } else {
                unsigned chain=fx_from_chain,key=direct_key;
                panel_effect_open(direct_slot);
                fx_from_chain=chain; direct_key=key;
            }
        } else direct_page(DIRECT_MISSING);
    } else panel_home();
}

static __attribute__((noinline,minsize,section(".xip_cold"))) void direct_execute(void)
{
    if (direct_level==DIRECT_MICRO_NAME) {
        if (!name_draft[name_at] || name_at==14) micro_panel_save();
        else ++name_at;
        return;
    }
    if (direct_level==DIRECT_MICRO) {
        unsigned rc=micro_preview(direct_choice);
        if (rc) {direct_message=module_result(rc);return;}
        if (direct_choice==micro_count) {
            memset(name_draft,0,sizeof name_draft); name_at=0;
            direct_page(DIRECT_MICRO_NAME);
        } else panel_effect_open(direct_slot);
        return;
    }
    if (direct_level==DIRECT_EMPTY) {direct_library(DIRECT_ADD); return;}
    if (direct_level!=DIRECT_ADD && (!chain_present(direct_slot) || slot_id(direct_slot)!=direct_id)) {
        panel_home(); return;
    }
    if (direct_level==DIRECT_MISSING) {direct_action=MANAGE_REPLACE; direct_page(DIRECT_MANAGE); return;}
    unsigned rc;
    if (direct_level==DIRECT_MANAGE) {
        if (direct_action==MANAGE_PRESET) {micro_panel_open();return;}
        if (direct_action==MANAGE_BACK) {direct_back(); return;}
        if (direct_action==MANAGE_REPLACE) {quick_replace=0; direct_library(DIRECT_REPLACE); return;}
        rc=chain_remove(direct_slot);
        if (!rc) {
            if (fx_from_chain) chain_panel_open();
            else if (direct_key<BUTTON_NONE) panel_shortcut(direct_key);
            else panel_home();
        }
    } else {
        if (add_revision!=library.revision) {direct_library(direct_level); return;}
        if (!add_candidate(direct_choice)) return;
        if (picking_category) {add_select_category(&direct_choice); return;}
        if (direct_level==DIRECT_ADD) {
            unsigned key=direct_key, slot=shortcut_slot(key);
            if (slot==FX_SLOTS) slot=chain_gap(0,FX_SLOTS);
            if (slot!=direct_slot || chain_present(slot)) {panel_shortcut(key); return;}
            unsigned where=assigned_slot(key)>=0 ? slot : CH_AUTO+(fx_live.parallel ? route_part(slot) : 0);
            rc=chain_add(panel_index.modules[direct_choice],where);
            if (!rc) {panel_effect_open(fx_selected); direct_key=key; offer_cabinet();}
        } else {
            unsigned chain=fx_from_chain,key=direct_key;
            rc=chain_replace(panel_index.modules[direct_choice],direct_slot,1);
            if (!rc) {
                fx_from_chain=chain; direct_key=key;
                chain_cursor=direct_slot;
            }
        }
    }
    if (rc) direct_message=module_result(rc);
    panel_dirty=1;
}

static void button_assign_turn(int step)
{
    if (page==SETTINGS) button_index=wrapped(button_index,step,6);
    else button_target=wrapped(button_target,step,FX_SLOTS+1);
}

static void button_assign_push(void)
{
    if (page==SETTINGS) {
        button_target=assigned_slot(button_index)+1;
        page=EDIT_VALUE;
        return;
    }
    for (unsigned i=0;i<FX_SLOTS;++i) {
        unsigned previous=slot_buttons(&llp_edit.slot[i]);
        unsigned mask=previous & ~(1u<<button_index);
        if (i+1==button_target) mask|=1u<<button_index;
        if (mask!=previous) slot_set_buttons(&llp_edit.slot[i],mask);
    }
    page=SETTINGS;
}

static void direct_push(void)
{
    if (direct_level==DIRECT_MANAGE && direct_action==MANAGE_REMOVE)
        confirm_open(ASK_DIRECT_REMOVE,direct_slot);
    else if (direct_level==DIRECT_REPLACE && !picking_category && add_candidate(direct_choice))
        confirm_open(ASK_REPLACE,direct_slot);
    else direct_execute();
}

// Internal scene journaling and external tempo clock do not change the
// selected operation. A new preset, module or edited working sound does.
static uint32_t confirmation_revision(void)
{
    llp_capture(&llp_edit);
    uint32_t stamp[]={preset_epoch,library.revision,llp_missing};
    return preset_hash(preset_hash(2166136261u,stamp,sizeof stamp),&llp_edit,sizeof llp_edit);
}

static __attribute__((noinline,minsize)) void confirm_open(unsigned kind,unsigned slot)
{
#if COMPUTE_LIB6
    if (kind==ASK_BANK) confirm_bank_target=LLP_SLOTS;
#endif
    live_target=0;
    confirm_origin=page;
    confirm_kind=kind;
    confirm_slot=slot;
    confirm_choice=kind==ASK_REPLACE || kind==ASK_CABINET;
    confirm_foot=0;
    confirm_save=(kind<=ASK_CREATE || kind==ASK_NEW || kind==ASK_BANK) && sound_changed();
    confirm_revision=confirmation_revision();
    llp_message=0;
    page=CONFIRM_VIEW;
    panel_dirty=1;
}

static void finish_recall(unsigned origin)
{
    llp_editing=0;
    if (origin==LIVE_BANK) live_mode=1;
    panel_home();
}

static unsigned perform_preset(unsigned kind,unsigned slot,unsigned origin)
{
    unsigned n=0;
    if (kind==ASK_SAVE_AS) while (n<FX_SLOTS && name_draft[n]) ++n;
    unsigned rc=kind==ASK_SAVE_AS ? store_working_preset(slot,0,(const uint8_t *)name_draft,n,draft_color) :
                kind==ASK_NEW ? llp_new() : llp_load(slot,kind==ASK_CREATE);
    llp_panel_result(rc);
#if COMPUTE_BLE
    bt.refused_slot_plus_one=0;
    if (rc==FX_MODE && kind==ASK_LOAD && (origin==PLAY || origin==CHAIN_VIEW) && !worker_online()) {
        bt.refused_slot_plus_one=slot+1;
        bt.refused_epoch=preset_epoch;
    }
#endif
    if (rc) {
        if (origin==LIVE_BANK || origin==LLP_VIEW) llp_editing=kind==ASK_SAVE_AS ? AS_OPTIONS : 1;
        else adaptive_notice(llp_message);
        return rc;
    }
    if (kind==ASK_SAVE_AS && save_then_load>=0) {
        unsigned next=save_then_load, previous=save_then_origin;
        save_then_load=-1;
#if COMPUTE_LIB6
        if (next>LLP_SLOTS) { page=SETTINGS_GROUP; return bank_recall(next-LLP_SLOTS-1,confirm_bank_target); }
#endif
        return perform_preset(next==LLP_SLOTS ? ASK_NEW : llp_exists(next) ? ASK_LOAD : ASK_CREATE,next,previous);
    }
    if (kind==ASK_SAVE_AS) {
        memcpy(preset_receipt,"Saved as ",9);
        slot_number(preset_receipt+9,slot);
    } else {
        const char *verb=kind==ASK_CREATE || kind==ASK_NEW ? "Created " : "Loaded ";
        unsigned n=kind==ASK_CREATE || kind==ASK_NEW ? 8 : 7;
        memcpy(preset_receipt,verb,n);
        slot_number(preset_receipt+n,kind==ASK_NEW ? (unsigned)LLP_TEMP : slot);
    }
    receipt_at=fm1_ticks();
    // NUMBERS already displays the one-based number. Avoid a second,
    // zero-based slot in the service strip on successful recall.
    llp_message=kind==ASK_LOAD && live_numbers && live_mode ? NULL : preset_receipt;
    if (kind==ASK_NEW) {
        llp_editing=0;
        fx_selected=0;
        chain_panel_open();
    } else finish_recall(origin);
    return FX_OK;
}

static unsigned request_preset(unsigned kind,unsigned slot)
{
    if ((kind==ASK_CREATE && (page==LIVE_BANK || (page==LLP_VIEW && llp_field==LLP_LOAD))) ||
        (kind==ASK_SAVE_AS && llp_exists(slot)) ||
        (kind!=ASK_SAVE_AS && preset_change!=PRESET_AUTO_DISCARD && sound_changed())) {
        confirm_open(kind,slot);
        return FX_OK;
    }
    return perform_preset(kind,slot,page);
}

static __attribute__((noinline,minsize,section(".xip_cold"))) unsigned confirm_cabinet(void)
{
    unsigned entry=cabinet_entry(CABINET_ID), next=confirm_slot+1, part=route_part(confirm_slot);
    unsigned rc=FX_NOT_INSTALLED;
    if (library_choice(entry) && chain_room()) {
        if (fx_live.parallel && (next==FX_SLOTS || route_part(next)!=part))
            rc=chain_add(entry,CH_INSERT+part);
        else if (next<FX_SLOTS) rc=chain_add(entry,CH_BEFORE+next);
        else {
            // A sparse serial chain can end at physical slot 16.
            fx_upload.id=0;
            rc=store_read_module(entry);
            if (rc) fade_from_silence();
            else rc=chain_transfer(chain_gap(0,FX_SLOTS),FX_SLOTS-1,entry);
        }
    }
    if (page==CHAIN_VIEW) {
        chain_message=rc ? module_result(rc) : "Added to chain";
        if (!rc) chain_cursor=fx_selected;
    } else if (rc) panel_notice(module_result(rc));
    else panel_effect_open(fx_selected);
    return rc;
}

static __attribute__((noinline,minsize)) unsigned confirm_push(void)
{
    if (!confirm_choice) {chain_panel_back(); return FX_OK;}
    if (confirm_revision!=confirmation_revision()) {
        panel_home();
        service=CHAIN_SERVICE;
        adaptive_notice("Sound changed: reselect");
        return FX_ORDER;
    }
    if (confirm_save && confirm_choice==1) {
        if (llp_active<0) {
            llp_panel_open();
            save_then_load=confirm_slot+(confirm_kind==ASK_BANK ? LLP_SLOTS+1 : 0);
            save_then_origin=confirm_origin;
            llp_field=LLP_SAVE_AS;
            return llp_panel_push();
        }
        unsigned rc=llp_save(llp_active,0);
        if (rc) {llp_panel_result(rc); return rc;}
    }
    page=confirm_origin;
    panel_dirty=1;
    if (confirm_kind<=ASK_SAVE_AS || confirm_kind==ASK_NEW) return perform_preset(confirm_kind,confirm_slot,confirm_origin);
#if COMPUTE_LIB6
    if (confirm_kind==ASK_BANK) { page=SETTINGS_GROUP; return bank_recall(confirm_slot,confirm_bank_target); }
#endif
    if (confirm_kind==ASK_SERIAL) {
        unsigned rc=chain_route(0);
        chain_level=CH_BLOCKS;
        chain_cursor=rc ? CH_SPLIT : CH_TITLE;
        chain_message=rc ? module_result(rc) : "Serial";
        return rc;
    }
    if (confirm_kind==ASK_CABINET) return confirm_cabinet();
    if (confirm_kind==ASK_CHAIN_REMOVE) {
        unsigned rc=chain_remove(confirm_slot);
        chain_level=CH_BLOCKS;
        if (!rc) chain_cursor=CH_TITLE;
        chain_message=rc ? module_result(rc) : "Removed from all scenes";
        return rc;
    }
    direct_execute();
    return FX_OK;
}

static void preset_confirm_foot(unsigned foot)
{
    if (preset_change==PRESET_FOOT_CONFIRM && confirm_kind==ASK_LOAD && confirm_save &&
        confirm_foot==foot) {
        confirm_choice=2;
        confirm_push();
    }
}
