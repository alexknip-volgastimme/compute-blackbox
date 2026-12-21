// SPDX-License-Identifier: GPL-3.0-only
// PARA selects a field, push edits it. Row numbers stay stable across deletes.
enum { MAP_ROW, MAP_SLOT, MAP_TARGET, MAP_CC, MAP_LOW, MAP_HIGH, MAP_DELETE };
static struct { uint8_t field,row,editing; unsigned value; } mp __attribute__((section(".fx_states")));

static void midi_panel_open(void)
{
    memset(&mp,0,sizeof mp);
    llp_learning=0;
}

static unsigned midi_current(unsigned row,unsigned field)
{
    if (setup_group==GLOBAL_GROUP) return midi_global.value[field];
    LlpMapping *m=&llp_edit.midi[row];
    if (field==MAP_ROW) return row;
    if (field==MAP_SLOT) return m->used ? m->slot : 0;
    if (field==MAP_CC) return m->cc;
    unsigned target=m->used ? midi_field(m) : MIDI_BYPASS;
    if (field==MAP_TARGET) return target;
    unsigned custom=(llp_edit.custom>>row)&1;
    FxInstance *inst=m->used ? fx_live.slot[m->slot] : NULL;
    if (!inst || target>=inst->image[32]) return custom;
    FxControl c=fx_view_control(inst,target);
    if (!custom) return field==MAP_LOW ? c.min : c.max;
    return midi_range(field==MAP_LOW ? llp_edit.range[row].lo : llp_edit.range[row].hi,c);
}

static __attribute__((noinline,minsize,section(".xip_cold"))) void midi_panel(int step,int shift)
{
    unsigned f=mp.field, global=setup_group==GLOBAL_GROUP, row=mp.row;
    LlpMapping *m=&llp_edit.midi[row];
    unsigned target=m->used ? midi_field(m) : MIDI_BYPASS;
    FxInstance *inst=m->used ? fx_live.slot[m->slot] : NULL;
    llp_message=0;
    if (llp_learning) {llp_learning=0; return;}
    if (!mp.editing) {
        if (step) {
            do f=wrapped(f,step,global ? 8 : 7);
            while (!global && ((f>MAP_SLOT && !m->used) || (f==MAP_HIGH && target==MIDI_BYPASS)));
            mp.field=f;
        } else if (!global && f==MAP_DELETE) {
            midi_remove(row);
            mp.field=0;
        } else {
            mp.value=midi_current(row,f);
            mp.editing=1;
        }
        return;
    }
    unsigned v=mp.value;
    if (step) {
        if (global || f==MAP_CC) {
            v=wrapped(v,step*(shift && f ? 10 : 1),global && !f ? 17 : 130);
            if (!global && v==MIDI_OFF) v=step>0 ? MIDI_LEARN : 127;
        } else if (f==MAP_ROW) v=wrapped(v,step,8);
        else if (f==MAP_SLOT) v=wrapped(v,step,FX_SLOTS);
        else if (inst && f==MAP_TARGET) {
            unsigned n=inst->image[32];
            do v=wrapped(v>=n ? n : v,step,n+1);
            while (v<n && !fx_writable(inst,v));
            if (v==n) v=MIDI_BYPASS;
        } else if (target==MIDI_BYPASS) v=!v;
        else if (inst && target<inst->image[32]) {
            FxControl c=fx_view_control(inst,target);
            int next=(int)v+step*(int)c.step*(shift ? 10 : 1);
            v=next<(int)c.min ? c.min : next>(int)c.max ? c.max : (unsigned)next;
        }
        mp.value=v;
        return;
    }
    mp.editing=0;
    unsigned rc=FX_OK;
    if (v==MIDI_LEARN && (global || f==MAP_CC)) rc=midi_arm(global ? LEARN_GLOBAL : LEARN_ROW,0,global ? f : row);
    else if (global) rc=midi_global_set(f,v);
    else if (f==MAP_ROW) mp.row=v;
    else if (m->used && v==midi_current(row,f)) return;
    else if (f==MAP_SLOT || f==MAP_TARGET)
        rc=midi_map(row,f==MAP_SLOT ? v : m->slot,f==MAP_SLOT ? MIDI_BYPASS : v,m->used ? m->cc : 0,0,0,0);
    else if (f==MAP_CC) m->cc=v;
    else rc=midi_map(row,m->slot,target,m->cc,target==MIDI_BYPASS ? v : 1,
                     f==MAP_LOW ? v : midi_current(row,MAP_LOW),f==MAP_HIGH ? v : midi_current(row,MAP_HIGH));
    if (rc) llp_message=global ? "CC conflict / save failed" : "Check FX slot";
}
