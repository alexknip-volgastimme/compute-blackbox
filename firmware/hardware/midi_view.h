// SPDX-License-Identifier: GPL-3.0-only
static __attribute__((noinline,minsize,section(".xip_cold"))) void midi_view(void)
{
    static const char *const global_names[]={"RX CHANNEL","SCENE SELECT","SCENE PREV","SCENE NEXT",
        "PRESET PREV","PRESET NEXT","TAP TEMPO","TUNER"};
    static const char *const names[]={"ASSIGNMENT","FX SLOT","TARGET","CC","MIN","MAX","DELETE"};
    unsigned f=mp.field, global=setup_group==GLOBAL_GROUP;
    unsigned v=mp.editing ? mp.value : midi_current(f);
    unsigned target=midi_current(MAP_TARGET);
    char buf[24];
    const char *value=buf;
    number(buf,v);
    line(0,global ? "MIDI" : "MIDI Assignments",NAME,WHT,BLK);
    const char *label=global ? global_names[f] : names[f];
    if (global || f==MAP_CC) {
        if (!f) {if (v==16) value="OMNI"; else number(buf,v+1);}
        else if (v==MIDI_OFF) value="OFF";
        else if (v==MIDI_LEARN) value="LEARN";
    } else if (f==MAP_ROW || f==MAP_SLOT) number(buf,v+1);
    else if (f==MAP_TARGET) {
        FxInstance *inst=fx_live.slot[midi_current(MAP_SLOT)];
        value=v==MIDI_BYPASS ? "BYPASS" : inst && v<inst->image[32] ? (const char *)fx_param(inst->image,v) : "--";
    } else if (f==MAP_DELETE) value="Push to delete";
    else if (target==MIDI_BYPASS) {label="BYPASS"; value=v ? "TOGGLE":"DIRECT";}
    line(2,label,MEDIUM,mp.editing ? WHT : YEL,UI_CARD);
    line(3,value,NAME,mp.editing ? YEL : WHT,UI_CARD);
    if (!global) {
        unsigned row=f==MAP_ROW ? v : mp.row;
        unsigned slot=f==MAP_SLOT ? v : llp_edit.midi[row].slot;
        line(1,llp_edit.midi[row].used || f==MAP_SLOT ? fx_live.slot[slot] ? slot_title(slot) : "Missing" : "Empty",MEDIUM,UI_DIM,BLK);
        if (llp_edit.midi[row].used) {memcpy(buf,"CC ",3); number(buf+3,llp_edit.midi[row].cc); line(4,buf,MEDIUM,UI_DIM,BLK);}
    }
    line(5,llp_learning ? "Move CC   Push: cancel" : llp_message ? llp_message :
         mp.editing ? "Turn: edit   Push: apply" : "Push: edit   2xHOME back",SMALL,UI_DIM,BLK);
}
