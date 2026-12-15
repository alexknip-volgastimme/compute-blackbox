// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. DSP fields are 0..count-1, count is the scene action.
// Menu IDs are disjoint even for a full 255-field extended snapshot.
enum { FX_BACK=256, FX_ROWS=4 };
static unsigned fx_menu;
typedef struct {
    uint16_t items[256+32];
    unsigned count, cursor, setup;
    const uint8_t *groups;
} FxMenu;

static unsigned fx_parent(const FxMenu *v,unsigned id)
{
    return v->groups[UI_SECTION*(id-1)] & 31;
}
static int fx_inline(const FxMenu *v,unsigned id)
{
    return id && (v->groups[UI_SECTION*(id-1)] & 32);
}
static const char *fx_menu_name(const FxMenu *v,unsigned id)
{
    return (const char *)v->groups+UI_SECTION*(id-1)+1;
}

// Lift each visible field to its nearest child in this menu. An empty
// branch never contributes an entry. Parent links always decrease.
static __attribute__((noinline,minsize)) void fx_menu_build(FxMenu *v,const FxInstance *inst)
{
    unsigned total=inst->image[32];
    const uint8_t *u=fx_ui(inst->image);
    int tree=u && (u[0]&UI_TREE);
    if (!tree || fx_menu>ui_groups(u)) fx_menu=0;
    const uint8_t *fields=tree ? u+ui_header(u) : NULL;
    v->groups=tree ? fields+2*total : NULL;
    // A module update may turn the currently open menu into an inline group.
    if (fx_inline(v,fx_menu)) fx_menu=0;
    // Reserve the tail of the same buffer in display order. Each field
    // contributes at most one entry, even with 255 setup controls.
    unsigned start=sizeof(v->items)/sizeof(v->items[0]);
    if (tree) for (unsigned k=0;k<total;++k)
        if (fields[2*k]>=UI_BEHAVIOR) --start;
    for (;;) {
        uint32_t seen=0;
        unsigned n=0, options=0;
        if (fx_menu) v->items[n++]=FX_BACK;
        for (unsigned j=0;j<total;++j) {
            unsigned k=fx_field_order(inst,j);
            if (!seq_panel_visible(inst,k)) continue;
            unsigned g=tree ? fields[2*k] : 0;
            if (g>=UI_BEHAVIOR) {
                v->items[start+options++]=k;
                continue;
            }
            if (fx_inline(v,g)) g=0;
            if (g!=fx_menu) {
                while (g && fx_parent(v,g)!=fx_menu) g=fx_parent(v,g);
                if (!g || (seen & (1u<<(g-1)))) continue;
                seen|=1u<<(g-1);
                k=FX_BACK+g;
            }
            v->items[n++]=k;
        }
        if (fx_menu && n==1) {
            fx_field=FX_BACK+fx_menu;
            fx_menu=fx_parent(v,fx_menu);
            continue;
        }
        v->setup=tree && !fx_menu ? n : 256+32;
        if (!fx_menu) {
            v->items[n++]=total;
            for (unsigned j=0;j<options;++j) v->items[n++]=v->items[start+j];
        }
        v->count=n;
        v->cursor=0;
        while (v->cursor<n && v->items[v->cursor]!=fx_field) ++v->cursor;
        if (v->cursor==n) {
            v->cursor=0;
            fx_field=v->items[0];
            page=FX_VIEW;
        }
        if (fx_field>=total || !fx_writable(inst,fx_field)) page=FX_VIEW;
        return;
    }
}

static int fx_menu_press(FxInstance *inst)
{
    FxMenu v;
    unsigned previous=fx_field;
    fx_menu_build(&v,inst);
    if (previous!=fx_field) return 1;
    if (fx_field<FX_BACK) return 0;
    if (fx_field==FX_BACK) {
        fx_field=FX_BACK+fx_menu;
        fx_menu=fx_parent(&v,fx_menu);
    } else {
        fx_menu=fx_field-FX_BACK;
        fx_field=FX_BACK;
    }
    return 1;
}
