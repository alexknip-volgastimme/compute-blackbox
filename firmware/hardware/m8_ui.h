// SPDX-License-Identifier: GPL-3.0-only
// EttoreBox ui.h: draw_play_top, draw_tile, draw_info, draw_band, draw_row,
// draw_bar and the preset browser. Shared strips let HOME reuse the LCD image.
#include "ettore/ui_text.h"
#include "../core/version.h"
#include "wordmark.h"
#include "panel_palette.h"

enum { UI_CARD=0x2104, UI_TRACK=0x4208, UI_BYPASS=0x738e, UI_ROUTING=0xd69a, UI_DIM=0xad55 };
enum { SMALL, MEDIUM, NAME, DIGITS };
static const op_font *const faces[]={&FT_SM,&FT_MD,&FT_NM,&FT_XL};
enum { FLAT, WRAPPED, PATH_TILE, PATH_LANE, JUNCTION, DOWN_ARROW, FX_TITLE, PAN_BAR, PATH_NAME };
static int ui_unsaved;
typedef struct {
    char text[40];
    uint16_t fg,bg,bar_color;
    uint8_t width,font,shape,bar; // bar: pixel length + 1, zero disables
} UiCell;
enum { ROWS=6, COLS=4 };
typedef UiCell UiRow[COLS];
#if COMPUTE_BLE
// The render target is scratch. Reserve upper retained SRAM for exception frames.
static UiRow target[ROWS] __attribute__((section(".panel.scratch")));
#else
static UiRow target[ROWS] __attribute__((section(".noinit")));
#endif
static UiRow glass[ROWS] __attribute__((section(".noinit")));
enum { PATH_DROP=6, MARK_HEIGHT=4, MARK_GAP=2, PATH_SPLIT=141 };
static uint8_t row_y[]={24,74,108,PATH_SPLIT,174,213,240};
static uint8_t ui_screen, next_row, serial_first;

// Four register arguments on pi32v2. Constant cell geometry folds at the
// call site, instead of spilling four more arguments for every widget.
_Static_assert(ROWS<=8 && COLS<=4 && DIGITS<4 && PATH_NAME<=UINT8_MAX,"cell geometry");
static __attribute__((noinline,minsize)) void put_cell(unsigned layout,const char *s,uint16_t fg,uint16_t bg)
{
    UiCell *c=&target[layout&7][(layout>>3)&3];
    unsigned n=0;
    while (s[n] && n<sizeof c->text-1) { c->text[n]=s[n]; ++n; }
    c->text[n]=0;
    c->width=layout>>8; c->font=(layout>>5)&3; c->shape=layout>>16; c->fg=fg; c->bg=bg;
}

static inline __attribute__((always_inline)) void cell(unsigned row,unsigned col,unsigned w,const char *s,
                                                       unsigned face,uint16_t fg,uint16_t bg,unsigned shape)
{
    put_cell(row|(col<<3)|(face<<5)|(w<<8)|(shape<<16),s,fg,bg);
}

static __attribute__((noinline,minsize)) void put_line(unsigned layout,const char *s,uint16_t fg,uint16_t bg)
{
    memset(target[layout&7],0,sizeof(UiRow));
    put_cell(layout|(240u<<8),s,fg,bg);
}

static inline __attribute__((always_inline)) void line(unsigned row,const char *s,unsigned face,uint16_t fg,uint16_t bg)
{
    put_line(row|(face<<5),s,fg,bg);
}

// Keep the focus mark in the bottom gutter so the fill always shows the effect state.
static void paint_path(unsigned x,unsigned y,unsigned h,const UiCell *c)
{
    unsigned w=c->width;
    const op_font *font=ft_width(&FT_MD,c->text)<=w-8 ? &FT_MD : &FT_SM;
    unsigned bottom=y+h-MARK_GAP-MARK_HEIGHT;
    int single=c->shape==PATH_TILE && h>33 && !fx_live.parallel;
    unsigned top=single ? bottom-34 : c->shape==PATH_TILE && h>33 ? bottom-29 : y+2;
    unsigned first=0,end=font->h;
    if (single && *c->text) {
        first=font->h; end=0;
        for (const char *s=c->text;*s;++s) {
            const uint8_t *ink=font->metrics+3*ft_metric_id[ft_glyph(font,*s)]+1;
            if (ink[0]<first) first=ink[0];
            if (ink[1]>end) end=ink[1];
        }
    }
    unsigned height=end-first,ty=top+(bottom-top-height)/2;
    lcd_rect(x,y,w,top-y,BLK);
    lcd_rect(x,top,2,bottom-top,BLK);
    lcd_rect(x+w-2,top,2,bottom-top,BLK);
    lcd_rect(x+2,top,w-4,ty-top,c->bg);
    ft_box_rows(x+2,ty,w-4,c->text,font,c->fg,c->bg,1,first,end);
    lcd_rect(x+2,ty+height,w-4,bottom-ty-height,c->bg);
    lcd_rect(x,bottom,w,MARK_GAP+MARK_HEIGHT,BLK);
    if (c->shape==PATH_LANE) {
        lcd_rect(x,y+h/2-2,2,2,UI_DIM);
        lcd_rect(x+w-2,y+h/2-2,2,2,UI_DIM);
    }
    if (c->bar_color) lcd_rect(x+(w-36)/2,y+h-MARK_HEIGHT,36,MARK_HEIGHT,c->bar_color);
}
static __attribute__((noinline,minsize)) void paint_cell(unsigned x,unsigned y,unsigned h,const UiCell *c,const UiCell *old)
{
    if (c->shape==DOWN_ARROW) {
        lcd_rect(x,y,c->width,h,BLK);
        lcd_rect(x+14,y+6,4,13,c->fg);
        for (unsigned i=0;i<5;++i) lcd_rect(x+7+2*i,y+17+2*i,18-4*i,2,c->fg);
        return;
    }
    if (c->shape==JUNCTION) {
        unsigned w=c->width, cy=y+h/2-2, left=x==0;
        unsigned node=left ? x+11 : x+w-13;
        lcd_rect(x,y,w,h,BLK);
        lcd_rect(left ? node : x,cy,w-11,2,c->fg);
        lcd_rect(node,y==108 ? cy : y,2,y==108 ? y+h-cy : cy-y+2,c->fg);
        if (y==108) {
            lcd_rect(x,cy,w,2,c->fg);
            lcd_rect(node-4,cy-4,10,10,c->fg);
        }
        if (left) ft_box(x+22,cy-FT_SM.h/2,18,c->text,&FT_SM,c->fg,BLK,1);
        return;
    }
    if (c->shape==FX_TITLE || c->shape==PATH_NAME) {
        unsigned font=c->font, w=c->width;
        if (c->shape==PATH_NAME) {
            // Keep the focus underline separate from the detail strip.
            if (old->shape!=PATH_NAME || old->width!=w) {
                lcd_rect(x,y,w,5,BLK);
                lcd_rect(x,y+h-5,w,5,BLK);
            }
            y+=5;
            h-=10;
        }
        while (font>SMALL && ft_width(faces[font],c->text)>w-12) --font;
        const op_font *f=faces[font];
        unsigned top=f->h, end=0;
        for (const char *s=c->text;*s;++s) {
            const uint8_t *ink=f->metrics+3*ft_metric_id[ft_glyph(f,*s)]+1;
            if (ink[0]<top) top=ink[0];
            if (ink[1]>end) end=ink[1];
        }
        if (!end) {lcd_rect(x,y,w,h,c->bg); return;}
        unsigned height=end-top, pad=(h-height)/2;
        lcd_rect(x,y,w,pad,c->bg);
        lcd_rect(x,y+pad,6,height,c->bg);
        ft_box_rows(x+6,y+pad,w-12,c->text,f,c->fg,c->bg,0,top,end);
        lcd_rect(x+w-6,y+pad,6,height,c->bg);
        lcd_rect(x,y+pad+height,w,h-pad-height,c->bg);
        return;
    }
    if (c->shape>=PATH_TILE && c->shape<=PATH_LANE) {paint_path(x,y,h,c); return;}
    if (c->shape==WRAPPED) {
        unsigned w=c->width;
        char first[sizeof c->text];
        unsigned n=0, used=0;
        while (c->text[n] && used+ft_advance(&FT_SM,ft_glyph(&FT_SM,c->text[n]))<=w-12) {
            used+=ft_advance(&FT_SM,ft_glyph(&FT_SM,c->text[n]));
            first[n]=c->text[n]; ++n;
        }
        first[n]=0;
        lcd_rect(x,y,w,h,c->bg);
        ft_box(x+6,y+(h-2*FT_SM.h)/2,w-12,first,&FT_SM,c->fg,c->bg,0);
        ft_box(x+6,y+(h-2*FT_SM.h)/2+FT_SM.h,w-12,c->text+n,&FT_SM,c->fg,c->bg,0);
        return;
    }
    if (c->font==DIGITS) {
        unsigned pad=(h-FT_XL.h)/2;
        lcd_rect(x,y,c->width,pad,BLK);
        ft_box(x,y+pad,c->width,c->text,&FT_XL,c->fg,BLK,1);
        lcd_rect(x,y+pad+FT_XL.h,c->width,h-pad-FT_XL.h,BLK);
        return;
    }
    unsigned w=c->width, pad=w==60 ? 3 : 6;
    if (c->bar && old->bar && c->shape==FLAT && old->shape==FLAT && w==old->width &&
        c->fg==old->fg && c->bg==old->bg && c->font==old->font &&
        c->bar_color==old->bar_color && !memcmp(c->text,old->text,sizeof c->text)) {
        unsigned lo=c->bar<old->bar ? c->bar : old->bar;
        unsigned hi=c->bar>old->bar ? c->bar : old->bar;
        lcd_rect(x+pad+lo-1,y+h-5,hi-lo,3,c->bar>old->bar ? c->bar_color : UI_TRACK);
        return;
    }
    unsigned font=c->font;
    while (font>SMALL && ft_width(faces[font],c->text)>w-2*pad) --font;
    const op_font *f=faces[font];
    // DIGITS is centered across the full cell, outside the padded text box.
    int fresh=old->font==DIGITS || c->bg!=old->bg || c->shape!=old->shape || w!=old->width;
    unsigned room=w-2*pad, tw=ft_width(f,c->text);
    if (tw>room) tw=room;
    unsigned ty=y+(h-f->h)/2-(c->bar && h>=f->h+6u ? 3:0);
    if (fresh) {
        // ft_box writes an opaque rectangle. Clear only its four margins.
        if (!tw) lcd_rect(x,y,w,h,c->bg);
        else {
            lcd_rect(x,y,w,ty-y,c->bg);
            lcd_rect(x,ty,pad,f->h,c->bg);
            lcd_rect(x+pad+tw,ty,w-pad-tw,f->h,c->bg);
            lcd_rect(x,ty+f->h,w,y+h-ty-f->h,c->bg);
        }
    } else {
        // Erase just the preceding glyph box if the alignment/face changes.
        unsigned kind=old->font;
        while (kind>SMALL && ft_width(faces[kind],old->text)>room) --kind;
        unsigned ow=ft_width(faces[kind],old->text);
        if (ow>room) ow=room;
        unsigned oy=y+(h-faces[kind]->h)/2-(old->bar && h>=faces[kind]->h+6u ? 3:0);
        if (ow && (kind!=font || oy!=ty))
            lcd_rect(x+pad,oy,ow,faces[kind]->h,c->bg);
        else if (ow>tw) lcd_rect(x+pad+tw,ty,ow-tw,f->h,c->bg);
        if (old->bar && !c->bar) lcd_rect(x+pad,y+h-5,room,3,c->bg);
    }
    if (tw) ft_box(x+pad,ty,tw,c->text,f,c->fg,c->bg,0);
    if (c->bar) {
        lcd_rect(x+pad,y+h-5,room,3,UI_TRACK);
        unsigned start=0,end=c->bar-1;
        if (c->shape==PAN_BAR) {
            // Keep the centre visible even at C, within the normal track.
            unsigned mid=room/2;
            start=end<mid ? end : mid;
            if (end<mid) end=mid;
            else if (end==mid) { --start; ++end; }
        }
        if (end>start) lcd_rect(x+pad+start,y+h-5,end-start,3,c->bar_color);
    }
}

static __attribute__((noinline,minsize)) const char *module_title(const uint8_t *tag)
{
    static char name[21];
    unsigned n=0;
    while (n<sizeof name-1 && tag[n]) {name[n]=folded_name(tag[n]); ++n;}
    name[n]=0;
    return name;
}

static const char *slot_title(unsigned i)
{
    return fx_live.slot[i] ? module_title(fx_live.slot[i]->image+40) :
           llp_missing & (1u<<i) ? llp_unavailable(i) : "Empty slot";
}
static unsigned path_source(unsigned position)
{
    // Inverting the same insertion permutation used to publish the route
    // also previews shifted gaps, unresolved IDs and bypassed instances.
    if (page==CHAIN_VIEW && chain_level==CH_BOUNDARY && chain_cursor==CH_MERGE &&
        chain_choice>=fx_live.pre && chain_choice<=FX_SLOTS-(route_end(&fx_live)-route_mid(&fx_live)))
        return merge_position(position,chain_choice,route_mid(&fx_live),route_end(&fx_live)-route_mid(&fx_live));
    if (page!=CHAIN_VIEW || chain_level!=CH_DEST) return position;
    if (!fx_live.parallel) return moved_slot(position,chain_choice,chain_cursor);
    FxSetup preview=fx_live;
    unsigned to=chain_destination(&preview,chain_cursor,chain_choice);
    return to<FX_SLOTS ? moved_slot(position,to,chain_cursor) : position;
}

static uint16_t title_ink(uint16_t color)
{
    unsigned luma=2*((color>>11)&31)+3*((color>>5)&63)+(color&31);
    return luma>108 ? BLK : WHT;
}

static void path_colors(unsigned slot,uint16_t category,uint16_t *fg,uint16_t *bg)
{
    if (fx_live.enabled & (1u<<slot)) {
        *fg=title_ink(category);
        *bg=category;
    } else {
        *fg=WHT;
        *bg=UI_BYPASS;
    }
}

static uint16_t chain_color(void) {return preset_palette[preset_color(&llp_edit)];}

static void path_tile(unsigned column,unsigned position,int focused,int lane)
{
    unsigned source=path_source(position);
    const FxInstance *effect=fx_live.slot[source];
    const char *label=chain_present(source) ? "-" : "+ ADD";
    uint16_t bg=UI_CARD, fg=WHT;
    if (effect) {
        label=llfx_categories[effect->category].tag;
        path_colors(source,llfx_categories[effect->category].color,&fg,&bg);
    }
    unsigned row=lane ? 1+lane : 2+column/COLS, width=lane ? 69 : 60;
    column%=COLS;
    cell(row,column,width,label,MEDIUM,fg,bg,lane ? PATH_LANE : PATH_TILE);
    if (focused) target[row][column].bar_color=effect ? bg : UI_DIM;
}

// Render only occupied positions, plus a single add target. The two
// branch windows scroll independently when the focused item moves.
static void path_window(unsigned lo,unsigned hi,unsigned focus,unsigned lane,unsigned add)
{
    uint8_t visible[FX_SLOTS+1];
    unsigned n=0,at=0;
    int room=fx_live.parallel ? chain_room() : add<FX_SLOTS;
    for (unsigned i=lo;i<hi;++i) {
        if (!chain_present(path_source(i))) continue;
        if (i==focus) at=n;
        visible[n++]=i;
    }
    // When moving into a gap the destination now holds the preview.
    int adding=focus==add && (fx_live.parallel || chain_level!=CH_DEST);
    if (adding) at=n;
    if (!fx_live.parallel) {
        // Scroll in compact visual ranks. All edits, including a move
        // preview across physical holes, still address the original slots.
        unsigned count=n+room;
        if (at<serial_first) serial_first=at/COLS*COLS;
        if (at>=serial_first+2*COLS) serial_first=(at/COLS-1)*COLS;
        while (serial_first && serial_first+COLS>=count) serial_first-=COLS;
        if (n<COLS) {
            serial_first=0;
            for (unsigned j=0;j<n;++j) path_tile(j,visible[j],visible[j]==focus,0);
            unsigned fg=adding ? BLK:UI_DIM, bg=adding ? chain_color():UI_CARD;
            cell(2,n,60,"+",MEDIUM,fg,bg,PATH_TILE);
            // Explicit blanks erase a removed tile on incremental repaint.
            for (unsigned j=n+1;j<COLS;++j) cell(2,j,60,"",MEDIUM,BLK,BLK,PATH_TILE);
            return;
        }
        for (unsigned j=0;j<2*COLS;++j) {
            unsigned row=2+j/COLS,col=j%COLS,k=serial_first+j;
            if (k<n) path_tile(j,visible[k],visible[k]==focus,0);
            else {
                int plus=k==n && room, active=plus && adding;
                cell(row,col,60,plus ? "+" : "",MEDIUM,active ? BLK:UI_DIM,
                     active ? chain_color() : plus ? UI_CARD : BLK,PATH_TILE);
            }
        }
        return;
    }
    unsigned cols=lane ? 2 : 3;
    unsigned first=at ? at-1 : 0;
    if (focus==CH_MERGE || (focus!=add && first+cols>n))
        first=n>cols ? n-cols : 0;
    for (unsigned j=0;j<cols;++j) {
        unsigned col=j+(lane || (fx_live.parallel && lo!=0));
        if (first+j<n) {
            unsigned pos=visible[first+j];
            path_tile(col,pos,pos==focus,lane);
        } else {
            int active=add==focus && first+j==n;
            const char *label=lane && !n && !j ? (room ? "DRY +" : "DRY") : room ? "+" : "";
            if (!lane && first+j!=n) label="";
            cell(lane ? 1+lane : 2,col,lane ? 69 : 60,label,MEDIUM,
                 active ? BLK:UI_DIM,active ? chain_color():UI_CARD,lane ? PATH_LANE : PATH_TILE);
        }
    }
}

static __attribute__((noinline,minsize)) void signal_path(unsigned focus)
{
    if (!fx_live.parallel) {
        path_window(0,FX_SLOTS,focus,0,chain_gap(0,FX_SLOTS));
        return;
    }
    serial_first=0;
    FxSetup view=fx_live;
    if (chain_level==CH_DEST) focus=chain_destination(&view,chain_cursor,chain_choice);
    unsigned pre=view.pre, mid=route_mid(&view), end=route_end(&view);
    if (chain_level==CH_BOUNDARY) {
        if (chain_cursor==CH_SPLIT) pre=chain_choice;
        else {end=chain_choice+(end-mid); mid=chain_choice;}
    }
    if (focus==CH_TITLE || focus==CH_INPUT) focus=pre ? 0 : CH_SPLIT;
    if ((focus>=pre && focus<end) || focus==CH_SPLIT || focus==CH_MERGE ||
        focus==CH_INSERT+1 || focus==CH_INSERT+2) {
        for (unsigned lane=1;lane<=2;++lane) {
            cell(1+lane,0,51,lane==1 ? "A":"B",SMALL,focus==CH_SPLIT ? UI_ROUTING:UI_DIM,BLK,JUNCTION);
            path_window(lane==1 ? pre : mid,lane==1 ? mid : end,focus,lane,CH_INSERT+lane);
            cell(1+lane,3,51,"",SMALL,focus==CH_MERGE ? UI_ROUTING:UI_DIM,BLK,JUNCTION);
        }
    } else {
        int before=focus==CH_INSERT || focus<pre;
        path_window(before ? 0 : end,before ? pre : FX_SLOTS,focus,0,CH_INSERT+(before ? 0 : 3));
        cell(2,before ? 3 : 0,60,before ? "SPL":"MRG",SMALL,UI_ROUTING,BLK,FLAT);
    }
}

static __attribute__((noinline,minsize)) void preset_top(unsigned index,const char *name)
{
    char num[]="--";
    int selected=chain_cursor==CH_TITLE;
    uint16_t color=chain_color(), background=BLK;
    if (selected) {
        // Blend 1/16 of the preset color into RGB565 0x1082, rounding each channel.
        unsigned red=((color>>11)+15*2+8)>>4;
        unsigned green=(((color>>5)&63)+15*4+8)>>4;
        unsigned blue=((color&31)+15*2+8)>>4;
        background=(red<<11)|(green<<5)|blue;
    }
    slot_number(num,index);
    cell(0,0,82,num,index<LLP_SLOTS?DIGITS:NAME,color,BLK,FLAT);
    cell(0,1,10,"",SMALL,BLK,selected ? color:BLK,FLAT);
    cell(0,2,148,name,NAME,WHT,background,ft_width(&FT_SM,name)>136 ? WRAPPED : FX_TITLE);
}

// EttoreBox draw_live: two columns, fixed tile geometry and a cache per tile.
// Each foreground pass paints at most one region. Text bands are opaque so
// a scene never flashes its background first and its label a second time.
enum { LIVE_SCREEN=7, LIVE_TOP=74, LIVE_TILE_W=120, LIVE_TILE_H=69 };

static __attribute__((noinline,minsize)) void live_header(int index,const char *name,uint16_t ink)
{
    char num[]="--";
    slot_number(num,index);
    lcd_rect(0,24,88,2,BLK);
    const op_font *number_font=index>=0 ? &FT_XL : &FT_NM;
    ft_box(0,26,88,num,number_font,ink,BLK,1);
    unsigned end=26+number_font->h;
    lcd_rect(0,end,88,LIVE_TOP-end,BLK);

    unsigned x=88,w=240-x;
    const op_font *f=&FT_NM;
    char first[17],second[17];
    unsigned used=0,cut=0;
    if (ft_width(f,name)>w) f=&FT_MD;
    for (;;) {
        used=cut=0;
        while (name[cut] && used+ft_advance(f,ft_glyph(f,name[cut]))<=w)
            used+=ft_advance(f,ft_glyph(f,name[cut++]));
        if (ft_width(f,name+cut)<=w || f==&FT_SM) break;
        f=&FT_SM;
    }
    memcpy(first,name,cut); first[cut]=0;
    unsigned n=0;
    while (name[cut]) second[n++]=name[cut++];
    second[n]=0;
    unsigned h=second[0] ? 2*f->h : f->h;
    unsigned y=24+(LIVE_TOP-24-h)/2;
    lcd_rect(x,24,w,y-24,BLK);
    ft_box(x,y,w,first,f,WHT,BLK,0);
    if (second[0]) ft_box(x,y+f->h,w,second,f,WHT,BLK,0);
    lcd_rect(x,y+h,w,LIVE_TOP-y-h,BLK);
}

static void xl_row(const char *text,unsigned y,unsigned scale,uint16_t fg)
{
    while (*text) {
        unsigned glyph=ft_glyph(&FT_XL,*text++);
        unsigned width=ft_advance(&FT_XL,glyph);
        unsigned row=y/scale;
        unsigned pattern=row<FT_XL.h ? ft_pattern(&FT_XL,glyph,row) : 0;
        uint32_t bits=FT_XL.pixels[pattern];
        for (unsigned x=0;x<width;++x) {
            if (x==32) bits=FT_XL_high[pattern];
            uint16_t color=bits&1 ? fg : BLK;
            bits>>=1;
            lcd_px(color);
            if (scale>=2) lcd_px(color);
            if (scale==3) lcd_px(color);
        }
    }
}

// XL ink occupies rows 6..38. Paint opaque strips of twelve source
// rows (8640 pixels per pass), including both margins and the gap.
static void live_digits(int index,unsigned strip,uint16_t ink)
{
    char num[]="--";
    if (index>=0) {
        num[0]='0'+(index+1)/10;
        num[1]='0'+(index+1)%10;
    }
    unsigned width=3*ft_width(&FT_XL,num),pad=(240-width)/2;
    lcd_win(0,56+36*strip,240,36);
    for (unsigned y=0;y<36;++y) {
        for (unsigned x=0;x<pad;++x) lcd_px(BLK);
        xl_row(num,15+36*strip+y,3,ink);
        for (unsigned x=pad+width;x<240;++x) lcd_px(BLK);
    }
    lcd_end();
}

static void scene_letter(unsigned x,unsigned y,unsigned w,unsigned scene,uint16_t ink,uint16_t bg)
{
    const op_font *f=&FT_MD;
    int glyph=ft_glyph(f,'A'+scene);
    unsigned advance=ft_advance(f,glyph),pad=(w-2*advance)/2;
    // A..D occupy source rows 9..18. Center their ink in the compact tiles.
    unsigned first=live_numbers ? 5 : 3;
    lcd_win(x,y,w,36);
    for (unsigned r=0;r<36;++r) {
        uint32_t bits=f->pixels[ft_pattern(f,glyph,first+r/2)];
        for (unsigned col=0;col<w;++col) {
            if (col<pad || col>=pad+2*advance) lcd_px(bg);
            else {
                lcd_px((bits>>((col-pad)/2))&1u ? ink : bg);
            }
        }
    }
    lcd_end();
}

static __attribute__((noinline,minsize)) void live_tile(unsigned i,uint16_t color,int active)
{
    unsigned x=(i%2)*LIVE_TILE_W,y=LIVE_TOP+(i/2)*LIVE_TILE_H;
    unsigned edge=active?3:1, margin=2, inset=margin+edge;
    uint16_t bg=active ? color : 0x1082;
    unsigned luma=2*((bg>>11)&31)+3*((bg>>5)&63)+(bg&31);
    uint16_t fg=active ? (luma>112 ? BLK : WHT) : 0x8410;
    uint16_t border=active ? WHT : UI_CARD;
    unsigned w=LIVE_TILE_W,h=LIVE_TILE_H;
    if (live_numbers) {
        w=60; h=48; x=i*w; y=164;
    }
    lcd_rect(x,y,w,margin,BLK); lcd_rect(x,y+h-margin,w,margin,BLK);
    lcd_rect(x,y+margin,margin,h-2*margin,BLK); lcd_rect(x+w-margin,y+margin,margin,h-2*margin,BLK);
    lcd_rect(x+margin,y+margin,w-2*margin,edge,border);
    lcd_rect(x+margin,y+h-inset,w-2*margin,edge,border);
    lcd_rect(x+margin,y+inset,edge,h-2*inset,border);
    lcd_rect(x+w-inset,y+inset,edge,h-2*inset,border);
    x+=inset; y+=inset; w-=2*inset; h-=2*inset;
    unsigned pad=(h-36)/2;
    lcd_rect(x,y,w,pad,bg);
    scene_letter(x,y+pad,w,i,fg,bg);
    lcd_rect(x,y+pad+36,w,h-pad-36,bg);
}

static const char *dma_fault_hint(void)
{
#if COMPUTE_BLE
    static const char *const labels[AF_COUNT]={"DMA: late RX","DMA: late TX","DMA: repeat RX","DMA: repeat TX",
        "DMA: unpaired RX/TX","DMA: pair expired","DMA: buffer bounds","DMA: active bank",
        "DMA: slice rejected","DMA: TX reclaimed","DMA: service late","DMA: IRQ late"};
    unsigned code=audio_faults.last_cause;
    if (code && code<=AF_COUNT) return labels[code-1];
#endif
    return "DMA faults: see CPU";
}

static __attribute__((noinline,minsize)) void live_view(unsigned faults)
{
    static int preset;
    static unsigned header_color;
    static char previous[17];
    static unsigned valid, state[4];
    static const char *last_hint;
    static unsigned last_receipt;
    static unsigned numbers, strip;
    if (ui_screen!=LIVE_SCREEN || numbers!=live_numbers) valid=0;
    numbers=live_numbers;
    ui_screen=LIVE_SCREEN;
    panel_dirty=back_paint_pending=0;
    char name[17];
    int index=llp_active;
    uint16_t ink;
    if (live_target) {
        index=live_target-1;
        const LlpGroup *group=&llp_groups[index/LLP_PER_GROUP];
        memcpy(name,group->name[index%LLP_PER_GROUP],sizeof name);
        ink=preset_palette[group->color[index%LLP_PER_GROUP]];
        ink=(ink&0xf7de)>>1; // dim RGB565 until the new sound is active
    } else {
        preset_name(&llp_edit,name);
        ink=preset_palette[preset_color(&llp_edit)];
    }
    int changed=!(valid&16) || index!=preset || header_color!=ink;
    if (changed) strip=0;
    if (changed || memcmp(name,previous,sizeof name)) {
        header_color=ink;
        memcpy(previous,name,sizeof previous); preset=index; valid|=16;
        const char *title=*name ? name : preset==LLP_TEMP ? "Unsaved" : preset>=0 ? "Untitled" : "Live chain";
        if (!numbers) live_header(preset,title,ink);
        else {
            const op_font *f=&FT_NM;
            if (ft_width(f,title)>240) f=&FT_MD;
            if (ft_width(f,title)>240) f=&FT_SM;
            unsigned y=24+(32-f->h)/2;
            lcd_rect(0,24,240,y-24,BLK);
            ft_box(0,y,240,title,f,WHT,BLK,1);
            lcd_rect(0,y+f->h,240,56-y-f->h,BLK);
        }
        return;
    }
    if (numbers && strip<3) {
        live_digits(index,strip++,ink);
        return;
    }
    for (unsigned i=0;i<4;++i) {
        int active=llp_has_working() && llp_edit.scene==i;
        unsigned key=active ? 0x10000u | llp_edit.scene_color[i] : 0;
        if ((valid&(1u<<i)) && state[i]==key) continue;
        live_tile(i,llp_edit.scene_color[i],active);
        valid|=1u<<i; state[i]=key;
        return;
    }
    const char *receipt=playing_receipt();
    if (live_target) receipt=0;
    const char *hint=adaptive_warning ? adaptive_reason : faults ? dma_fault_hint() : receipt ? receipt : live_preset_feet() ? "PRESET" : "SCENE";
    if (!(valid&32) || hint!=last_hint || (hint==preset_receipt && last_receipt!=preset_epoch)) {
        unsigned y=LIVE_TOP+2*LIVE_TILE_H;
        ft_box(0,y,240,hint,&FT_SM,(adaptive_warning || faults)?YEL:UI_DIM,BLK,1);
        if (!adaptive_warning && !faults && !receipt) {
            for (unsigned i=0;i<8;++i) {
                unsigned top=y+FT_SM.h/2-i;
                lcd_rect(77+i,top,1,1+2*i,UI_DIM);
                lcd_rect(162-i,top,1,1+2*i,UI_DIM);
            }
        }
        lcd_rect(0,y+FT_SM.h,240,240-y-FT_SM.h,BLK);
        last_hint=hint; last_receipt=preset_epoch; valid|=32;
    }
}

static __attribute__((noinline,minsize)) void library_rows(unsigned choice)
{
    unsigned next=add_step(choice,1);
    for (int step=-1;step<=1;++step) {
        unsigned at=step<0 ? add_step(choice,-1) : step>0 ? next : choice;
        if (step && (at==choice || (step<0 && at==next))) continue;
        const StoreEntry *entry=picking_category ? NULL : &library.entries[panel_index.modules[at]];
        unsigned category=entry ? add_category : at;
        if (category==LLFX_CAT_COUNT) {
            line(3+step,"SPLIT",step?MEDIUM:NAME,step?UI_DIM:BLK,step?BLK:UI_ROUTING);
            continue;
        }
        const char *label=entry ? module_title(STORE_NAME(entry)) : llfx_categories[category].name;
        line(3+step,label,step?MEDIUM:NAME,step?UI_DIM:BLK,
             step?BLK:llfx_categories[category].color);
    }
}

static uint16_t shortcut_color(unsigned key)
{
    static const uint8_t accents[]={LLFX_CAT_DRV,LLFX_CAT_AMP,LLFX_CAT_MOD,LLFX_CAT_DLY,LLFX_CAT_REV,LLFX_CAT_CAB};
    return llfx_categories[accents[key]].color;
}

static const char split_modes[][8]={"STEREO","SUM","L/R","STEREO"};

static __attribute__((noinline,minsize)) void chain_view(unsigned faults)
{
    unsigned slot=chain_level==CH_DEST ? chain_choice : chain_cursor;
    unsigned source=slot<FX_SLOTS ? path_source(slot) : FX_SLOTS;
    int moving=chain_level==CH_DEST;
    int loaded=source<FX_SLOTS && fx_live.slot[source];
    char name[17];
    preset_name(&llp_edit,name);
    if (moving) line(0,"MOVE FX",NAME,WHT,BLK);
    else preset_top(llp_active,*name ? name : llp_has_working() ? "Untitled":"Live chain");
    char desc[32]="";
    static const char *const parts[]={"PRE","A","B","POST"};
    if (chain_level==CH_BOUNDARY) {
        unsigned edge=chain_choice;
        if (chain_cursor==CH_MERGE) edge+=route_end(&fx_live)-route_mid(&fx_live);
        memcpy(desc,"After ",6);
        if (edge) slot_number(desc+6,edge);
        else memcpy(desc+6,"IN",3);
    } else if (slot>=CH_INSERT && slot<CH_ITEMS) {
        memcpy(desc,"Add to ",7);
        const char *part=parts[slot-CH_INSERT];
        for (unsigned i=0;(desc[7+i]=part[i]);++i) {}
    } else if (slot==CH_MERGE || slot==CH_SPLIT) {
        memcpy(desc,split_modes[fx_live.mode],8);
    }
    if (slot<FX_SLOTS) {
        char *end=desc;
        if (moving) {
            end=slot_number(end,chain_cursor+1);
            memcpy(end," > ",3); end+=3;
        }
        end=slot_number(end,slot+1);
        if (!moving) {
            const char *limit="/16";
            while (*limit) *end++=*limit++;
        }
        const char *state=loaded ? (fx_live.enabled&(1u<<source) ? " ON":" BYP") : "";
        while ((*end++=*state++)) {}
    }
    if (slot==CH_TITLE) memcpy(desc,fx_live.parallel?"Parallel":"Serial",fx_live.parallel?9:7);
    if (slot==CH_INPUT) memcpy(desc,gate.enabled?"Gate ON":"Gate OFF",gate.enabled?8:9);
    cell(1,0,47,fx_live.parallel && slot<FX_SLOTS ? parts[route_part(slot)] : "IN >",SMALL,
         slot==CH_INPUT ? BLK:UI_DIM,slot==CH_INPUT ? chain_color():BLK,FLAT);
    uint16_t accent=slot==CH_SPLIT || slot==CH_MERGE ? UI_ROUTING : chain_color();
    cell(1,1,139,desc,MEDIUM,accent,BLK,FLAT);
    cell(1,2,54,"> OUT",SMALL,UI_DIM,BLK,FLAT);
    if (chain_level==CH_LIBRARY && add_candidate(chain_choice)) {
        line(0,picking_category ? "Category" : "Add effect",NAME,WHT,BLK);
        library_rows(chain_choice);
        line(5,picking_category ? "Push: open  HOME back" : "Push: add   HOME back",SMALL,UI_DIM,BLK);
        return;
    }
    signal_path(slot);
    const char *label=chain_action_label();
    uint16_t fg=BLK,bg=accent;
    if ((chain_level==CH_BLOCKS || chain_level==CH_DEST) && slot<FX_SLOTS) label=chain_present(source)?slot_title(source):"+ ADD FX";
    if (loaded && (chain_level==CH_BLOCKS || moving))
        path_colors(source,llfx_categories[fx_live.slot[source]->category].color,&fg,&bg);
    int missing=source<FX_SLOTS && !loaded && chain_present(source) && chain_level==CH_BLOCKS;
    if (slot==CH_TITLE && chain_level==CH_BLOCKS) {label=""; bg=BLK;}
    line(4,label,NAME,missing?WHT:fg,missing?UI_CARD:bg);
    target[4][0].shape=PATH_NAME;
    const char *receipt=playing_receipt();
    if (adaptive_warning || faults) line(5,adaptive_warning ? adaptive_reason : dma_fault_hint(),SMALL,YEL,BLK);
    else line(5,chain_message ? chain_message : missing ? "Install LLFX, reload preset" : receipt && chain_level==CH_BLOCKS ? receipt : slot==CH_TITLE ? "PARA presets   HOME live" :
        chain_level==CH_BOUNDARY ? "Push: apply   HOME back" :
        chain_level==CH_BLOCKS && slot==CH_MERGE ? "Tap: mix  Hold: menu" :
        chain_level==CH_BLOCKS && slot==CH_SPLIT ? "Tap: mode  Hold: menu" : moving ? "Push: move   HOME back" : loaded && chain_level==CH_BLOCKS ? "Tap: bypass  Hold: menu" : "PARA select   HOME back",SMALL,UI_DIM,BLK);
}

static __attribute__((noinline,minsize)) void direct_view(void)
{
    int picker=direct_level==DIRECT_ADD || direct_level==DIRECT_REPLACE;
    const char *heading=direct_level==DIRECT_EMPTY ? "EMPTY" :
                        direct_level==DIRECT_MISSING ? "Missing LLFX" :
                        picker ? (direct_level==DIRECT_ADD ? (picking_category ? "Category" : "Add effect"):"REPLACE FX") : "Manage FX";
    line(0,heading,NAME,WHT,BLK);
    const char *origin=direct_level==DIRECT_EMPTY || direct_level==DIRECT_ADD ? button_names[direct_key] : slot_title(direct_slot);
    if (direct_level==DIRECT_EMPTY || direct_level==DIRECT_ADD) {
        char label[9]="Slot ";
        number(label+5,direct_slot+1);
        cell(1,0,96,origin,MEDIUM,UI_DIM,BLK,FLAT);
        cell(1,1,144,label,MEDIUM,WHT,BLK,FLAT);
    } else {
        char id[8]="FX "; slot_number(id+3,direct_slot+1);
        cell(1,0,64,id,SMALL,YEL,BLK,FLAT);
        cell(1,1,176,origin,MEDIUM,WHT,BLK,FLAT);
    }
    if (direct_level==DIRECT_MICRO_NAME) {
        line(2,"SAVE AS",MEDIUM,YEL,BLK);
        char name[17]; memcpy(name,name_draft,16); name[16]=0;
        if (!name[name_at]) {name[name_at]='#'; name[name_at+1]=0;}
        line(3,name,NAME,WHT,UI_CARD);
    } else if (direct_level==DIRECT_MICRO) {
        for (int delta=-1;delta<=1;++delta) {
            int at=(int)direct_choice+delta;
            if (at<0 || (unsigned)at>micro_count) continue;
            const char *label="SAVE AS";
            if ((unsigned)at<micro_count && micro_panel_current() && direct_revision==library.revision) {
                unsigned id=panel_index.micro[at];
                const uint8_t *b=micro_factory(micro_target->image);
                label=id>=MICRO_USER ? (micro_cached && id-MICRO_USER<micro_bank.count ? micro_bank.rows[id-MICRO_USER].name : "--") : (const char *)b+8+id*(16+b[6]);
            }
            line(3+delta,label,MEDIUM,delta?WHT:BLK,delta?BLK:YEL);
        }
    } else if (direct_level==DIRECT_MANAGE) {
        static const char *const actions[MANAGE_COUNT]={
            [MANAGE_REPLACE]="REPLACE FX", [MANAGE_REMOVE]="REMOVE FX", [MANAGE_PRESET]="PRESET", [MANAGE_BACK]="BACK"
        };
        for (unsigned i=0;i<MANAGE_COUNT;++i)
            line(2+i,actions[i],MEDIUM,i==direct_action?BLK:WHT,i==direct_action?YEL:UI_CARD);
    } else if (picker && add_candidate(direct_choice)) {
        library_rows(direct_choice);
    } else {
        const char *label=picker ? "Library empty" :
                          direct_level==DIRECT_EMPTY ? "+ ADD LLFX" : "Manage FX";
        uint16_t bg=direct_level==DIRECT_EMPTY ? shortcut_color(direct_key) : YEL;
        line(3,label,NAME,BLK,bg);
    }
    if (direct_message || direct_level!=DIRECT_MANAGE) line(5,direct_message ? direct_message : picker && !add_candidate(direct_choice) ? "Install LLFX in editor" : direct_level==DIRECT_MISSING ? "Install in editor / manage" : "PARA select   HOME back",SMALL,UI_DIM,BLK);
}

// Keep the full choice on the wire for cached editor definitions.
// Only the panel resolves an SDK milliseconds and division pair here.
static __attribute__((noinline,minsize)) const char *fx_panel_choice(
    const FxInstance *inst, unsigned field, unsigned value, char *out)
{
    const char *label=fx_choice(inst->image,field,value);
    if (!label) return NULL;
    const uint8_t *alt=fx_ui_rule(inst,field,UI_ALT);
    if (alt) return fx_label_part(label,fx_get(inst,alt[2]-1),out);
    if (!inst->sync_field) return label;
    unsigned n=0;
    while ((label[n]>='0' && label[n]<='9') || label[n]=='.') ++n;
    if (!n) return label;
    const char *note=label+n;
    if (note[0]==' ' && note[1]=='1' && note[2]=='/') ++note;
    else if (n<=3 && !memcmp(note,"ms GRID/",8)) note+=3;
    else return label;
    if (fx_get(inst,inst->sync_field-1)) return note;
    char *p=out;
    if (*label=='.') *p++='0';
    memcpy(p,label,n);
    memcpy(p+n," ms",4);
    return out;
}

static __attribute__((noinline,minsize)) void control_text(char *val,const FxInstance *inst,unsigned field,unsigned value,unsigned unit)
{
    if (!fx_signed_control(inst,field)) { panel_control_text(val,value,unit); return; }
    if (value!=24) *val++=value<24 ? '-' : '+';
    number(val,value<24 ? 24-value : value-24);
}

#include "sequence_view.h"

static unsigned bar_length(unsigned width,unsigned v,FxControl range)
{
    return 1+(range.max>range.min ? width*(v-range.min)/(range.max-range.min) : 0);
}

static const char *parameter_name(FxInstance *inst,unsigned k)
{
    return inst->image[33]==7 && k==2 ? "Volume" : (const char *)fx_param(inst->image,k);
}

static __attribute__((noinline,minsize)) void parameter_row(unsigned row,const char *name,const char *value,
                                                           unsigned bar,uint16_t color,int sel,unsigned shape)
{
    uint16_t bg=sel ? UI_CARD : BLK;
    int editing=sel && (page==FX_EDIT || page==EDIT_VALUE);
    cell(row,0,122,name,MEDIUM,sel?color:WHT,bg,shape);
    target[row][0].bar=bar;
    target[row][0].bar_color=editing ? YEL : color;
    cell(row,1,118,value,NAME,editing ? YEL : WHT,bg,FLAT);
}

static __attribute__((noinline,minsize)) void parameter_edit(const char *name,const char *value,
                                                            unsigned bar,unsigned shape,int foot)
{
    line(2,name,MEDIUM,WHT,UI_CARD);
    uint16_t color=page==CHAIN_VIEW ? UI_ROUTING : YEL;
    cell(3,0,240,value,NAME,color,UI_CARD,shape);
    if (bar) {
        target[3][0].bar=bar;
        target[3][0].bar_color=color;
    }
    line(4,foot ? "MOD + PARA: LEARN" : "All scenes",MEDIUM,UI_DIM,BLK);
    line(5,"Turn: value   Push: done",SMALL,UI_DIM,BLK);
}

static __attribute__((noinline,minsize)) void route_view(void)
{
    int split=chain_cursor==CH_SPLIT;
    cell(0,0,240,split ? "SPLIT" : "MERGE",NAME,BLK,UI_ROUTING,FX_TITLE);
    line(1,"HOME: back",SMALL,UI_DIM,BLK);
    if (split) {
        parameter_edit("MODE",split_modes[fx_live.mode],0,FLAT,0);
        return;
    }
    static const char names[][6]={"VOL A","PAN A","VOL B","PAN B"};
    unsigned b=route_balance(&fx_live);
    const uint8_t *mix=fx_live.mode ? fx_live.mix : (const uint8_t[]){100-b,100,b,100};
    for (unsigned j=0;j<4;++j) {
        if (chain_level==CH_GAIN && j!=chain_choice) continue;
        char value[8]="";
        unsigned v=mix[j],shape=(j&1) ? PAN_BAR : FLAT;
        if (shape==FLAT) number(value,v);
        else if (v==100) value[0]='C';
        else {value[0]=v<100 ? 'L' : 'R'; number(value+1,v<100 ? 100-v : v-100);}
        unsigned width=chain_level==CH_GAIN ? 228 : 110;
        unsigned bar=1+(width*v+100)/200;
        if (chain_level==CH_GAIN) parameter_edit(names[j],value,bar,shape,0);
        else parameter_row(2+j,names[j],value,bar,UI_ROUTING,j==chain_choice,shape);
    }
}

static __attribute__((noinline,minsize)) void edit_view(void)
{
    FxInstance *inst=fx_live.slot[fx_selected];
    unsigned total=inst->image[32];
    FxMenu view;
    fx_menu_build(&view,inst);
    unsigned setup=view.cursor>=view.setup;
    char val[18],scene[]="SCENE A";
    scene[6]+=llp_edit.scene;
    uint16_t color=llfx_categories[inst->category].color;
    int on=!!(fx_live.enabled & (1u<<fx_selected));
    uint16_t title_fg,title_bg;
    path_colors(fx_selected,color,&title_fg,&title_bg);
    const char *name=slot_title(fx_selected);
    cell(0,0,240,name,NAME,title_fg,title_bg,FX_TITLE);
    if (panel_fx_notice && fm1_ticks()-panel_notice_at>1800000u*FM1_TICKS_PER_US) panel_fx_notice=NULL;
    const char *notice=llp_learning ? (page==FX_EDIT ? "Move MIDI CC" : "Move CC: bypass") : panel_fx_notice;
    if (notice) line(1,notice,SMALL,YEL,BLK);
    else {
        const char *label=setup ? "SETUP" : fx_menu ? fx_menu_name(&view,fx_menu) : llfx_categories[inst->category].name;
        cell(1,0,132,label,SMALL,color,BLK,FLAT);
        memcpy(val,"Slot ",5); number(val+5,fx_selected+1);
        cell(1,1,62,val,SMALL,UI_DIM,BLK,FLAT);
        cell(1,2,46,on ? "ON":"BYP",SMALL,WHT,BLK,FLAT);
    }
    if (page==FX_EDIT && fx_field<total) {
        FxControl range=fx_view_control(inst,fx_field);
        unsigned v=fx_display_value(inst,fx_field);
        const char *choice=fx_panel_choice(inst,fx_field,v,val);
        if (llp_learning==LEARN_FOOT && fx_selected==llp_learn_slot && fx_field==llp_learn_control) choice="LEARN";
        if (!choice) control_text(val,inst,fx_field,v,range.unit);
        parameter_edit(parameter_name(inst,fx_field),choice?choice:val,
                       choice ? 0 : bar_length(228,v,range),FLAT,inst->foot_cc==fx_field+1);
        return;
    }
    for (unsigned i=0;i<FX_ROWS && view.first+i<view.end;++i) {
        unsigned k=view.items[view.first+i];
        if (k>=FX_BACK || (k<total && fx_step_index(inst,k)==0)) {
            const char *label=k==FX_BACK ? "< BACK" : k>FX_BACK ? fx_menu_name(&view,k-FX_BACK) : fx_graph_title(inst);
            uint16_t fg=k==fx_field ? color : WHT, bg=k==fx_field ? UI_CARD : BLK;
            cell(2+i,0,210,label ? label : "SEQUENCER",MEDIUM,fg,bg,FLAT);
            cell(2+i,1,30,k==FX_BACK ? "" : ">",MEDIUM,fg,bg,FLAT);
            continue;
        }
        if (k==total) {
            uint16_t bg=k==fx_field ? UI_CARD : BLK;
            cell(2+i,0,122,scene,MEDIUM,k==fx_field?color:WHT,bg,FLAT);
            cell(2+i,1,118,on?"ON":"BYP",NAME,WHT,bg,FLAT);
            continue;
        }
        unsigned v=fx_display_value(inst,k);
        FxControl range=fx_view_control(inst,k);
        const char *choice=fx_panel_choice(inst,k,v,val);
        if (!choice) control_text(val,inst,k,v,range.unit);
        parameter_row(2+i,parameter_name(inst,k),choice?choice:val,bar_length(110,v,range),
                      color,k==fx_field,FLAT);
    }

}

static __attribute__((noinline,minsize)) void presets_view(void)
{
    char buf[40];
    cell(0,0,169,llp_editing && llp_field==LLP_SAVE_AS ? "SAVE AS" : page==LIVE_BANK ? "LIVE BANK" : llp_editing && llp_field==LLP_LOAD ? "LOAD PRESET" : "PRESETS",NAME,BLK,YEL,FLAT);
    int save_as=llp_field==LLP_SAVE_AS && llp_editing;
    char *end=slot_number(buf,save_as ? llp_value : (unsigned)llp_active);
    if (ui_unsaved && llp_active>=0 && !save_as) { *end++='*'; *end=0; }
    cell(0,1,71,buf,NAME,BLK,YEL,FLAT);
    int bank=llp_editing && (llp_field==LLP_LOAD || (llp_field==LLP_SAVE_AS && llp_editing==AS_SLOT));
    if (llp_editing) {
        if (bank) {
            char from[10]="Play ";
            if (llp_field==LLP_SAVE_AS) memcpy(from,"From",4);
            slot_number(from+5,llp_active);
            cell(1,0,84,from,SMALL,YEL,BLK,FLAT);
            preset_name(&llp_edit,buf);
            cell(1,1,156,*buf?buf:"Untitled",MEDIUM,WHT,BLK,FLAT);
        } else if (name_is_open()) {
            cell(1,0,154,"Name preset",MEDIUM,YEL,BLK,FLAT);
            memcpy(number(buf,name_at+1),"/16",4);
            cell(1,1,86,buf,MEDIUM,WHT,BLK,FLAT);
        } else if (save_as && llp_editing==AS_OPTIONS) {
            line(1,*name_draft ? name_draft : "Untitled",MEDIUM,preset_palette[draft_color],BLK);
            for (unsigned i=0;i<3;++i)
                line(i+2,i ? llp_labels[LLP_NAME+i-1] : "SAVE COPY",MEDIUM,
                     i==copy_action ? BLK:WHT,i==copy_action ? YEL:BLK);
            line(5,llp_message ? llp_message : "PARA select   HOME back",SMALL,UI_DIM,BLK);
            return;
        } else if (save_as) line(1,"Copy color",MEDIUM,WHT,BLK);
        else line(1,llp_labels[llp_field],MEDIUM,YEL,BLK);
    }
    else {
        preset_name(&llp_edit,buf);
        cell(1,0,164,*buf ? buf : llp_has_working() ? "Untitled" : "Live chain",MEDIUM,WHT,BLK,FLAT);
        memcpy(buf,"Scene A",8); buf[6]+=llp_edit.scene;
        cell(1,1,76,buf,SMALL,YEL,BLK,FLAT);
    }
    if (!llp_editing) {
        if (llp_message) line(1,llp_message,MEDIUM,YEL,BLK);
        unsigned selected=preset_row();
        unsigned first=selected ? selected-1 : 0;
        if (first>preset_rows()-4) first=preset_rows()-4;
        for (unsigned i=0;i<4;++i) {
            unsigned row=preset_action(first+i);
            int sel=row==llp_field;
            line(i+2,llp_labels[row],MEDIUM,sel?BLK:WHT,sel?YEL:BLK);
        }
        return;
    }
    for (int i=0;i<3;++i) {
        unsigned r=2+i;
        int selected=i==1;
        const char *text="";
        if (bank) {
            unsigned slot=wrapped(llp_value,i-1,LLP_SLOTS);
            slot_number(buf,slot);
            uint16_t bg=selected ? UI_CARD : BLK;
            cell(r,0,48,buf,MEDIUM,llp_exists(slot)?preset_palette[llp_groups[slot/8].color[slot%8]]:UI_DIM,bg,FLAT);
            const char *name=llp_groups[slot/8].name[slot%8];
            if (!llp_exists(slot)) name="Empty"; else if (!*name) name="Untitled";
            cell(r,1,192,name,selected?NAME:MEDIUM,selected?BLK:UI_DIM,selected?YEL:bg,FLAT);
            continue;
        } else if (selected) {
            if (name_is_open()) {
                char *end=buf;
                for (unsigned j=name_at>6 ? name_at-6 : 0;j<FX_SLOTS;++j) {
                    if (j==name_at) *end++='[';
                    *end++=name_draft[j]?name_draft[j]:(j==name_at?'_':' ');
                    if (j==name_at) *end++=']';
                }
                *end=0;
            } else if (save_as || llp_field==LLP_COLOR) {
                unsigned color=save_as ? draft_color : llp_value;
                line(r,preset_colors[color],NAME,preset_palette[color],BLK);
                continue;
            } else if (llp_field==LLP_SCENE || llp_field==LLP_COPY_SCENE) {
                memcpy(buf,"Scene A",8); buf[6]+=llp_value;
            } else number(buf,llp_value+1);
            text=buf;
        }
        line(r,text,selected?NAME:MEDIUM,selected?BLK:UI_DIM,selected?YEL:BLK);
    }
    line(5,llp_message ? llp_message : bank ? (llp_field==LLP_LOAD ? "Turn: preset    Push: load" : "Turn: slot   Push: select") :
         name_is_open() ? "Push: next   Hold: done" : llp_editing && llp_field==LLP_SAVE_AS ? "Turn: color   Push: set" : "PARA select   HOME back",SMALL,UI_DIM,BLK);
}

static const char *bank_name(unsigned slot)
{
    if (!llp_exists(slot)) return "Empty";
    const char *name=llp_groups[slot/8].name[slot%8];
    return *name ? name : "Untitled";
}

static __attribute__((noinline,minsize,section(".xip_cold"))) void confirmation_view(void)
{
    static const char *const headings[]={"Load preset","Create empty","Save preset as","Remove FX","Remove FX","REPLACE FX","New preset","Remove parallel","Preset bank","Add CABINET?"};
    line(0,headings[confirm_kind],NAME,WHT,BLK);
    char info[40], *end=info;
    if (confirm_kind==ASK_REPLACE || confirm_kind==ASK_CABINET) {
        int cab=confirm_kind==ASK_CABINET;
        line(1,slot_title(confirm_slot),MEDIUM,WHT,UI_CARD);
        cell(2,0,32,"",SMALL,YEL,BLK,DOWN_ARROW);
        cell(2,1,208,cab ? "Follow with" : "Replace with",MEDIUM,UI_DIM,BLK,FLAT);
        const char *name=cab ? "CABINET" : add_candidate(direct_choice) ? module_title(STORE_NAME(&library.entries[panel_index.modules[direct_choice]])) : "Changed";
        line(3,name,MEDIUM,BLK,llfx_categories[cab ? LLFX_CAT_CAB : add_category].color);
        int right=cab ? !confirm_choice : confirm_choice;
        cell(4,0,120,cab ? "Yes" : "Cancel",MEDIUM,right ? WHT:BLK,right ? UI_CARD:YEL,FLAT);
        cell(4,1,120,cab ? "No" : "Replace",MEDIUM,right ? BLK:WHT,right ? YEL:UI_CARD,FLAT);
        line(5,"PARA select and confirm",SMALL,UI_DIM,BLK);
        return;
    }
#if COMPUTE_LIB6
    if (confirm_kind==ASK_BANK) memcpy(info,library.bank[confirm_slot].name,32);
    else
#endif
    if (confirm_kind==ASK_NEW) memcpy(info,"New empty preset",17);
    else if (confirm_kind==ASK_SERIAL) memcpy(info,"Keep FX in A > B order",23);
    else if (confirm_kind<=ASK_SAVE_AS) {
        if (confirm_kind==ASK_SAVE_AS || confirm_save) {
            end=slot_number(end,llp_active);
            memcpy(end," > ",3); end+=3;
        }
        end=slot_number(end,confirm_slot);
        *end++=' ';
        const char *name=bank_name(confirm_slot);
        while ((*end++=*name++)) {}
    } else {
        end=slot_number(end,confirm_slot);
        *end++=' ';
        const char *name=slot_title(confirm_slot);
        while ((*end++=*name++)) {}
    }
    line(1,info,MEDIUM,YEL,BLK);
    if (ft_width(&FT_SM,info)>228) target[1][0].shape=WRAPPED;
    const char *accept=confirm_kind==ASK_SAVE_AS ? "Overwrite slot" : confirm_kind==ASK_SERIAL ? "Return to Serial" :
        confirm_kind==ASK_CREATE ? "Create empty" : confirm_kind==ASK_LOAD ? "Load preset" : "Remove all scenes";
    const char *options[3]={"Cancel",accept,0};
    if (confirm_save) {
        int create=confirm_kind==ASK_CREATE || confirm_kind==ASK_NEW;
        options[1]=create ? "Save + create" : "Save + load";
        options[2]=create ? "Discard + create" : "Discard + load";
    }
    for (unsigned i=0;i<3;++i) {
        if (!options[i]) {
            if (confirm_kind==ASK_SAVE_AS)
                line(4,*name_draft ? name_draft : "Untitled",MEDIUM,preset_palette[draft_color],BLK);
            break;
        }
        line(2+i,options[i],MEDIUM,i==confirm_choice?BLK:WHT,i==confirm_choice?YEL:UI_CARD);
    }
    line(5,llp_message ? llp_message : confirm_foot && preset_change==PRESET_FOOT_CONFIRM ? "Same foot: discard + load" : confirm_save ? "Unsaved changes" : "Push: apply  HOME back",SMALL,UI_DIM,BLK);
}

static const char *setting_summary(const SetupItem *item,char buf[32])
{
    if (item->service==GLOBAL_PICK) return global_label(item->field,global_value(item->field));
    if (item->service==LLP_SETTING) {
        if (item->field==LLP_OVERCLOCK) return overclock_names[preset_clock_mode(&llp_edit)];
        if (item->field==LLP_COLOR) return preset_colors[preset_color(&llp_edit)];
        if (item->field==LLP_LONG_TAP_MUTE) return llp_edit.long_tap_unmuted?"OFF":"ON";
        if (item->field==LLP_MIDI_BPM) return midi_bpm_on?"ON":"OFF";
        unsigned value=item->field==LLP_BPM?preset_bpm:item->field==LLP_CC?llp_edit.scene_cc:llp_edit.channel+1u;
        number(buf,value); return buf;
    }
    switch (item->service) {
    case GATE_SERVICE: return gate.enabled?"ON":"OFF";
    case USB_SERVICE: return usb_setting(item->field);
    case LOGO_SERVICE: return logo_enabled?"ON":"OFF";
    case DEFAULT_PAGE_SERVICE: return default_live?"Live":"Chain";
    case LATENCY_SERVICE:
        if (item->field==LATENCY_MODE) return latency_labels[latency_index()];
        memcpy(number(buf,dsp_limit),"%",2); return buf;
    case TUNER_SERVICE:
        memcpy(number(buf,TUNE_A4_DEFAULT+tuner.reference_offset)," Hz",4); return buf;
    default: return "";
    }
}

#if COMPUTE_BLE
#include "ble_view.h"
#endif

// Keep the focus on the label while browsing and on the value while editing.
static __attribute__((noinline,minsize,section(".xip_cold"))) void setting_pair(unsigned row,unsigned width,
    const char *label,const char *value,int selected,int editing)
{
    cell(row,0,width,label,MEDIUM,selected ? BLK : WHT,
         selected && !editing ? YEL : selected ? WHT : UI_CARD,FLAT);
    cell(row,1,240-width,value,MEDIUM,selected ? BLK : WHT,
         selected && editing ? YEL : selected ? WHT : UI_CARD,
         ft_width(&FT_SM,value)>228-width ? WRAPPED : FLAT);
}

#include "midi_view.h"
static void master_eq_view(void)
{
    char buf[16];
    cell(0,0,183,"Master EQ",NAME,WHT,BLK,FLAT);
    cell(0,1,57,master_eq_label(MEQ_SLOT,buf),NAME,master_eq_field==MEQ_SLOT ? BLK : WHT,
         master_eq_field==MEQ_SLOT ? (master_eq_edit ? YEL : WHT) : UI_CARD,FLAT);
    unsigned first=master_eq_field>=MEQ_Q ? MEQ_FREQ : MEQ_LOW;
    for (unsigned row=1;row<=4;++row) {
        unsigned field=master_eq_prefs.selected ? first+row-1 : MEQ_SAVE+row-1;
        if (field>=MEQ_FIELDS) continue;
        int selected=master_eq_field==field;
        if (field==MEQ_SAVE) {
            line(row,master_eq_fields[field],MEDIUM,selected ? BLK : WHT,selected ? YEL : UI_CARD);
        } else {
            setting_pair(row,146,master_eq_fields[field],master_eq_label(field,buf),selected,master_eq_edit);
        }
    }
    line(5,llp_message ? llp_message : master_eq_edit ? "Turn: adjust   Push: done" :
         master_eq_field==MEQ_SAVE ? "Push: save and return" : "Push: edit   HOME: save",SMALL,UI_DIM,BLK);
}

static __attribute__((noinline,minsize)) void settings_view(void)
{
    if (service==GATE_SERVICE && (page==SETTINGS || page==EDIT_VALUE)) {
        cell(0,0,240,"SMART GATE",NAME,BLK,UI_ROUTING,FX_TITLE);
        for (unsigned control=GATE_LEARN;control<=RELEASE;++control)
            parameter_row(1+control,fields[control],panel_field_value(control),0,
                          UI_ROUTING,field==control,FLAT);
        return;
    }
#if COMPUTE_BLE
    if (page==BT_VIEW) {bt_view(); return;}
#endif
    if (page==MIDI_VIEW) {midi_view(); return;}
    if (page==MASTER_EQ_VIEW) {master_eq_view(); return;}
    int hub=page==SETTINGS_HUB, group=page==SETTINGS_GROUP, buttons=service==BUTTON_SERVICE;
    line(0,hub?"SETTINGS":group_names[setup_group],NAME,WHT,BLK);
    if (page==SETTING_PICK) {
        for (unsigned r=1;r<5;++r) line(r,"",SMALL,UI_DIM,BLK);
    }
    if (hub) {
#if defined(BUILD_ID) && !COMPUTE_BLE
        line(1,COMPUTE_VERSION "  " BUILD_ID,SMALL,UI_DIM,BLK);
#elif !COMPUTE_BLE
        line(1,"",SMALL,UI_DIM,BLK);
#endif
#if COMPUTE_BLE
        unsigned first=1;
#else
        unsigned first=2;
#endif
        for (unsigned i=0;i<HUB_COUNT;++i)
            line(i+first,group_names[i],MEDIUM,i==setup_group?BLK:WHT,i==setup_group?YEL:UI_CARD);
        return;
    } else if (group) {
        char scope[16]="Preset ";
        slot_number(scope+7,llp_active);
        char buf[32];
        cell(1,0,110,setup_group==PRESET_GROUP ? scope : "Device",SMALL,UI_DIM,BLK,FLAT);
        cell(1,1,130,setting_summary(setup_item(setup_cursor),buf),MEDIUM,YEL,BLK,FLAT);
        for (int i=0;i<3;++i) line(2+i,setup_item(wrapped(setup_cursor,i-1,setup_count()))->name,
                                  i==1?NAME:MEDIUM,i==1?BLK:UI_DIM,i==1?YEL:BLK);
#if COMPUTE_BLE
    } else if (page==SETTING_PICK && setup_group==BT_ENTRY) {
        line(0,"BLUETOOTH",NAME,WHT,BLK);
        line(1,"Mode",MEDIUM,WHT,BLK);
        line(3,bt_roles[llp_value].label,NAME,BLK,YEL);
#endif
    } else if (page==SETTING_PICK) {
        const SetupItem *item=setup_item(setup_cursor);
        line(1,item->name,MEDIUM,WHT,BLK);
        char value[12]; number(value,llp_value+(item->field==LLP_CHANNEL));
        const char *text=item->service==GLOBAL_PICK ? global_label(item->field,llp_value) :
                         item->field==LLP_OVERCLOCK ? overclock_names[llp_value] : item->field==LLP_COLOR ? preset_colors[llp_value] : (item->field==LLP_LONG_TAP_MUTE || item->field==LLP_MIDI_BPM) ? (llp_value?"ON":"OFF") : value;
        if (item->service==LLP_SETTING && item->field==LLP_COLOR) line(3,text,NAME,preset_palette[llp_value],BLK);
        else line(3,text,NAME,BLK,YEL);
        if (llp_message) line(4,llp_message,SMALL,YEL,BLK);
    } else if (service==LOGO_SERVICE || service==DEFAULT_PAGE_SERVICE) {
        line(1,panel_service_name(),MEDIUM,YEL,BLK);
        int logo=service==LOGO_SERVICE;
        unsigned v=page==EDIT_VALUE ? pref_edit : logo ? logo_enabled : default_live;
        line(2,logo?"On next startup":"Startup page",MEDIUM,UI_DIM,BLK);
        line(3,logo ? (v?"ON":"OFF") : (v?"Live":"Chain"),NAME,
             page==EDIT_VALUE?BLK:WHT,page==EDIT_VALUE?YEL:UI_CARD);
        line(4,pref_error?"Flash write failed":"",SMALL,YEL,BLK);
    } else {
        line(1,panel_service_name(),MEDIUM,YEL,BLK);
        line(2,buttons?button_names[button_index]:fields[field],MEDIUM,UI_DIM,BLK);
        const char *value;
        char buf[32];
        if (buttons) {
            int slot=page==EDIT_VALUE ? (int)button_target-1 : assigned_slot(button_index);
            if (slot<0) {
                memcpy(buf,"Auto: Slot ",11);
                number(buf+11,button_index+1);
                value=buf;
            }
            else {
                char *end=number(buf,slot+1); *end++=' ';
                const char *s=slot_title(slot);
                while ((*end++=*s++)) {}
                value=buf;
            }
        } else value=panel_value();
        line(3,value,NAME,page==EDIT_VALUE?BLK:WHT,page==EDIT_VALUE?YEL:UI_CARD);
        line(4,buttons?"Save bindings with preset":service==LATENCY_SERVICE || (service==USB_SERVICE && adaptive_warning)?adaptive_reason:"",SMALL,UI_DIM,BLK);
    }
    const char *receipt=group ? playing_receipt() : 0;
    if (receipt) {line(5,receipt,MEDIUM,WHT,BLK); return;}
    line(5,page==EDIT_VALUE && service==USB_SERVICE ? "Turn: edit   HOME back" : (page==EDIT_VALUE || page==SETTING_PICK) ?
         "Push: apply  HOME back":"Push: open   HOME back",SMALL,UI_DIM,BLK);
}

static __attribute__((noinline,minsize)) void xl_strip(unsigned x,unsigned y,unsigned w,const char *label,int sharp,
                     unsigned first,uint16_t fg)
{
    unsigned width=2*ft_width(&FT_XL,label), accent=sharp ? ft_width(&FT_XL,"#") : 0;
    unsigned left=(w-width-accent)/2;
    lcd_win(x,y+first,w,FT_XL.h);
    for (unsigned row=first;row<first+FT_XL.h;++row) {
        for (unsigned i=0;i<left;++i) lcd_px(BLK);
        xl_row(label,row,2,fg);
        if (sharp) xl_row("#",row>=8 ? row-8 : FT_XL.h,1,fg);
        for (unsigned i=left+width+accent;i<w;++i) lcd_px(BLK);
    }
    lcd_end();
}

enum { TUNER_SCREEN=9, SCALE_LEFT=20, SCALE_RIGHT=220, MARKER_HALF=6 };

static void tuner_draw_scale(unsigned left,unsigned right,int marker,uint16_t ink)
{
    lcd_win(left,152,right-left,34);
    for (unsigned y=0;y<34;++y)
        for (unsigned x=left;x<right;++x) {
            uint16_t color=BLK;
            if (x>=SCALE_LEFT && x<=SCALE_RIGHT && y>=15 && y<=18) color=UI_DIM;
            if (x>=SCALE_LEFT && x<=SCALE_RIGHT && (x-SCALE_LEFT)%20==0 && y>=10 && y<=23) color=WHT;
            if ((x==119 || x==120 || x==121) && y>=2 && y<=31) color=WHT;
            if (marker>=0 && (int)x>=marker-MARKER_HALF && (int)x<marker+MARKER_HALF && y>=3 && y<=30) color=ink;
            lcd_px(color);
        }
    lcd_end();
}

static __attribute__((noinline,minsize)) void tuner_view(void)
{
    static struct {
        unsigned cleared, strip, scale_ready;
        int ref, pitch, error, cents, in_tune, marker, has_note;
        uint16_t marker_ink;
    } paint __attribute__((section(".noinit")));
    static const char pitches[]="CCDDEFFGGAAB";
    if (ui_screen!=TUNER_SCREEN) {
        ui_screen=TUNER_SCREEN;
        paint.cleared=paint.strip=paint.scale_ready=0;
        paint.ref=0;
        paint.pitch=paint.error=paint.cents=-999;
        paint.marker=-1;
    }
    int available=m3_available(), active=tuning && available;
    int note=active ? tuner.note : -1;
    int cents=note<0 ? 0 : tuner.cents;
    int pitch=note<0 ? -1 : note%12;
    int in_tune=note>=0 && cents> -5 && cents<5;
    int error=active ? 0 : available ? 1 : 2;
    shown_note=note; shown_cents=tuner.cents;
    if (paint.cleared<5) {
        lcd_rect(0,48*paint.cleared++,240,48,BLK);
        return;
    }
    int ref=TUNE_A4_DEFAULT+tuner.reference_offset;
    if (paint.ref!=ref) {
        char label[12];
        memcpy(number(label,ref)," Hz",4);
        ft_box(0,11,240,label,&FT_NM,UI_DIM,BLK,1);
        paint.ref=ref;
        return;
    }
    if (paint.pitch!=pitch || paint.in_tune!=in_tune) {
        paint.pitch=pitch;
        paint.in_tune=in_tune;
        paint.strip=0;
    }
    if (paint.strip<2) {
        char label[]={pitch<0 ? '-' : pitches[pitch],0};
        int sharp=pitch>=0 && ((1u<<pitch)&0x54a);
        xl_strip(56,48,128,label,sharp,paint.strip++*FT_XL.h,in_tune ? GRN : WHT);
        return;
    }
    int clamped=cents< -50 ? -50 : cents>50 ? 50 : cents;
    int marker=note<0 ? -1 : 120+2*clamped;
    uint16_t ink=in_tune ? GRN : YEL;
    if (!paint.scale_ready) {
        tuner_draw_scale(SCALE_LEFT-MARKER_HALF,SCALE_RIGHT+MARKER_HALF,marker,ink);
        paint.scale_ready=1;
        paint.marker=marker;
        paint.marker_ink=ink;
        return;
    }
    if (paint.marker!=marker || (marker>=0 && paint.marker_ink!=ink)) {
        int old=paint.marker;
        if (old>=0 && marker>=0 && marker-old<2*MARKER_HALF && old-marker<2*MARKER_HALF)
            tuner_draw_scale((old<marker?old:marker)-MARKER_HALF,(old>marker?old:marker)+MARKER_HALF,marker,ink);
        else {
            if (old>=0) tuner_draw_scale(old-MARKER_HALF,old+MARKER_HALF,-1,ink);
            if (marker>=0) tuner_draw_scale(marker-MARKER_HALF,marker+MARKER_HALF,marker,ink);
        }
    }
    paint.marker=marker;
    paint.marker_ink=ink;
    if (paint.cents!=cents || paint.error!=error || paint.has_note!=(note>=0)) {
        char label[16]="";
        if (note>=0) {
            label[0]=cents<0 ? '-' : cents>0 ? '+' : ' ';
            memcpy(number(label+1,cents<0?-cents:cents)," cents",7);
        }
        ft_box(0,195,240,error==1 ? "Load limit" : error==2 ? "Mode limit" : label,
               &FT_NM,error ? YEL : WHT,BLK,1);
        paint.cents=cents;
        paint.error=error;
        paint.has_note=note>=0;
    }
}

enum { TAP_SCREEN=11 };

// Draw the XL digit glyphs at double size, one LCD strip per foreground pass.
static __attribute__((noinline,minsize)) void tap_view(void)
{
    static struct { unsigned bpm, strip, cleared, auto_label; } paint __attribute__((section(".noinit")));
    if (ui_screen!=TAP_SCREEN) {
        memset(&paint,0,sizeof paint);
        ui_screen=TAP_SCREEN;
    }
    if (paint.bpm!=master_bpm) {
        paint.bpm=master_bpm;
        paint.strip=0;
    }
    unsigned top=120-FT_XL.h;
    if (paint.strip<2) {
        char label[4];
        number(label,paint.bpm);
        xl_strip(0,top,240,label,0,paint.strip++*FT_XL.h,WHT);
    } else if (paint.cleared<4) {
        unsigned part=paint.cleared++;
        unsigned start=part<2 ? 24 : 240-top;
        unsigned height=part<2 ? top-24 : top;
        unsigned half=height/2;
        lcd_rect(0,start+(part%2)*half,240,part%2 ? height-half : half,BLK);
    } else if ((auto_tap.mode & AUTO_LISTEN) && !paint.auto_label) {
        ft_box(0,40,240,"AUTO TAP",&FT_MD,WHT,BLK,1);
        paint.auto_label=1;
    }
    panel_dirty=0;
}

enum { ABOUT_SCREEN=12 };
static __attribute__((noinline,minsize)) void about_view(void)
{
    static const struct { const char *text; uint8_t y,face; uint16_t color; } lines[]={
        {"v" COMPUTE_VERSION,56,SMALL,UI_DIM},
        {"LL MODULAR CORE",73,SMALL,YEL},{"Adaptive Block-Synchronous",88,SMALL,WHT},
        {"Real-Time DSP Engine",103,SMALL,WHT},{"LLFX MODULE STANDARD " COMPUTE_LLFX_ABI,119,SMALL,YEL},
        {"Native 48 kHz",134,SMALL,WHT},{"GNU GPL V3",166,SMALL,WHT},{"2027",182,SMALL,WHT},
        {"VOLGASTIMME",198,SMALL,WHT},{"ALEX KNIP",214,SMALL,WHT}
    };
    static unsigned row;
    if (ui_screen!=ABOUT_SCREEN) {
        row=0; ui_screen=ABOUT_SCREEN;
        lcd_win(0,15,240,36);
        for (unsigned y=0;y<36;++y) {
            for (unsigned x=0;x<39;++x) lcd_px(BLK);
            for (unsigned x=0;x<27;++x) {
                unsigned bit=logo_bits[(y/6)*LOGO_STRIDE+x/8] & (128u>>(x%8));
                for (unsigned i=0;i<6;++i) lcd_px(bit ? COMPUTE_YELLOW : BLK);
            }
            for (unsigned x=0;x<39;++x) lcd_px(BLK);
        }
        lcd_end();
        panel_dirty=0;
        return;
    }
    if (row>=sizeof lines/sizeof *lines) return;
    unsigned y=lines[row].y;
    if (!row) lcd_rect(0,51,240,y-51,BLK);
    const op_font *font=faces[lines[row].face];
    unsigned end=row+1<sizeof lines/sizeof *lines ? lines[row+1].y : 240;
    unsigned mark=y==182 ? 12 : 0;
    ft_box(mark,y,240-mark,lines[row].text,font,lines[row].color,BLK,1);
    if (mark) {
        // The panel font is ASCII. Draw the copyright glyph before the credit.
        static const uint8_t glyph[]={60,66,153,161,161,153,66,60};
        unsigned x=(240-mark-ft_width(font,lines[row].text))/2;
        lcd_rect(0,y,mark,font->h,BLK);
        lcd_win(x,y+3,8,8);
        for (unsigned i=0;i<8;i++) for (unsigned bit=128;bit;bit>>=1)
            lcd_px(glyph[i]&bit ? WHT : BLK);
        lcd_end();
    }
    ++row;
    if (end>y+font->h) lcd_rect(0,y+font->h,240,end-y-font->h,BLK);
    panel_dirty=0;
}

#if FM1_CPU1_RECORD
#include "cpu1_view.h"
#endif

static __attribute__((noinline,minsize)) int ui_graphic(unsigned position,unsigned clipped,unsigned faults,uint32_t now)
{
    (void)position; (void)clipped; // The status bar owns volume and clip.
    static uint8_t due, settled_chain;
    static uint32_t updated, chain_revision;
#if COMPUTE_BLE
    int prompt=bt.prompt!=0;
#else
    int prompt=0;
#endif
    if (!prompt && page==SEQUENCE_VIEW) {
        sequence_draw(now);
        if (page==SEQUENCE_VIEW) return 1;
    }
    if (!prompt && tap_mode) { tap_view(); return 1; }
    if (!prompt && page==TUNER) {tuner_view(); return 1;}
    if (!prompt && page==ABOUT_VIEW) {about_view(); return 1;}
    int preview=mod_replace_preview && !mod_used;
    if (!prompt && !preview && page==PLAY && live_mode && llp_has_working()) {live_view(faults); return 1;}
    unsigned screen=preview ? 10 : page==PLAY ? 1 : page==CHAIN_VIEW ?
        (chain_level==CH_MIX || chain_level==CH_GAIN ? 3 : 2) :
        (page==FX_VIEW || page==FX_EDIT) && fx_live.slot[fx_selected] ? 3 :
        page==LLP_VIEW || page==LIVE_BANK ? 4 : page==CONFIRM_VIEW ? 8 : page==SETTINGS || page==EDIT_VALUE || (page==SETTINGS_HUB || page==SETTINGS_GROUP || page==SETTING_PICK || page==BT_VIEW || page==MASTER_EQ_VIEW || page==MIDI_VIEW) ? 5 : page==DIRECT_VIEW ? 6 : 0;
#if FM1_CPU1_RECORD
    if (page==CPU_VIEW && cpu_diag_page) screen=13;
#endif
    if (prompt) screen=14;
    if (!screen) { back_paint_pending=0; return 0; }
    if (page!=back_paint_page) back_paint_pending=0;
    CpuStamp begin={0};
    if (back_paint_pending) begin=cpu_stamp();
    int refresh=screen!=ui_screen || panel_dirty;
    if (!refresh && now-updated>=100) {
        updated=now;
        // Panel, MIDI and editor actions invalidate immediately. Only the
        // settled block diagram can skip the periodic rebuild. Graph publishes,
        // notices and DMA faults can also arrive without a panel action.
        refresh=screen!=2 || !settled_chain || chain_revision!=adaptive_revision ||
            faults || adaptive_warning || llp_message==preset_receipt;
    }
    if (refresh) {
        if (!ui_screen || ui_screen==SEQ_SCREEN || ui_screen==LIVE_SCREEN || ui_screen==TAP_SCREEN || ui_screen==TUNER_SCREEN || ui_screen==ABOUT_SCREEN) memset(glass,0,sizeof glass);
        if (screen!=ui_screen) next_row=0;
        memset(target,0,sizeof target);
        if (screen==1) {
            line(0,"LIVE CHAIN",NAME,WHT,BLK);
            line(1,"No saved preset",MEDIUM,UI_DIM,BLK);
            line(3,"Presets",NAME,BLK,YEL);
            line(5,"PARA: presets",SMALL,WHT,BLK);
        }
#if FM1_CPU1_RECORD
        if (screen==13) cpu1_view();
#endif
#if COMPUTE_BLE
        if (prompt) {
            line(1,"Allow editor?",NAME,YEL,BLK);
            line(2,"Saves one Bluetooth pairing",SMALL,WHT,BLK);
            cell(3,0,120,"Allow",MEDIUM,bt.allow?BLK:WHT,bt.allow?YEL:BLK,FLAT);
            cell(3,1,120,"Deny",MEDIUM,bt.allow?WHT:BLK,bt.allow?BLK:YEL,FLAT);
            line(5,"Turn and press PARA",SMALL,UI_DIM,BLK);
        }
#endif
        if (screen==2) {
            chain_revision=adaptive_revision;
            chain_view(faults);
            settled_chain=chain_level==CH_BLOCKS && !llp_missing && !faults &&
                !adaptive_warning && llp_message!=preset_receipt;
        }
        if (screen==3) {
            if (page==CHAIN_VIEW) route_view();
            else edit_view();
        }
        if (screen==4) presets_view();
        if (screen==5) settings_view();
        if (screen==6) direct_view();
        if (screen==8) confirmation_view();
        if (screen==10) {
            unsigned slot=mod_replace_slot;
            line(0,!chain_present(slot) ? "+ ADD LLFX" : "REPLACE FX",NAME,WHT,BLK);
            line(2,!chain_present(slot) ? button_names[2] : slot_title(slot),MEDIUM,YEL,BLK);
            line(5,"Release MOD to open",SMALL,UI_DIM,BLK);
        }
        // Enlarge serial tiles when the effects and + fit in one row.
        unsigned split=PATH_SPLIT;
        if (target[3][0].shape!=PATH_TILE &&
            (target[2][0].shape==PATH_TILE || target[2][1].shape==PATH_TILE))
            // Different boundaries invalidate cached serial tiles on entry to PRE/POST.
            split+=fx_live.parallel ? PATH_DROP+MARK_GAP+MARK_HEIGHT-2 : 11;
        // A geometry change invalidates both sides of each moved boundary.
        // Leave the system strip and the path-specific split untouched.
        const uint8_t edges[]={24,74,108,split,174,213,240};
        static const uint8_t effect_edges[]={24,56,80,120,160,200,240};
        static const uint8_t gate_edges[]={24,56,92,129,166,203,240};
        const uint8_t *next=screen==3 ? effect_edges :
            screen==5 && service==GATE_SERVICE && (page==SETTINGS || page==EDIT_VALUE) ? gate_edges : edges;
        for (unsigned r=1;r<ROWS;++r) if (row_y[r]!=next[r]) {
            row_y[r]=next[r];
            memset(glass[r-1],0,2*sizeof(UiRow));
        }
        // Empty strips must overwrite the preceding screen as well.
        for (unsigned r=0;r<ROWS;++r)
            if (!target[r][0].width) line(r,"",SMALL,UI_DIM,BLK);
        ui_screen=screen; panel_dirty=0; due=ROWS; updated=now;
    }
    while (due) {
        unsigned r=next_row;
        next_row=(r+1)%ROWS;
        --due;
        if (!memcmp(glass[r],target[r],sizeof(UiRow))) continue;
        unsigned x=0,old_x=0;
        for (unsigned c=0;c<COLS && x<240;++c) {
            UiCell *want=&target[r][c], *old=&glass[r][c];
            unsigned previous_width=old->width;
            if (x!=old_x || memcmp(want,old,sizeof *old)) {
                if (x!=old_x) old->width=0;
                paint_cell(x,row_y[r],row_y[r+1]-row_y[r],want,old);
            }
            x+=want->width;
            old_x+=previous_width;
        }
        memcpy(glass[r],target[r],sizeof(UiRow));
        break; // give MIDI, panel scanning and the foreground worker a turn
    }
    if (back_paint_pending) {
        CpuStamp end=cpu_stamp();
        unsigned wall=end.tick-begin.tick, irq=end.interrupts-begin.interrupts;
        if (wall>irq && wall-irq>back_paint_ticks) back_paint_ticks=wall-irq;
        if (!due) back_paint_pending=0;
    }
    return 1;
}
