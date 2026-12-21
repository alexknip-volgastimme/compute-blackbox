// SPDX-License-Identifier: GPL-3.0-only
static __attribute__((noinline,minsize,section(".xip_cold"))) void midi_view(void)
{
    static const char *const global_names[]={"RX CHANNEL","SCENE SELECT","SCENE PREV","SCENE NEXT",
        "PRESET PREV","PRESET NEXT","TAP TEMPO","TUNER"};
    static const char *const names[]={"","FX SLOT","TARGET","CC","MIN","MAX","DELETE"};
    unsigned f=mp.field, global=setup_group==GLOBAL_GROUP;
    unsigned row=!global && f==MAP_ROW && mp.editing ? mp.value : mp.row;
    const LlpMapping *m=&llp_edit.midi[row];
    int pending_slot=mp.editing && f==MAP_SLOT && mp.value!=m->slot;
    unsigned target=global ? 0 : midi_current(row,MAP_TARGET);
    char buf[32];
    unsigned first;
    if (global) {
        line(0,"MIDI",NAME,WHT,BLK);
        first=f<=2 ? 0 : f>=6 ? 4 : f-2;
    } else {
        // Keep the assignment number visible while scrolling through its fields.
        memcpy(number(buf,row+1),"/8",3);
        cell(0,0,180,"MIDI Assignments",NAME,WHT,BLK,FLAT);
        cell(0,1,60,buf,MEDIUM,f ? WHT : BLK,f ? UI_CARD : mp.editing ? YEL : WHT,FLAT);
        first=f<=MAP_LOW ? MAP_SLOT : f==MAP_DELETE && target!=MIDI_BYPASS ? MAP_CC : MAP_TARGET;
    }
    for (unsigned r=1,field=first;r<=4;++r,++field) {
        if (!global) {
            // A new slot gets its own target and range on commit. Do not
            // label the preview with the previous effect's parameters.
            if (field>MAP_SLOT && (!m->used || pending_slot)) {
                if (field>MAP_CC) break;
                cell(r,0,96,names[field],MEDIUM,UI_DIM,UI_CARD,FLAT);
                cell(r,1,144,"--",MEDIUM,UI_DIM,UI_CARD,FLAT);
                continue;
            }
            if (field==MAP_HIGH && target==MIDI_BYPASS) ++field;
            if (field==MAP_DELETE) {
                line(r,names[field],MEDIUM,f==field ? BLK : WHT,f==field ? YEL : UI_CARD);
                break;
            }
        }
        int selected=f==field;
        unsigned v=selected && mp.editing ? mp.value : midi_current(row,field);
        const char *label=global ? global_names[field] : names[field];
        const char *value=buf;
        if (global || field==MAP_CC) {
            if (!field) { if (v==16) value="OMNI"; else number(buf,v+1); }
            else if (v==MIDI_OFF) value="OFF";
            else if (v==MIDI_LEARN) value="LEARN";
            else if (global) { memcpy(buf,"CC ",3); number(buf+3,v); }
            else number(buf,v);
        } else if (field==MAP_SLOT) {
            if (!m->used && !(selected && mp.editing)) value="Empty";
            else {
                char *end=number(buf,v+1);
                *end++=' ';
                const char *s=slot_title(v);
                while ((*end++=*s++)) {}
            }
        } else if (field==MAP_TARGET) {
            FxInstance *inst=fx_live.slot[m->slot];
            value=v==MIDI_BYPASS ? "BYPASS" : inst && v<inst->image[32] ? (const char *)fx_param(inst->image,v) : "--";
        } else if (mp.editing && f==MAP_TARGET && mp.value!=target) {
            // The new target has no saved range until PARA confirms it.
            break;
        } else if (target==MIDI_BYPASS) {
            label="BYPASS";
            value=v ? "TOGGLE":"DIRECT";
        } else number(buf,v);
        setting_pair(r,global ? 152 : 96,label,value,selected,mp.editing);
    }
    line(5,llp_learning ? "Move CC   Push: cancel" : llp_message ? llp_message :
         !global && f==MAP_DELETE ? "Push: delete  2xHOME back" :
         mp.editing ? "Turn: edit   Push: apply" : "Push: edit   2xHOME back",SMALL,UI_DIM,BLK);
}
