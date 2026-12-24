// SPDX-License-Identifier: GPL-3.0-only
// LMD1 foreground presentation trailer, following all migration rows.
enum { UI_TREE=64, UI_BEHAVIOR=62, UI_SETUP=63, UI_HEADER=22, UI_SECTION=17, UI_RULE=8, UI_REF=3, UI_ALT=4 };
static __attribute__((noinline)) const uint8_t *fx_ui(const uint8_t *p)
{
    const uint8_t *m=fx_metadata(p);
    if (!m || !(m[9]&16)) return NULL;
    const uint8_t *end=fx_labels_end(p)-2;
    return end-fx_u16(end-2);
}

static int ui_grid(const uint8_t *d,unsigned value)
{
    unsigned min=fx_u16(d+12);
    return value>=min && value<=fx_u16(d+14) && (value-min)%d[18]==0;
}
static int ui_range(const uint8_t *d,unsigned top)
{
    return !fx_u16(d+12) && fx_u16(d+14)==top && d[18]==1;
}
static unsigned ui_header(const uint8_t *u) { return u[0]&128 ? 9+u[7] : UI_HEADER; }
static unsigned ui_groups(const uint8_t *u) { return u[0]&63; }

// Inline sections share the root cursor. A field may occur only once per menu.
static unsigned ui_menu(const uint8_t *groups,unsigned g)
{
    return g && (groups[UI_SECTION*(g-1)]&32) ? 0 : g;
}

static unsigned fx_ui_validate(const uint8_t *p,const uint8_t *u,unsigned size)
{
    unsigned count=p[32];
    if (size<11 || fx_u16(u+size-2)!=size || ui_groups(u)>32) return FX_FORMAT;
    int ext=!!(u[0]&128);
    unsigned first=ext ? 9 : 6, end=ui_header(u);
    unsigned required=end+2*count+UI_SECTION*ui_groups(u)+UI_RULE*u[1]+2;
    int tree=u[0]&UI_TREE;
    if (size<required) return FX_FORMAT;
    if (ext && (u[7]<2 || u[7]>32 || u[8]>1 ||
        (u[8] && (!fx_state_bytes(p) || p[35] || fx_nam(p))))) return FX_FORMAT;
    if (ext && u[6]) {
        if (u[6]>count) return FX_FORMAT;
        const uint8_t *len=fx_param(p,u[6]-1);
        if (fx_u16(len+12)<2 || fx_u16(len+14)!=u[7] || len[18]!=1) return FX_FORMAT;
    }
    if (u[2] && (!fx_sequence(p) || end-first!=16)) return FX_FORMAT;
    for (unsigned i=2;i<end;++i) {
        if (ext && (i==7 || i==8)) continue;
        unsigned r=u[i];
        if (r>count || (!u[2] && i<6 && r)) return FX_FORMAT;
        if (!r) {
            if (i>=first && (ext || u[2])) return FX_FORMAT;
            continue;
        }
        if (i>=first && !ext && !u[2]) return FX_FORMAT;
        const uint8_t *c=fx_param(p,r-1);
        if (u[2] && (i==2 || i>=first) && !ui_range(c,i==2 ? 4 : 48)) return FX_FORMAT;
        if (ext || i>=first) for (unsigned j=ext ? 2 : first;j<i;++j)
            if (!(ext && (j==7 || j==8)) && r==u[j]) return FX_FORMAT;
    }
    unsigned sync=0;
    const uint8_t *d=u+end;
    for (unsigned i=0;i<count;++i,d+=2) {
        if (d[1]>3) return FX_FORMAT;
        unsigned unit=fx_param(p,i)[19];
        if (tree && d[0]==UI_SETUP) {
            if (unit!=LLFX_UNIT_TAILS && sync++) return FX_FORMAT;
        } else if (tree && d[0]==UI_BEHAVIOR) {
            if (unit==LLFX_UNIT_TAILS || unit==LLFX_UNIT_SYNC) return FX_FORMAT;
        } else if (d[0]>ui_groups(u) ||
                   (tree && (unit==LLFX_UNIT_TAILS || unit==LLFX_UNIT_SYNC))) return FX_FORMAT;
        const uint8_t *c=fx_param(p,i);
        if ((d[1]==2 && !fx_u16(c+22)) ||
            (d[1]==3 && !ui_range(c,48))) return FX_FORMAT;
    }
    const uint8_t *groups=d;
    for (unsigned i=0;i<ui_groups(u);++i,d+=UI_SECTION) {
        unsigned parent=d[0]&31;
        if ((tree ? parent>i : d[0]>2) || !fx_label(d+1,16)) return FX_FORMAT;
        if (tree && parent && ((d[0]|groups[UI_SECTION*(parent-1)])&32)) return FX_FORMAT;
        if (d[0]&128) {
            if (size<required+16 || !fx_label(u+required-2,16)) return FX_FORMAT;
            required+=16;
        }
    }
    if (size!=required) return FX_FORMAT;
    unsigned foot=0, refs=0;
    const uint8_t *placements=d;
    for (unsigned i=0;i<u[1];++i,d+=UI_RULE) {
        if (d[1]==UI_REF) {
            if (!tree || i!=refs++ || count+refs>255 || d[0]>=count || d[2]>ui_groups(u) ||
                d[3]>count || (i && d[3]<d[3-UI_RULE]) || fx_u32(d+4)) return FX_FORMAT;
            unsigned g=u[end+2*d[0]], unit=fx_param(p,d[0])[19];
            unsigned menu=ui_menu(groups,d[2]);
            if (g>=UI_BEHAVIOR || ui_menu(groups,g)==menu || unit==7 || unit==8 || fx_metadata_control(p,d[0])[8]) return FX_FORMAT;
            for (unsigned j=2;j<end;++j)
                if (!(ext && (j==7 || j==8)) && u[j]==d[0]+1) return FX_FORMAT;
            for (const uint8_t *r=placements;r<d;r+=UI_RULE)
                if (r[0]==d[0] && ui_menu(groups,r[2])==menu) return FX_FORMAT;
            continue;
        }
        if (d[1]==2) for (unsigned j=0;j<refs;++j)
            if (placements[j*UI_RULE]==d[0]) return FX_FORMAT;
        if (d[0]>=count || (d[1]>2 && d[1]!=UI_ALT) || d[2]>count || d[3]>1 || (d[1]==1 && !d[2])) return FX_FORMAT;
        const uint8_t *c=fx_param(p,d[0]);
        unsigned max=fx_u16(d+6);
        if (d[1]==UI_ALT) {
            if (u[end+2*d[0]+1]==3 || fx_u16(fx_metadata_control(p,d[0])+6)) return FX_FORMAT;
            for (unsigned j=2;j<end;++j)
                if (!(ext && (j==7 || j==8)) && u[j]==d[0]+1) return FX_FORMAT;
            for (const uint8_t *r=placements;r<d;r+=UI_RULE)
                if (r[1]==UI_ALT && r[0]==d[0]) return FX_FORMAT;
        }
        if (d[1]==UI_ALT && (!tree || !d[2] || d[2]==d[0]+1 || d[3] || fx_u32(d+4)!=1 ||
            !ui_range(fx_param(p,d[2]-1),1) || c[19] || !fx_u16(c+22))) return FX_FORMAT;
        if (d[1]==2 && (foot++ || p[33]!=2 || p[35] || !ui_range(c,2))) return FX_FORMAT;
        if (d[2]) {
            const uint8_t *src=fx_param(p,d[2]-1);
            unsigned value=fx_u16(d+4);
            if (d[3]) {
                if (!value) return FX_FORMAT;
                for (unsigned n=0;n<16;++n)
                    if ((value & (1u<<n)) && !ui_grid(src,n)) return FX_FORMAT;
            } else if (!ui_grid(src,value)) return FX_FORMAT;
        }
        if (d[1]==1 && !ui_grid(c,max)) return FX_FORMAT;
    }
    return FX_OK;
}

static __attribute__((noinline)) const uint8_t *fx_ui_rule(const FxInstance *inst,unsigned field,unsigned kind)
{
    const uint8_t *u=fx_ui(inst->image);
    if (!u) return NULL;
    const uint8_t *d=u+ui_header(u)+2*inst->image[32]+UI_SECTION*ui_groups(u);
    for (unsigned i=0;i<u[1];++i,d+=UI_RULE)
        if (d[0]==field && d[1]==kind) return d;
    return NULL;
}

// Choice records stay immutable in the definition cache. Split only at display time.
static __attribute__((noinline,minsize)) const char *fx_label_part(const char *label,int alternate,char *out)
{
    unsigned n=0;
    while (label[n] && label[n]!='|') ++n;
    if (alternate && label[n]) return label+n+1;
    memcpy(out,label,n);
    out[n]=0;
    return out;
}

// The original sequence profiles use implicit fields. New modules bind
// service roles by parameter reference, including each individual step.
static __attribute__((noinline)) unsigned fx_seq_ref(const FxInstance *inst,unsigned role)
{
    const uint8_t *u=fx_ui(inst->image);
    if (u) return u[(role>=4 && (u[0]&128) ? 5 : 2)+role];
    if (!fx_pitsch(inst)) return 0;
    static const uint8_t legacy[]={PS_PATTERN+1,PS_RATE+1,PS_MOMENTARY+1,PS_MOM_RETRIG+1};
    return role<4 ? legacy[role] : PS_FIRST_STEP+1+role-4;
}

static unsigned fx_seq_capacity(const FxInstance *inst)
{
    const uint8_t *u=fx_ui(inst->image);
    return u && (u[0]&128) ? u[7] : fx_seq_ref(inst,0) ? 16 : 0;
}

static unsigned fx_seq_length_ref(const FxInstance *inst)
{
    const uint8_t *u=fx_ui(inst->image);
    return u && (u[0]&128) ? u[6] : 0;
}

static int fx_seq_playhead(const FxInstance *inst)
{
    const uint8_t *u=fx_ui(inst->image);
    return u && (u[0]&128) && u[8] ? (int)*(volatile uint8_t *)inst->state-1 : -1;
}

static __attribute__((noinline)) int fx_step_index(const FxInstance *inst,unsigned field)
{
    const uint8_t *u=fx_ui(inst->image);
    if (u) {
        unsigned end=ui_header(u), first=u[0]&128 ? 9 : 6;
        for (unsigned i=first;i<end;++i) if (u[i]==field+1) return i-first;
    } else if (fx_pitsch(inst) && field>=PS_FIRST_STEP && field<PS_COUNT)
        return field-PS_FIRST_STEP;
    return -1;
}

static int fx_signed_control(const FxInstance *inst,unsigned field)
{
    const uint8_t *u=fx_ui(inst->image);
    return u ? u[ui_header(u)+2*field+1]==3 : fx_pitsch(inst) && ps_signed(field);
}

static int fx_writable(const FxInstance *inst,unsigned field)
{
    const uint8_t *r=fx_ui_rule(inst,field,0);
    if (r && (!r[2] || !fx_meta_condition(inst,r[2],r[3],fx_u16(r+4)))) return 0;
    return !fx_seq_ref(inst,0) || fx_step_index(inst,field)<0 || fx_get(inst,fx_seq_ref(inst,0)-1)==4;
}

static FxControl fx_view_control(const FxInstance *inst,unsigned field)
{
    FxControl c=fx_control(inst->image,field);
    const uint8_t *r=fx_ui_rule(inst,field,1);
    if (r && fx_meta_condition(inst,r[2],r[3],fx_u16(r+4))) c.max=fx_u16(r+6);
    else if (!fx_ui(inst->image) && fx_pitsch(inst) && ps_static_gliss_only(inst,field)) c.max=1;
    return c;
}

static unsigned fx_display_value(const FxInstance *inst,unsigned field)
{
    int step=fx_step_index(inst,field);
    if (step>=0 && fx_seq_ref(inst,0)) {
        unsigned pattern=fx_get(inst,fx_seq_ref(inst,0)-1);
        const int8_t *bank=(const int8_t *)(fx_payload(inst->image)+fx_u16(inst->image+28));
        if (pattern<4) return 24+bank[16*pattern+step];
    }
    unsigned v=fx_get(inst,field);
    FxControl c=fx_view_control(inst,field);
    return v>c.max ? c.min : v;
}
