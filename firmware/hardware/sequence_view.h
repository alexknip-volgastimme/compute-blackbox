// SPDX-License-Identifier: GPL-3.0-only
enum { SEQ_SCREEN=15, SEQ_ORANGE=0xfbe0 };
static char *seq_digits(char *p,unsigned n)
{
    if (n<10) *p++='0';
    return number(p,n);
}

static void sequence_draw(uint32_t now)
{
    static uint32_t updated;
    static unsigned old_resize,old_mode,old_cursor,old_length,old_page;
    static unsigned old_value[8],old_style[8];
    static int old_head;
    int fresh=ui_screen!=SEQ_SCREEN;
    if (!fresh && !panel_dirty && now-updated<50) return;
    if (!seq_current()) return;
    updated=now;
    ui_screen=SEQ_SCREEN;
    panel_dirty=0;
    unsigned first=seq.cursor/8*8;
    unsigned end=first+8<seq.length ? first+8 : seq.length;
    int clear=fresh;
    uint16_t color=llfx_categories[seq.inst->category].color;
    if (clear) {
        lcd_rect(0,0,240,240,BLK);
        if (seq.length_ref) ft_box(0,33,240,"HOLD+TURN: STEPS",&FT_SM,UI_DIM,BLK,1);
        ft_box(125,215,115,"HOME: BACK",&FT_SM,WHT,BLK,1);
    }
    {
        unsigned field=seq.steps[seq.cursor];
        unsigned v=fx_display_value(seq.inst,field);
        if (clear || old_cursor!=seq.cursor || old_value[seq.cursor%8]!=v || old_mode!=seq.mode) {
            char num[8], val[24]={0};
            seq_digits(num,seq.cursor+1);
            FxControl c=fx_view_control(seq.inst,field);
            control_text(val,seq.inst,field,v,c.unit);
            if (fx_signed_control(seq.inst,field)) {
                unsigned n=0; while (val[n]) ++n;
                memcpy(val+n," ST",4);
            }
            const char *choice=fx_choice(seq.inst->image,field,v);
            const char *s=choice ? choice : val;
            uint16_t ink=seq.mode==SEQ_VALUE ? SEQ_ORANGE : color;
            ft_box(0,4,70,num,&FT_NM,ink,BLK,1);
            const op_font *face=ft_width(&FT_NM,s)<=166 ? &FT_NM : &FT_MD;
            lcd_rect(70,0,170,32,BLK);
            ft_box(70,4,170,s,face,WHT,BLK,1);
        }
        int head=(fx_live.enabled & (1u<<fx_selected)) ? fx_seq_playhead(seq.inst) : -1;
        for (unsigned j=0;j<8;++j) {
            unsigned k=first+j,x=j*30,style=k>=end ? 0 : k!=seq.cursor ? 1 : seq.mode==SEQ_VALUE ? 3 : 2;
            unsigned f=style ? seq.steps[k] : 0;
            unsigned value=style ? fx_display_value(seq.inst,f) : 0;
            if (clear || first!=old_page || style!=old_style[j] || value!=old_value[j]) {
                uint16_t bg=style>=2 ? UI_CARD : BLK;
                lcd_rect(x,54,30,147,bg);
                if (style) {
                    FxControl c=fx_view_control(seq.inst,f);
                    unsigned zero=fx_signed_control(seq.inst,f) ? 24 : c.unit==LLFX_UNIT_PITCH_ST ? 50 :
                                  (c.unit==LLFX_UNIT_DRY || c.unit==LLFX_UNIT_WET) ? LLFX_LEVEL_UNITY : c.min;
                    unsigned span=c.max-c.min;
                    if (zero<c.min || zero>c.max) zero=c.min;
                    unsigned y=span ? 196-138*(value-c.min)/span : 196;
                    unsigned base=span ? 196-138*(zero-c.min)/span : 196;
                    lcd_rect(x,base,30,1,UI_TRACK);
                    uint16_t ink=style==3 ? SEQ_ORANGE : style==2 ? color : (color>>1)&0x7bef;
                    lcd_rect(x+4,y<base ? y : base,22,1+(y<base ? base-y : y-base),ink);
                }
            }
            if (clear || old_length!=seq.length || first!=old_page || ((int)k==head)!=((int)k==old_head))
                lcd_rect(x+3,203,24,5,style && (int)k==head ? WHT : BLK);
            old_style[j]=style;
            old_value[j]=value;
        }
        old_head=head;
        if (clear || first!=old_page || old_length!=seq.length || old_resize!=seq.resizing) {
            char text[20];
            char *p=seq_digits(text,first+1); *p++='-';
            p=seq_digits(p,end); memcpy(p," /",3);
            ft_box(0,215,80,text,&FT_SM,WHT,BLK,1);
            seq_digits(text,seq.length);
            ft_box(80,215,39,text,&FT_SM,seq.resizing ? BLK : WHT,seq.resizing ? SEQ_ORANGE : BLK,1);
            old_resize=seq.resizing;
        }
    }
    old_mode=seq.mode; old_cursor=seq.cursor; old_page=first;
    old_length=seq.length;
}
