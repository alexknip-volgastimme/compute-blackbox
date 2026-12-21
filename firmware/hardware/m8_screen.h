// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "boot_logo.h"

static void wordmark_strip(unsigned left,unsigned width,uint16_t ink)
{
    lcd_win((240-LOGO_W)/2+left,(240-LOGO_H)/2,width,LOGO_H);
    for (unsigned y=0; y<LOGO_H; ++y)
        for (unsigned x=left; x<left+width; ++x)
            lcd_px(logo_bits[(y/LOGO_SCALE)*LOGO_STRIDE+x/(8*LOGO_SCALE)] & (128u>>((x/LOGO_SCALE)%8)) ? ink : BLK);
    lcd_end();
}

// Called on the panel tick during the existing 1250 ms splash.
static unsigned startup_step(unsigned elapsed,unsigned previous)
{
    unsigned phase=elapsed/160;
    if (phase>7) phase=7;
    if (phase==previous) return phase;
    // Each Pono glyph spans three bitmap columns followed by one separator.
    if (previous<7) wordmark_strip(previous*4*LOGO_SCALE,3*LOGO_SCALE,YEL);
    if (phase<7) wordmark_strip(phase*4*LOGO_SCALE,3*LOGO_SCALE,WHT);
    leds_write((uint8_t)~(phase<7 ? 1u<<phase : 127u));
    return phase;
}

static void status_bar(int battery,int mode,unsigned clip,unsigned volume,uint32_t now)
{
    static unsigned last_volume=UINT32_MAX;
    static uint32_t volume_at, checked;
    static const char *last_title;
    static char last_middle[12], last_right[16];
    static int last_mode=-2;
    if (tap_mode || page==TUNER || page==SEQUENCE_VIEW) {
        if (tap_mode && ui_screen!=TAP_SCREEN) lcd_rect(0,0,240,24,BLK);
        last_title=0;
        last_middle[0]=last_right[0]=0;
        last_mode=-2;
        return;
    }
    if ((ui_screen==TUNER_SCREEN || ui_screen==SEQ_SCREEN) && !last_title) lcd_rect(0,0,240,24,BLK);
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
        last_middle[0]=0;
        last_mode=-2;
        last_title=title;
    }
    char middle[12]={0};
    char *end=slot_number(middle,llp_active);
    if (ui_unsaved || llp_active==LLP_TEMP) *end++='*';
    if (llp_has_working()) {*end++='/'; *end++='A'+llp_edit.scene;}
    *end=0;
    if (clip) memcpy(middle,"CLIP",5);
    if (memcmp(middle,last_middle,sizeof middle)) {
        ft_box(home ? 4 : 78,4,home ? 74 : 49,middle,&FT_SM,clip?RED:WHT,BLK,!home);
        memcpy(last_middle,middle,sizeof middle);
    }
    int ext=home && external_midi_ready();
    int mode_key=mode+(ext ? 256 : 0);
    if (mode_key!=last_mode) {
        char label[9]="DMA--";
        if (mode>=0) number(label+3,modes[mode].frames);
        ft_box(home ? 78 : 128,4,55,label,&FT_SM,UI_DIM,BLK,1);
        if (!home) lcd_rect(127,4,1,FT_SM.h,BLK);
        if (home) ft_box(133,4,50,ext ? "MIDI" : "",&FT_SM,YEL,BLK,1);
        last_mode=mode_key;
    }
    char right[16]="B --";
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
    } else if (battery>=0) {end=number(right+2,battery); memcpy(end,"%",2);}
    if (memcmp(right,last_right,sizeof right)) {
        ft_box(184,4,54,right,&FT_SM,UI_DIM,BLK,2);
        memcpy(last_right,right,sizeof right);
    }
}
