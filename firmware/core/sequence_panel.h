// SPDX-License-Identifier: GPL-3.0-only
// One foreground transaction belongs to one live instance and preset generation.
enum { SEQ_SELECT, SEQ_VALUE };
static unsigned preset_epoch;
static struct {
    FxInstance *inst;
    uint32_t epoch, crc;
    unsigned cursor, mode, resizing, capacity, length, length_ref;
    uint8_t steps[32];
} seq;

static int seq_panel_visible(const FxInstance *inst,unsigned field)
{
    return fx_field_visible(inst,field) && fx_step_index(inst,field)<=0;
}

static void seq_open(FxInstance *inst)
{
    memset(&seq,0,sizeof seq);
    seq.inst=inst;
    seq.epoch=preset_epoch;
    seq.crc=inst->crc;
    seq.capacity=fx_seq_capacity(inst);
    seq.length_ref=fx_seq_length_ref(inst);
    for (unsigned i=0;i<seq.capacity;++i) seq.steps[i]=fx_seq_ref(inst,4+i)-1;
    page=SEQUENCE_VIEW;
    panel_dirty=1;
}

static void seq_exit(void)
{
    seq.inst=NULL;
    page=FX_VIEW;
    if (!fx_live.slot[fx_selected]) panel_home();
    panel_dirty=1;
}

static int seq_current(void)
{
    FxInstance *inst=fx_live.slot[fx_selected];
    if (!inst || inst!=seq.inst || preset_epoch!=seq.epoch || inst->crc!=seq.crc ||
        !fx_field_visible(inst,fx_field)) {seq_exit(); return 0;}
    seq.length=seq.length_ref ? fx_get(inst,seq.length_ref-1) : seq.capacity;
    if (seq.length<2) seq.length=2;
    if (seq.length>seq.capacity) seq.length=seq.capacity;
    if (seq.cursor>=seq.length) seq.cursor=seq.length-1;
    return 1;
}

static void seq_click(void)
{
    if (!seq_current()) return;
    seq.mode=seq.mode==SEQ_SELECT ? SEQ_VALUE : SEQ_SELECT;
    panel_dirty=1;
}

static void seq_adjust(int delta,int held)
{
    if (!seq_current()) return;
    panel_dirty=1;
    if (held && !seq.length_ref) return;
    seq.resizing=held;
    if (!held && seq.mode==SEQ_SELECT) {seq.cursor=wrapped(seq.cursor,delta,seq.length); return;}
    unsigned field=held ? seq.length_ref-1 : seq.steps[seq.cursor];
    const uint8_t *rule=fx_ui_rule(seq.inst,field,0);
    if (rule && (!rule[2] || !fx_meta_condition(seq.inst,rule[2],rule[3],fx_u16(rule+4)))) return;
    FxControl c=fx_view_control(seq.inst,field);
    int current=fx_display_value(seq.inst,field);
    int next=current+delta*(int)c.step;
    if (next<(int)c.min) next=c.min;
    if (next>(int)c.max) next=c.max;
    if (next==current) return;
    fx_edit_control(seq.inst,field,next,!held && seq.mode==SEQ_VALUE);
    if (held) seq_current();
}
