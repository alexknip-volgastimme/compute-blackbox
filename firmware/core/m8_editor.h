// SPDX-License-Identifier: GPL-3.0-only
#include "micro_presets.h"
enum { ED_STATE=35, ED_SLOT, ED_NAMES, ED_EDIT, ED_CHOICES, CP_STATE, CP_PREVIEW, CP_ACTION, ED_MICRO=50, ED_NAM_MODELS=66 };
enum { ED_PARAM=1, ED_ENABLE, ED_REMOVE=4, ED_ADD, ED_ROUTE,
       ED_SCENE, ED_NAME, ED_LOAD, ED_SAVE, ED_CREATE, ED_LATENCY, ED_GATE, ED_BPM, ED_MIDI_BPM, ED_SCENE_COLOR, ED_MOVE, ED_PRESET_COLOR, ED_SAVE_AS, ED_EMPTY, ED_OVERCLOCK, ED_COPY_CUSTOM, ED_LONG_TAP_MUTE, ED_TEMP, ED_SCENE_CC, ED_REPLACE, ED_MIDI_CONFIG, ED_NAM_MODEL, ED_LATENCY_OVERRIDE,
       ED_GLOBAL_CC, ED_MAP, ED_LEARN, ED_PANEL, ED_USB_ROUTES, ED_GATE_LEARN };

static unsigned set_panel_option(unsigned field,unsigned value)
{
    unsigned *option=field==GLOBAL_VIEW ? &live_numbers : field==GLOBAL_FSW ? &live_fsw : &recall_last;
    if (value>(field==GLOBAL_FSW ? 3u : 1u)) return FX_BOUNDS;
    if (*option==value) return FX_OK;
    unsigned old=*option;
    *option=value;
    if (midi_save()) {*option=old; return FX_IO;}
    if (field==GLOBAL_RECALL) llp_track_scene();
    return FX_OK;
}
#if COMPUTE_BLE
static unsigned editor_midi_config(unsigned clock,unsigned thru);
#endif

static unsigned set_latency_override(unsigned value);

// Called only in foreground. No Flash reads or audio locks for polling.
static uint32_t editor_revision(void)
{
    llp_capture(&llp_edit);
    uint32_t stamp[]={llp_generation, library.revision, llp_active, llp_missing, master_bpm, latency_override, default_live, live_fsw, recall_last, gate_listening};
    uint32_t hash=preset_hash(2166136261u,stamp,sizeof stamp);
#if COMPUTE_BLE
    unsigned midi=midi_clock_source | (midi_thru<<2);
    hash=preset_hash(hash,&midi,sizeof midi);
#endif
    hash=preset_hash(hash,&midi_global,sizeof midi_global);
    unsigned learn=llp_learning ? llp_learning|(llp_learn_slot<<8)|(llp_learn_control<<16) : 0;
    hash=preset_hash(hash,&learn,sizeof learn);
    for (unsigned i=0; i<FX_SLOTS; ++i)
        if (fx_live.slot[i]) hash=preset_hash(hash,&fx_live.slot[i]->crc,4);
    return preset_hash(hash,&llp_edit,sizeof llp_edit);
}

static __attribute__((noinline,minsize)) unsigned editor_action(unsigned op, const uint8_t *v, unsigned n)
{
#if COMPUTE_BLE
    if (op==ED_MIDI_CONFIG && n==2 && v[0]<=MIDI_CLOCK_BLE && v[1]<=1)
        return editor_midi_config(v[0],v[1]);
#endif
    if (op==ED_GATE_LEARN && !n) {panel_gate_learn(); return FX_OK;}
    if (op==ED_TEMP && !n) return llp_new();
    if (op==ED_NAME) return rename_preset(v,n);
    if ((op==ED_ADD || op==ED_REPLACE) && n==9) {
        for (unsigned i=0; i<STORE_SLOTS; ++i)
            if (!library.entries[i].kind && library.entries[i].id==fx_u32(v) && library.entries[i].generation==fx_u32(v+4)) {
                if (op==ED_ADD) return chain_add(i,v[8]);
                return chain_replace(i,v[8],0);
            }
        return FX_NOT_INSTALLED;
    }
    if (!n) return FX_FORMAT;
    unsigned a=v[0];
    if (op==ED_USB_ROUTES && n==2) return set_usb_routes(a,v[1]);
    if (op==ED_PANEL && n==2 && a<=2) {
        if (a) return set_panel_option(a==1 ? GLOBAL_FSW : GLOBAL_RECALL,v[1]);
        if (v[1]>1) return FX_BOUNDS;
        return default_live!=v[1] && prefs_save(logo_enabled,v[1]) ? FX_IO : FX_OK;
    }
    if (op==ED_GLOBAL_CC && (n==8 || n==MIDI_GLOBALS)) {
        MidiGlobal next=midi_defaults;
        memcpy(&next,v,n);
        return midi_global_apply(next);
    }
    if (op==ED_GLOBAL_CC && n==2) return midi_global_set(a,v[1]);
    if (op==ED_MAP && a<8) {
        if (n==1) {midi_remove(a); return FX_OK;}
        if (n==9) return midi_map(a,v[1],v[2],v[3],v[4],fx_u16(v+5),fx_u16(v+7));
    }
    if (op==ED_LEARN && n==3) return midi_arm(a,v[1],v[2]);
    if (op==ED_LATENCY_OVERRIDE && n==1) return set_latency_override(a);
    if (op==ED_OVERCLOCK && n==1 && a<=OC_ON) {set_preset_clock_mode(&llp_edit,a); return FX_OK;}
    if (op==ED_PRESET_COLOR && n==1 && a<PRESET_COLORS) {set_preset_color(&llp_edit,a); return FX_OK;}
    if (op==ED_SAVE_AS && n>=2 && n<=2+FX_SLOTS)
        return store_working_preset(a,0,v+2,n-2,v[1]);
    if (op==ED_EMPTY && n==1 && a<LLP_SLOTS) return llp_load(a,1);
    if (op==ED_SCENE_COLOR && n==3 && a<LLP_SCENES) {
        llp_edit.scene_color[a]=fx_u16(v+1);
        return FX_OK;
    }
    if (op==ED_SCENE && n==1) return llp_scene(a);
    if (op==ED_LOAD && n==1 && a<LLP_SLOTS) return llp_apply(a);
    if ((op==ED_SAVE || op==ED_CREATE) && n==1 && a<LLP_SLOTS)
        return llp_save(a,op==ED_CREATE);
    if (op==ED_LONG_TAP_MUTE && n==1 && a<=1) {llp_edit.long_tap_unmuted=!a; return FX_OK;}
    if (op==ED_SCENE_CC && n==1) return llp_set_scene_cc(a);
    if (op==ED_MIDI_BPM && n==1) return llp_set_midi_bpm(a);
    if (op==ED_BPM && n==1) return llp_set_bpm(a);
    if (op==ED_ROUTE && n==2 && a==2) return chain_merge(v[1]);
    if (op==ED_ROUTE && n==9) return chain_mix(a,v[1],v[2],v[3],v+4,v[8]);
    if (op==ED_ROUTE && n==5) return chain_split(a,v[1],v[2],v[3],v[4]);
    if (op==ED_ROUTE && n==1) return chain_route(a);
    if (op==ED_LATENCY && n==2 && a<6) return set_latency(latency_modes[a],v[1]);
    if (op==ED_GATE && n==4 && a<=1 && v[1]<GATE_THRESHOLDS && v[2]<GATE_CHOICES && v[3]<GATE_CHOICES) {
        if (a!=gate.enabled) panel_gate_toggle();
        if (a!=gate.enabled) return FX_MODE;
        if (gate.threshold!=v[1]) gate_listening=0;
        gate.threshold=v[1]; gate.attack=v[2]; gate.release=v[3];
        return FX_OK;
    }
    if (a>=FX_SLOTS) return FX_BOUNDS;
    if (op==ED_MOVE && n==2) return chain_move(a,v[1]);
    if (op==ED_REMOVE && n==1) return chain_remove(a);
    FxInstance *inst=fx_live.slot[a];
    if (!inst) return FX_ORDER;
#if COMPUTE_UNIFIED
    if (op==ED_NAM_MODEL && n==6) return nam_select(a,fx_u32(v+1),v[5]);
#endif
    if (op==ED_COPY_CUSTOM && n==1 && fx_seq_ref(inst,0) && fx_get(inst,fx_seq_ref(inst,0)-1)<4) {
        return fx_edit_control(inst,inst->image[32],0,1);
    }
    if (op==ED_ENABLE && n==2 && v[1]<=1)
        return ((fx_live.enabled>>a)&1)==v[1] ? FX_OK : fx_toggle(a);
    if (op==ED_PARAM && n==4 && v[1]<inst->image[32] && fx_writable(inst,v[1])) {
        unsigned value=fx_u16(v+2);
        FxControl c=fx_view_control(inst,v[1]);
        if (value<c.min || value>c.max || (value-c.min)%c.step) return FX_BOUNDS;
        return fx_edit_control(inst,v[1],value,0);
    }
    return FX_FORMAT;
}

enum { CP_PLAY_BYTES=34+LLP_GROUPS };
// Copilot reads only foreground-owned panel/preset data. A request after
// physical tuner exit immediately returns a normal snapshot without pitch.
static unsigned copilot_state(uint8_t *out,int extended)
{
    if (page==TUNER) {
        if (!tuning || !m3_available()) {out[0]=1; return 1;}
        out[0]=2;
        out[1]=tuner.note<0 ? 255 : tuner.note;
        out[2]=(uint8_t)tuner.cents;
        uint16_t hz=TUNE_A4_DEFAULT+tuner.reference_offset;
        memcpy(out+3,&hz,2);
        return 5;
    }
    out[0]=0;
    memcpy(out+1,&preset_epoch,4);
    out[5]=extended && llp_active==LLP_TEMP ? 254 : llp_active<0 ? 255 : llp_active;
    out[6]=llp_edit.scene;
    memcpy(out+7,&preset_palette[preset_color(&llp_edit)],2);
    memcpy(out+9,llp_edit.scene_color,8);
    preset_name(&llp_edit,(char *)out+17);
    for (unsigned g=0;g<LLP_GROUPS;++g) out[34+g]=llp_groups[g].used;
    if (extended) out[CP_PLAY_BYTES]=llp_active>=0 && sound_changed();
    return CP_PLAY_BYTES+extended;
}

enum { CP_SCENE, CP_LOAD, CP_TUNER_ON, CP_TUNER_OFF };
static unsigned copilot_exchange(const uint8_t *p,unsigned n,unsigned index,uint8_t *out,unsigned *size)
{
    if (p[0]==CP_PREVIEW) {
        if (n!=11 || fx_u32(p+7)!=preset_epoch || !llp_exists(index) || page==TUNER) return FX_ORDER;
        const LlpGroup *g=&llp_groups[index/LLP_PER_GROUP];
        unsigned slot=index%LLP_PER_GROUP;
        memcpy(out,&preset_palette[g->color[slot]],2);
        memcpy(out+2,g->name[slot],FX_SLOTS+1);
        *size=2+FX_SLOTS+1;
        return FX_OK;
    }
    int extended=p[0]==CP_ACTION ? !!(index&0x100) : index==1;
    if (p[0]==CP_ACTION) {
        index &= ~0x100u;
        if (index==CP_TUNER_ON && n==7) {
            if (page!=TUNER) panel_open_tuner();
        } else if (index==CP_TUNER_OFF && n==7) {
            if (page==TUNER) panel_home();
        } else {
            if (n!=12 || page==TUNER || fx_u32(p+7)!=preset_epoch) return FX_ORDER;
            unsigned rc;
            if (index==CP_SCENE && p[11]<LLP_SCENES) rc=llp_scene(p[11]);
            else if (index==CP_LOAD && llp_exists(p[11])) rc=llp_apply(p[11]);
            else return FX_BOUNDS;
            if (rc) return rc;
            panel_dirty=1;
        }
    } else if (p[0]!=CP_STATE || (n!=7 && n!=11) || index>1) return FX_FORMAT;
    *size=copilot_state(out,extended);
    if (p[0]==CP_STATE && n==11 && fx_u32(p+7)==preset_hash(2166136261u,out,*size))
        *size=0;
    return FX_OK;
}

static unsigned editor_active_slot(void)
{
    return llp_active==LLP_TEMP ? 254 : llp_active<0 ? 255 : llp_active;
}

static __attribute__((noinline)) unsigned editor_slot_values(unsigned index,unsigned first,const uint8_t *known,
                                   uint8_t *out,unsigned *size)
{
    FxInstance *inst=fx_live.slot[index];
    if (!inst || (first && first>=inst->image[32])) return FX_ORDER;
    const uint8_t *image=inst->image;
    uint32_t signature=preset_hash(inst->crc,inst->value+fx_parameter_offset(image),fx_snapshot_bytes(image));
    if (known && !first && signature==fx_u32(known)) return FX_OK;
    memcpy(out,&inst->crc,4); memcpy(out+4,&signature,4);
    out[8]=image[32]; *size=9;
    for (unsigned i=first;i<image[32] && i<first+24;++i) {
        uint8_t *d=out+*size;
        FxControl c=fx_view_control(inst,i);
        unsigned value=fx_display_value(inst,i);
        memcpy(d,&value,2); memcpy(d+2,&c.max,2);
        d[4]=(!fx_editor_visible(inst,i)) | ((!fx_writable(inst,i))<<1);
        *size+=5;
    }
    return FX_OK;
}

static __attribute__((noinline,minsize)) unsigned editor_exchange(const uint8_t *p, unsigned n, uint8_t *out, unsigned *size)
{
    static uint8_t last_edit[13+sizeof(MicroRecord)] __attribute__((section(".noinit")));
    static unsigned last_size;
    *size=0;
    if (n<7 || !fx_u32(p+1)) return FX_FORMAT;
    unsigned index=fx_u16(p+5);
    int quick=p[0]==ED_EDIT && (index&0x8000);
    if (quick) {
        index&=0x7fff;
        if (index!=ED_PARAM && index!=ED_ENABLE && index!=ED_SCENE) return FX_FORMAT;
    }
    if (p[0]>=CP_STATE && p[0]<=CP_ACTION) return copilot_exchange(p,n,index,out,size);
    if (!quick && (p[0]==ED_EDIT || p[0]==ED_MICRO) && n==last_size && !memcmp(last_edit,p,n)) return FX_OK;
    if (p[0]==ED_SLOT && (n==19 || n==23) && p[12]==3 && index<FX_SLOTS) {
        // Knob motion can change the revision between ED_STATE and ED_SLOT.
        // Reads may follow the current value only within the expected context.
        FxInstance *inst=fx_live.slot[index];
        if (!inst || fx_u32(inst->image+12)!=fx_u32(p+13) ||
            editor_active_slot()!=p[17] || llp_edit.scene!=p[18]) return FX_ORDER;
        return editor_slot_values(index,p[11],n==23 ? p+19 : NULL,out,size);
    }
#if COMPUTE_UNIFIED
    if (p[0]==ED_NAM_MODELS && n==11) {
        if (!store_ready || fx_u32(p+7)!=library.revision) return FX_ORDER;
        for (unsigned i=0;i<STORE_SLOTS && *size<7*17;++i) {
            unsigned models=nam_model_count(i);
            if (index>=models) {index-=models; continue;}
            const StoreEntry *e=&library.entries[i];
            unsigned addr=store_first_addr(i);
            if (!addr) return FX_DAMAGED;
            unsigned label=68+24*((nam_model_banks[i]&128) ? 6 : 3);
            do {
                memcpy(out+*size,&e->id,4);
                out[*size+4]=index;
                // Single 12-byte NOR read per label, with IRQ restoration
                // between labels. This path does not park the audio route.
                if (store_read(addr+label+12*index,out+*size+5,12))
                    return FX_IO;
                *size+=17;
            } while (++index<models && *size<7*17);
            index=0;
        }
        return FX_OK;
    }
#endif
    uint32_t rev=editor_revision();
    if (p[0]==ED_STATE && (n==7 || n==12) && (index<=5 || index==8 || index==12 || index==14 || index==15)) {
        if (n==12 && fx_u32(p+7)==rev && p[11]==(active_mode<0 ? 0 : dma.mode->frames))
            return FX_OK;
        memcpy(out,&rev,4);
        memcpy(out+4,&llp_generation,4);
        memcpy(out+8,&library.revision,4);
        unsigned limit=directory_bank<0 ? (0x80000-M6_STORE_LO)/M6_SECTOR : STORE_SECTORS;
        unsigned free_bytes=0;
        if (store_ready)
            for (unsigned i=2; i<limit; ++i) if (!library.owner[i]) free_bytes+=STORE_PAYLOAD;
        memcpy(out+12,&free_bytes,4);
        out[16]=editor_active_slot();
        out[17]=llp_edit.scene;
        out[18]=fx_live.parallel;
        out[19]=llp_edit.latency;
        out[20]=dsp_limit;
        out[21]=gate.enabled; out[22]=gate.threshold; out[23]=gate.attack; out[24]=gate.release;
        out[25]=active_mode<0 ? 0 : dma.mode->frames;
        memcpy(out+26,llp_edit.enabled,8);
        memcpy(out+34,&llp_missing,2);
        preset_name(&llp_edit,(char *)out+36);
        for (unsigned i=0; i<FX_SLOTS; ++i) memcpy(out+53+i*4,&llp_edit.slot[i].id,4);
        out[117]=preset_bpm;
        out[118]=midi_bpm_on;
        out[119]=master_bpm;
        memcpy(out+120,llp_edit.scene_color,sizeof llp_edit.scene_color);
        *size=120+sizeof llp_edit.scene_color;
        if (index) out[(*size)++]=preset_color(&llp_edit)&(index==15 ? 15 : 7);
        if (index>=2) out[(*size)++]=preset_clock_mode(&llp_edit);
        if (index>=3) out[(*size)++]=!llp_edit.long_tap_unmuted;
#if COMPUTE_BLE
        if (index>=5) out[118]|=(midi_clock_source<<1) | (midi_thru<<3);
#endif
        if (index>=5) out[118]|=128 | (latency_override<<4);
        if (index==8 || index>=12) {
            out[18]|=128;
            out[19]|=fx_live.pre<<3;
            out[23]|=route_mid(&fx_live)<<3;
            out[24]|=route_end(&fx_live)<<3;
            out[52]=route_balance(&fx_live); // name is bounded to bytes 36..51
            if (index>=12) {
                // Page 14 extends page 12 in the unused high bits of scene.
                if (index>=14) out[17]|=(send_gated<<2) | (usb_return<<4);
                unsigned b=out[52];
                if (index>=14 && gate_listening) out[18]|=32;
                out[18]|=64 | ((fx_live.mode ? fx_live.mode : ROUTE_STEREO)<<1) |
                    ((fx_live.mode ? fx_live.manual : b!=50)<<3);
                // Free bytes are a whole number of 3840-byte LIB6 pages.
                out[12]=free_bytes/STORE_PAYLOAD;
#if COMPUTE_LIB6
                if (hint_available() && hint_log.pages) out[18]|=16; // reclaimable inside free
#endif
                const uint8_t *mix=fx_live.mode ? fx_live.mix : (const uint8_t[]){100-b,100,b,100};
                memcpy(out+13,mix,3);
                out[52]=mix[3];
            }
        }
        if (index>=4) out[(*size)++]=(midi_global.value[1]&127) | ((llp_active>=0 && sound_changed())<<7);
        return FX_OK;
    }
    if (n<11 || fx_u32(p+7)!=rev) return FX_ORDER;
    if (p[0]==ED_STATE && ((index>=9 && index<=11) || index==13) && n==11) {
        memcpy(out,&midi_global,8);
        out[8]=llp_learning; out[9]=llp_learn_slot; out[10]=llp_learn_control;
        for (unsigned i=0;i<8;++i) {
            LlpMapping *m=&llp_edit.midi[i];
            uint8_t *row=out+11+9*i;
            unsigned field=m->used ? midi_field(m) : 0;
            row[0]=m->used | (field>255 ? 128 : 0); row[1]=m->slot; row[2]=field;
            row[3]=m->cc; row[4]=(llp_edit.custom>>i)&1;
            memcpy(row+5,&llp_edit.range[i],4);
        }
        *size=83;
        if (index>=10) {out[83]=default_live; out[84]=live_fsw==1; *size=85;}
        if (index>=11) {out[84]=live_fsw; out[85]=recall_last; *size=86;}
        if (index==13) {memcpy(out+86,midi_global.value+8,2); *size=88;}
        return FX_OK;
    }
    if (p[0]==ED_STATE && index==6 && n==11) {
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *inst=fx_live.slot[i];
            const uint8_t *d=inst ? fx_resources(inst->image) : NULL;
            out[i]=d ? d[0] : 0;
        }
        *size=FX_SLOTS;
        return FX_OK;
    }
    if (p[0]==ED_SLOT && (n==13 || n==17) && p[12]==3 && index<FX_SLOTS)
        return editor_slot_values(index,p[11],n==17 ? p+13 : NULL,out,size);
    if (p[0]==ED_MICRO && index<FX_SLOTS && n>=13 && n<=sizeof last_edit) {
        unsigned rc=micro_exchange(fx_live.slot[index],p+11,n-11,out,size);
        if (!rc && p[11]>=MP_LOAD) {
            live_target=0;
            memcpy(last_edit,p,n); last_size=n;
            panel_dirty=1;
        }
        return rc;
    }
    if (p[0]==ED_NAMES && n==11 && index>=256 && index<256+LLP_SLOTS) {
        unsigned i=index-256;
        *size=1;
        for (;i<LLP_SLOTS && *size<1+7*(FX_SLOTS+2);++i) if (llp_exists(i)) {
            out[(*size)++]=i;
            memcpy(out+*size,llp_groups[i/8].name[i%8],FX_SLOTS+1);
            *size+=FX_SLOTS+1;
        }
        out[0]=i;
        return FX_OK;
    }
    if (p[0]==ED_NAMES && n==11 && (index==LLP_SLOTS || index==LLP_SLOTS+1)) {
        int extended=index==LLP_SLOTS+1;
        *size=extended ? sizeof preset_palette : 16;
        memcpy(out,preset_palette,*size);
        if (!extended) {
            uint16_t amber=PANEL_AMBER;
            memcpy(out+14,&amber,2);
        }
        for (unsigned g=0;g<LLP_GROUPS;++g)
            for (unsigned i=0;i<LLP_PER_GROUP;++i)
                out[(*size)++]=llp_groups[g].color[i]&(extended ? 15 : 7);
        return FX_OK;
    }
    if (p[0]==ED_NAMES && n==11 && index<LLP_SLOTS) {
        for (; index<LLP_SLOTS && *size<6*(FX_SLOTS+2); ++index) {
            out[(*size)++]=!!llp_exists(index);
            memcpy(out+*size,llp_groups[index/8].name[index%8],FX_SLOTS+1);
            *size+=FX_SLOTS+1;
        }
        return FX_OK;
    }
    if (p[0]==ED_CHOICES && (n==13 || (n==14 && p[13]==4)) && index<FX_SLOTS) {
        FxInstance *inst=fx_live.slot[index];
        unsigned field=p[11], first=p[12];
        if (!inst || field>=inst->image[32]) return FX_BOUNDS;
        FxControl c=n==14 ? fx_control(inst->image,field) : fx_view_control(inst,field);
        unsigned count=1+(c.max-c.min)/c.step;
        if (!fx_choice(inst->image,field,c.min) || first>=count) return FX_BOUNDS;
        for (unsigned i=first; i<count && i<first+8; ++i) {
            memcpy(out+*size,fx_choice(inst->image,field,c.min+i*c.step),12);
            *size+=12;
        }
        return FX_OK;
    }
    int short_definition=0;
    // Validated, immutable definitions only. No code, state or factory data.
    if (p[0]==ED_SLOT && n==14 && p[12]==6 && index<FX_SLOTS) {
        FxInstance *inst=fx_live.slot[index];
        if (!inst) return FX_ORDER;
        const uint8_t *image=inst->image;
        // The metadata may exceed the original four-control page format
        // when there are no labels to share. Return its first page directly.
        if (image[6]<4 || (!fx_ui(image) && (fx_metadata(image)==image+68+24*image[32] ||
            !fx_u32(image+64)))) {
            if (p[11] || p[13]) return FX_BOUNDS;
            out[0]=out[1]=0;
            out+=2;
            short_definition=1;
            n=13;
        } else {
        unsigned len=fx_labels_end(image)-image, offset=p[11]+256u*p[13];
        if (offset>=len || len>65535) return FX_BOUNDS;
        unsigned bytes=len-offset>128 ? 128 : len-offset;
        memcpy(out,&len,2);
        out[2]=image[35]==2 ? fx_payload(image)[12]+1 : 0;
        out[3]=image[35]==2 ? fx_payload(image)[13]+1 : 0;
        memcpy(out+4,image+offset,bytes);
        *size=4+bytes;
        return FX_OK;
        }
    }
    if (p[0]==ED_SLOT && n==13 && p[12]==5 && index<FX_SLOTS) {
        FxInstance *inst=fx_live.slot[index];
        if (!inst) return FX_ORDER;
        const uint8_t *image=inst->image, *u=fx_ui(image);
        unsigned len=u ? fx_u16(fx_labels_end(image)-4)-2 : 0;
        unsigned offset=p[11]*96u;
        if (offset>len) return FX_BOUNDS;
        out[0]=image[35]==2 ? fx_payload(image)[12]+1 : 0;
        out[1]=image[35]==2 ? fx_payload(image)[13]+1 : 0;
        memcpy(out+2,&len,2);
        unsigned bytes=len-offset>96 ? 96 : len-offset;
        if (bytes) memcpy(out+4,u+offset,bytes);
        *size=4+bytes;
        return FX_OK;
    }
    if (p[0]==ED_SLOT && (n==12 || (n==13 && (p[12]==1 || p[12]==2 || p[12]==4 || short_definition))) && index<FX_SLOTS) {
        FxInstance *inst=fx_live.slot[index];
        unsigned first=p[11];
        if (!inst || (first%4 || (first && first>=inst->image[32]))) return FX_BOUNDS;
        memcpy(out,inst->image+40,20);
        out[20]=inst->image[32];
        *size=21;
        if (n==13 && p[12]>=2) {
            out[(*size)++]=(fx_seq_ref(inst,0)!=0) | (fx_ui(inst->image)!=NULL ? 8 : 0) | (inst->image[35]==2 ? 16 : 0) | ((inst->image[35]==2)<<1) |
                           (fx_nam(inst->image)<<2);
        }
        for (unsigned i=first; i<out[20] && i<first+4; ++i) {
            const uint8_t *param=fx_param(inst->image,i);
            uint8_t *d=out+*size;
            memset(d,0,22);
            memcpy(d,param,(inst->image[6]==2 || inst->image[6]==3) ? 8 : 12);
            if (inst->image[33]==7 && i==2) memcpy(d,"Volume\0\0\0\0\0",12);
            FxControl c=n==13 && (p[12]==4 || short_definition) ? fx_control(inst->image,i) : fx_view_control(inst,i);
            unsigned value=fx_display_value(inst,i);
            memcpy(d+12,&c.min,2); memcpy(d+14,&c.max,2);
            memcpy(d+16,&c.step,2); memcpy(d+18,&value,2); d[20]=c.unit;
            if (n==13) {
                if (!fx_writable(inst,i)) d[20]|=64;
                if (fx_signed_control(inst,i)) d[20]|=128;
            }
            if (n==13 && !fx_editor_visible(inst,i)) d[20]|=32;
            if (fx_choice(inst->image,i,value)) d[21]=1+(c.max-c.min)/c.step;
            *size+=22;
            if (n==13 && p[12]>=2) {
                const uint8_t *meta=fx_metadata_control(inst->image,i);
                unsigned special=fx_meta_promoted(inst,i);
                d[22]=meta ? meta[2] : 255;
                d[23]=special && special<=c.max ? 1+(special-c.min)/c.step : 0;
                *size+=2;
            }
        }
        if (short_definition) *size+=2;
        return FX_OK;
    }
    if (p[0]!=ED_EDIT || n>sizeof last_edit) return FX_FORMAT;
    int fader=index==ED_ROUTE && (n==16 || n==20) && same_fork(n==20 ? 1 : p[11],p[12],p[13],p[14]);
    unsigned rc=editor_action(index,p+11,n-11);
    if (!rc && !fader && page==CHAIN_VIEW && (index==ED_ROUTE || index==ED_MOVE || index==ED_ADD ||
        index==ED_REPLACE || index==ED_REMOVE)) chain_panel_open();
    if (!rc) {
        live_target=0;
        if (quick) {
            uint32_t updated=editor_revision();
            memcpy(out,&updated,4);
            memcpy(out+4,&llp_edit.enabled[llp_edit.scene],2);
            out[6]=llp_edit.scene | ((llp_active>=0 && sound_changed())<<7);
            *size=7;
            if (index==ED_PARAM) {
                unsigned value=fx_display_value(fx_live.slot[p[11]],p[12]);
                memcpy(out+7,&value,2); *size=9;
            }
        }
        memcpy(last_edit,p,n);
        last_size=n;
        panel_dirty=1;
    }
    return rc;
}
