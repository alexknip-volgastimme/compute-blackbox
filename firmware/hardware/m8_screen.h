// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "wordmark.h"

static inline void wordmark_strip(unsigned left,unsigned width,uint16_t ink)
{
    wordmark_draw((240-LOGO_H)/2,left,width,ink);
}

// Called on the panel tick during the existing 1250 ms splash.
static unsigned startup_step(unsigned elapsed,unsigned previous)
{
    unsigned phase=elapsed/160;
    if (phase>7) phase=7;
    if (phase==previous) return phase;
    // Each Pono glyph spans three bitmap columns followed by one separator.
    if (previous<7) wordmark_strip(previous*4*LOGO_SCALE,3*LOGO_SCALE,COMPUTE_YELLOW);
    if (phase<7) wordmark_strip(phase*4*LOGO_SCALE,3*LOGO_SCALE,WHT);
    leds_write((uint8_t)~(phase<7 ? 1u<<phase : 127u));
    return phase;
}

// Write the whole strip in one LCD window, including the gaps between squares.
static void scene_strip(unsigned x,unsigned side,unsigned active,uint16_t color)
{
    unsigned width=4*(side+2)-2;
    lcd_win(x,4,width,FT_SM.h);
    for (unsigned y=0;y<FT_SM.h;++y) {
        for (unsigned i=0;i<4;++i) {
            unsigned inset=i==active ? 0 : (side==14 ? 2 : 1);
            unsigned top=(FT_SM.h-side)/2+inset;
            uint16_t fill=i==active ? color : UI_TRACK;
            if (i) {lcd_px(BLK); lcd_px(BLK);}
            for (unsigned col=0;col<side;++col)
                lcd_px(y>=top && y<top+side-2*inset && col>=inset && col<side-inset ? fill : BLK);
        }
    }
    lcd_end();
}

static void status_dirty_dot(int dirty)
{
    lcd_win(185,9,5,5);
    for (unsigned y=0;y<5;++y)
        for (unsigned col=0;col<5;++col) {
            int corner=(y==0 || y==4) && (col==0 || col==4);
            lcd_px(dirty && !corner ? RED : BLK);
        }
    lcd_end();
}

static void status_bar(int battery,int mode,unsigned clip,unsigned volume,uint32_t now)
{
    static unsigned last_volume=UINT32_MAX;
    static uint32_t volume_at, checked;
    static const char *last_title;
    static unsigned last_middle;
    static char last_right[16];
    static int last_mode=-2,last_dirty=-1;
    int about=page==ABOUT_VIEW;
#if COMPUTE_BLE
    if (bt.prompt) about=0;
#endif
    if (tap_mode || page==TUNER || page==SEQUENCE_VIEW || about) {
        if (about && ui_screen!=ABOUT_SCREEN) lcd_rect(0,0,240,15,BLK);
        if (tap_mode && ui_screen!=TAP_SCREEN) lcd_rect(0,0,240,24,BLK);
        last_title=0;
        last_middle=last_right[0]=0;
        last_mode=-2;
        last_dirty=-1;
        return;
    }
    if ((ui_screen==TUNER_SCREEN || ui_screen==SEQ_SCREEN || ui_screen==ABOUT_SCREEN) && !last_title) lcd_rect(0,0,240,24,BLK);
    if (panel_dirty || now-checked>=200) {
        ui_unsaved=sound_changed();
        checked=now;
    }
    unsigned volume_key=volume+101*master_range;
    if (volume_key!=last_volume) {
        if (last_volume!=UINT32_MAX) volume_at=now;
        last_volume=volume_key;
    }
    int home=(page==PLAY || page==CHAIN_VIEW) && mode>=0;
    const char *title=home ? "" : page==FX_EDIT?"EDIT FX":page==FX_VIEW?"FX":
        page==LIVE_BANK || page==LLP_VIEW?"PRESETS":page==DIRECT_VIEW?"LLFX":
        page==CPU_VIEW?"CPU":page==CONFIRM_VIEW?"REVIEW":"SETTINGS";
    if (mode<0) title="STOPPED";
    if (title!=last_title) {
        if (!home) ft_box(4,4,74,title,&FT_SM,YEL,BLK,0);
        last_middle=0;
        last_mode=-2;
        last_title=title;
    }
    int dirty=ui_unsaved || llp_active==LLP_TEMP;
    unsigned scene=llp_has_working() ? llp_edit.scene : 4;
    uint16_t color=scene<4 ? llp_edit.scene_color[scene] : 0;
    int live=page==PLAY && live_mode && !live_numbers && llp_has_working();
    // In LIVE keep the slot label. Elsewhere only the scene color affects the strip.
    unsigned key=(scene+1)<<16 | (live<<21);
    key|=live ? (uint16_t)llp_active : color;
    if (clip) key=1;
    char *end;
    if (key!=last_middle) {
        unsigned x=home ? 4 : 78, w=home ? 74 : 49;
        unsigned label_width=home ? 62 : 38;
        if (clip || live) {
            char middle[8]="CLIP";
            if (!clip) {
                end=slot_number(middle,llp_active);
                if (scene<4) {*end++='/'; *end++='A'+scene;}
                *end=0;
            }
            ft_box(x,4,w,middle,&FT_SM,clip?RED:WHT,BLK,!home);
        } else {
            scene_strip(x,home ? 14 : 8,scene,color);
            lcd_rect(x+label_width,4,w-label_width,FT_SM.h,BLK);
        }
        last_middle=key;
    }
    int ext=home && external_midi_ready();
    int mode_key=mode+(ext ? 256 : 0);
    if (mode_key!=last_mode) {
        const char *label="";
        for (unsigned i=1;i<sizeof latency_modes/sizeof *latency_modes;++i)
            if (mode==latency_modes[i]) label=latency_labels[i];
        ft_box(home ? 78 : 128,4,55,label,&FT_SM,UI_DIM,BLK,1);
        if (!home) lcd_rect(127,4,1,FT_SM.h,BLK);
        if (home) ft_box(133,4,50,ext ? "MIDI" : "",&FT_SM,YEL,BLK,1);
        last_mode=mode_key;
    }
    if (dirty!=last_dirty) {
        status_dirty_dot(dirty);
        last_dirty=dirty;
    }
    char right[16]="B--";
    if (volume_at && now-volume_at<1000) {
        if (!volume) memcpy(right,"MUTE",5);
        else {
            int db=master_db_tenths(volume);
            end=right;
            if (db<=-5) *end++='-';
            else if (db>=5) *end++='+';
            end=number(end,((db<0 ? -db : db)+5)/10);
            memcpy(end,"dB",3);
        }
    } else if (battery>=0) {end=number(right+1,battery); memcpy(end,"%",2);}
    if (memcmp(right,last_right,sizeof right)) {
        ft_box(191,4,47,right,&FT_SM,UI_DIM,BLK,2);
        memcpy(last_right,right,sizeof right);
    }
}
