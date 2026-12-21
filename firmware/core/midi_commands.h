// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. Routing to LLFX MIDI ports is independent of this layer.
static int midi_valid(const MidiGlobal *g)
{
    if (g->value[0]>16) return 0;
    for (unsigned i=1;i<8;++i) {
        unsigned cc=g->value[i];
        if (cc>MIDI_OFF) return 0;
        for (unsigned j=1;j<i;++j) if (cc!=MIDI_OFF && cc==g->value[j]) return 0;
    }
    return 1;
}

static unsigned midi_global_apply(MidiGlobal next)
{
    if (!midi_valid(&next)) return FX_ORDER;
    MidiGlobal old=midi_global;
    if (!memcmp(&next,&old,sizeof old) && midi_saved) return FX_OK;
    midi_global=next;
    if (midi_save()) {midi_global=old; return FX_IO;}
    fx_drop_contacts(6);
    memset(midi_down,0,sizeof midi_down);
    return FX_OK;
}

static unsigned midi_global_set(unsigned field,unsigned value)
{
    if (field>=8 || value>MIDI_OFF) return FX_BOUNDS;
    MidiGlobal next=midi_global;
    next.value[field]=value;
    return midi_global_apply(next);
}

static unsigned llp_set_scene_cc(unsigned cc) {return midi_global_set(MIDI_SELECT,cc);}

static void midi_remove(unsigned i)
{
    memset(&llp_edit.midi[i],0,sizeof(LlpMapping));
    llp_edit.custom&=~(1u<<i);
    llp_edit.range[i].lo=llp_edit.range[i].hi=0;
}

enum { MIDI_BYPASS=255 };
static unsigned midi_field(const LlpMapping *m)
{
    if (m->used==1)
        return m->control==LLP_BYPASS_CONTROL ? MIDI_BYPASS : m->control-(m->control>LLP_BYPASS_CONTROL);
    FxInstance *inst=fx_live.slot[m->slot];
    if (inst) for (unsigned i=0;i<inst->image[32];++i) {
        const uint8_t *d=fx_metadata_control(inst->image,i);
        if (d && d[1] && d[0]==m->control) return i;
    }
    return 256;
}

static unsigned midi_map(unsigned row,unsigned slot,unsigned field,unsigned cc,unsigned custom,unsigned lo,unsigned hi)
{
    if (row>=8 || slot>=FX_SLOTS || cc>127 || custom>1) return FX_BOUNDS;
    FxInstance *inst=fx_live.slot[slot];
    if (!inst) return FX_ORDER;
    LlpMapping m={1,cc,slot,LLP_BYPASS_CONTROL};
    if (field!=MIDI_BYPASS) {
        if (field>=inst->image[32] || !fx_writable(inst,field)) return FX_BOUNDS;
        const uint8_t *d=fx_metadata_control(inst->image,field);
        if (d && d[1]) {m.used=2; m.control=d[0];}
        else m.control=field+(field>=LLP_BYPASS_CONTROL);
        FxControl c=fx_view_control(inst,field);
        if (custom && (lo<c.min || lo>c.max || hi<c.min || hi>c.max ||
                       (lo-c.min)%c.step || (hi-c.min)%c.step)) return FX_BOUNDS;
    }
    midi_remove(row);
    llp_edit.midi[row]=m;
    if (custom) {
        llp_edit.custom|=1u<<row;
        if (field!=MIDI_BYPASS) {llp_edit.range[row].lo=lo; llp_edit.range[row].hi=hi;}
    }
    return FX_OK;
}

static unsigned midi_arm(unsigned kind,unsigned slot,unsigned field)
{
    if (kind==LEARN_TARGET || kind==LEARN_FOOT) {
        FxInstance *inst=slot<FX_SLOTS ? fx_live.slot[slot] : NULL;
        if (!inst) return FX_ORDER;
        if (kind==LEARN_FOOT) {
            if (!inst->foot_cc) return FX_ORDER;
            field=inst->foot_cc-1;
        } else if (field!=MIDI_BYPASS && (field>=inst->image[32] || !fx_writable(inst,field))) return FX_ORDER;
    } else {
        slot=FX_SLOTS;
        if (kind>LEARN_ROW || field>=8 || (kind==LEARN_GLOBAL && !field) ||
            (kind==LEARN_ROW && !llp_edit.midi[field].used)) return FX_ORDER;
    }
    llp_learning=kind;
    llp_learn_slot=slot;
    llp_learn_control=field;
    panel_fx_notice=0;
    panel_dirty=1;
    return FX_OK;
}

static void llp_learn(unsigned slot,unsigned control)
{
    unsigned field=control==LLP_BYPASS_CONTROL ? MIDI_BYPASS : control-(control>LLP_BYPASS_CONTROL);
    FxInstance *inst=fx_live.slot[slot];
    midi_arm(inst && inst->foot_cc==field+1 ? LEARN_FOOT : LEARN_TARGET,slot,field);
}

static unsigned llp_bind(unsigned cc)
{
    unsigned field=llp_learn_control, slot=llp_learn_slot;
    if (llp_learning==LEARN_GLOBAL) return midi_global_set(field,cc);
    if (llp_learning==LEARN_ROW) {
        if (!llp_edit.midi[field].used) return FX_ORDER;
        llp_edit.midi[field].cc=cc;
        return FX_OK;
    }
    FxInstance *inst=slot<FX_SLOTS ? fx_live.slot[slot] : NULL;
    if (!inst) return FX_ORDER;
    if (llp_learning==LEARN_FOOT)
        return inst->foot_cc==field+1 ? fx_edit_control(inst,field,cc,0) : FX_ORDER;
    unsigned row=8;
    for (unsigned i=0;i<8;++i) {
        LlpMapping *m=&llp_edit.midi[i];
        if (m->used && m->slot==slot && midi_field(m)==field) {
            m->cc=cc;
            return FX_OK;
        }
        if (!m->used && row==8) row=i;
    }
    return row==8 ? FX_FULL : midi_map(row,slot,field,cc,0,0,0);
}

static unsigned midi_range(unsigned value,FxControl c)
{
    if (value<=c.min) return c.min;
    if (value>=c.max) return c.max;
    return c.min+(value-c.min)/c.step*c.step;
}

static unsigned midi_apply(unsigned i,unsigned value,int press,FxSetup *next)
{
    LlpMapping *m=&llp_edit.midi[i];
    FxInstance *inst=fx_live.slot[m->slot];
    if (!inst) return FX_OK;
    unsigned field=midi_field(m), custom=llp_edit.custom&(1u<<i);
    if (field==MIDI_BYPASS) {
        int change=custom ? press : !!(fx_live.enabled&(1u<<m->slot))!=(value>=64);
        if (change) next->enabled=(next->enabled&~(1u<<m->slot))|(~fx_live.enabled&(1u<<m->slot));
        return FX_OK;
    }
    if (field>=inst->image[32] || !fx_writable(inst,field)) return FX_OK;
    FxControl c=fx_view_control(inst,field);
    unsigned lo=custom ? midi_range(llp_edit.range[i].lo,c) : c.min;
    unsigned hi=custom ? midi_range(llp_edit.range[i].hi,c) : c.max;
    unsigned steps=((lo-c.min)/c.step*(127-value)+(hi-c.min)/c.step*value+63)/127;
    return fx_edit_control(inst,field,c.min+c.step*steps,0);
}

static void midi_foot(unsigned source,unsigned key,unsigned value)
{
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *inst=fx_live.slot[i];
        if (!inst || !inst->foot_cc || !(fx_live.enabled&(1u<<i))) continue;
        unsigned mode=fx_get(inst,inst->foot_cc-2);
        if ((mode==1 || mode==2) && fx_get(inst,inst->foot_cc-1)==key) {
            fm1_irq_off();
            fx_contact(inst,2u<<source,value>=64,0);
            fm1_irq_on();
        }
    }
}

static __attribute__((noinline,minsize,section(".xip_cold"))) void midi_command(unsigned source,uint32_t received,unsigned pkt)
{
    unsigned st=(pkt>>8)&255, key=(pkt>>16)&127, value=(pkt>>24)&127;
    unsigned channel=midi_global.value[0], rc=0;
    if (channel!=16 && (st&15)!=channel) return;
    if ((st>>4)==12 && key<LLP_SLOTS && llp_exists(key)) {
        if (page==CONFIRM_VIEW) return;
        rc=preset_change!=PRESET_AUTO_DISCARD && sound_changed() ? request_preset(ASK_LOAD,key) : llp_apply(key);
    } else if ((st>>4)!=11) return;
    else {
        unsigned mask=1u<<(key&7);
        uint8_t *down=&midi_down[source][key>>3];
        int press=value>=64 && !(*down&mask);
        *down=value>=64 ? *down|mask : *down&~mask;
        if (value<64) midi_foot(source,key,value);
        if (llp_learning) {
            rc=llp_bind(key);
            llp_learning=0;
            panel_notice(rc==FX_ORDER ? "CC in use" : rc ? "Learn failed" : "CC learned");
            panel_dirty=1;
            return;
        }
        unsigned cmd=1;
        while (cmd<8 && midi_global.value[cmd]!=key) ++cmd;
        if (cmd==MIDI_SELECT) {
            if (value<4) rc=llp_scene(value);
        } else if (cmd==8) {
            if (value>=64) midi_foot(source,key,value);
            FxSetup next=fx_live;
            for (unsigned i=0;i<8;++i)
                if (llp_edit.midi[i].used && llp_edit.midi[i].cc==key) rc|=midi_apply(i,value,press,&next);
            if (next.enabled!=fx_live.enabled) rc|=fx_publish_route(&next,DMA_TOGGLE);
        } else if (press) {
            if (cmd<=MIDI_SCENE_NEXT) rc=llp_scene((llp_edit.scene+(cmd==MIDI_SCENE_NEXT ? 1 : 3))&3);
            else if (cmd<=MIDI_PRESET_NEXT) {
                if (page!=CONFIRM_VIEW) preset_step(cmd==MIDI_PRESET_NEXT ? 1 : -1);
            } else if (cmd==MIDI_TAP) tempo_tap(received);
            else if (page==TUNER) panel_home();
            else {if (tap_mode) tempo_mode_toggle(); panel_open_tuner();}
        }
    }
    if (rc && rc!=FX_MODE) adaptive_notice("Preset MIDI failed");
    panel_dirty=1;
}

static inline void llp_midi(unsigned pkt) {midi_command(LLFX_MIDI_USB,usb_ms,pkt);}
