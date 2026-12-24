// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. DSP fields are 0..count-1, count is the scene action.
// Menu IDs are disjoint even for a full 255-field extended snapshot.
enum { FX_BACK=256, FX_ROWS=4 };
static unsigned fx_menu;
// Root plus 32 UI groups. At most 255 fields and one host action.
static uint8_t fx_top[33];
typedef struct {
    uint16_t items[256+32];
    unsigned count, cursor, setup, first, end;
    const uint8_t *groups;
} FxMenu;

// Track every detent, including turns queued between LCD frames.
// Only the root SETUP boundary splits a list into separate windows.
static void fx_window(FxMenu *v,unsigned cursor)
{
    unsigned base=cursor>=v->setup ? v->setup : 0;
    unsigned end=cursor<v->setup && v->setup<v->count ? v->setup : v->count;
    unsigned first=fx_top[fx_menu];
    if (first>cursor) first=cursor;
    if (first+FX_ROWS<=cursor) first=cursor+1-FX_ROWS;
    if (first+FX_ROWS>end) first=end-base>FX_ROWS ? end-FX_ROWS : base;
    if (first<base) first=base;
    v->first=fx_top[fx_menu]=first;
    v->end=end;
}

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
    // or reference contributes at most one entry (255 placements total).
    unsigned start=sizeof(v->items)/sizeof(v->items[0]);
    if (tree) for (unsigned k=0;k<total;++k)
        if (fields[2*k]>=UI_BEHAVIOR) --start;
    for (;;) {
        uint32_t seen=0;
        unsigned n=0, options=0;
        if (fx_menu) v->items[n++]=FX_BACK;
        const uint8_t *r=tree ? v->groups+UI_SECTION*ui_groups(u) : NULL;
        unsigned remaining=tree ? u[1] : 0;
        for (unsigned j=0;;) {
            unsigned k,g;
            if (remaining && r[1]==UI_REF && r[3]==j) {
                k=r[0]; g=r[2];
                r+=UI_RULE;
                --remaining;
            } else {
                if (j==total) break;
                k=fx_field_order(inst,j++);
                g=tree ? fields[2*k] : 0;
            }
            if (!seq_panel_visible(inst,k)) continue;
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
            // A mode change can hide the selected control. Stay in its
            // region, even if the previous top row has also disappeared.
            unsigned settings=tree && !fx_menu && fx_field<total && fields[2*fx_field]>=UI_BEHAVIOR;
            unsigned limit=settings || v->setup>n ? n : v->setup;
            v->cursor=fx_top[fx_menu];
            if (v->cursor>=limit) v->cursor=limit ? limit-1 : 0;
            if (settings && v->cursor<v->setup) v->cursor=v->setup;
            fx_field=v->items[v->cursor];
            page=FX_VIEW;
        }
        fx_window(v,v->cursor);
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
