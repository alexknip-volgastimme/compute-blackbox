// SPDX-License-Identifier: GPL-3.0-only
// Feed the production foreground renderer a recording LCD, after the register
// model has recalled a populated LLP. Check incremental paint and panel gestures.
#undef lcd_rect
#undef lcd_text
static unsigned ui_pixels, ui_left,wx,wy,ww,position_in_window;
static int clock_display;
static uint16_t framebuffer[240][240],reference_frame[240][240];
static void turn_to_service(int target_service)
{
    assert(page==SETTINGS_GROUP);
    for (unsigned left=setup_count();setup_item(setup_cursor)->service!=target_service;--left) {
        assert(left>1);
        panel_turn(1);
    }
}

// Black Box SPI1 sends RGB565 at 20 MHz. Advance the register model during
// an open LCD transaction so ALNK can preempt a foreground paint.
static void lcd_transfer_time(unsigned pixels)
{
    if (!clock_display || !pixels) return;
    assert(irqs);
    uint32_t end=clock_ticks+((11u+2u*pixels)*8u*FM1_TICKS_PER_US)/20u;
    while ((int32_t)(end-fm1_ticks())>0) run_job();
}
static void lcd_rect(unsigned x,unsigned y,unsigned w,unsigned h,uint16_t color)
{
    assert(x+w<=240 && y+h<=240);
    lcd_transfer_time(w*h);
    ui_pixels+=w*h;
    for (unsigned j=0;j<h;++j)
        for (unsigned i=0;i<w;++i) framebuffer[y+j][x+i]=color;
}
static void lcd_win(unsigned x,unsigned y,unsigned w,unsigned h)
{
    assert(!ui_left && x+w<=240 && y+h<=240);
    wx=x; wy=y; ww=w; position_in_window=0; ui_left=w*h;
}
static void lcd_px(uint16_t c)
{
    assert(ui_left);
    framebuffer[wy+position_in_window/ww][wx+position_in_window%ww]=c;
    ++position_in_window; --ui_left; ++ui_pixels;
}
static void lcd_end(void) { assert(!ui_left); lcd_transfer_time(position_in_window); }
#define RED 0xf800
#include "../firmware/hardware/lcd_text.h"
#include "../firmware/hardware/lcd_value.h"
#define fm1_wdt_feed() ((void)0)
#include "../firmware/hardware/m8_ui.h"

// Complete the progressive scan at the same 10 ms cadence as the board.
static unsigned frame(unsigned ms,unsigned volume)
{
    unsigned worst=0;
    for (unsigned i=0;i<ROWS+(live_numbers && page==PLAY ? 3 : 0);++i) {
        unsigned before=ui_pixels;
        assert(ui_graphic(volume,0,0,ms+10*i));
        unsigned pixels=ui_pixels-before;
        if (pixels>worst) worst=pixels;
    }
    return worst;
}

// An incremental transition must leave the same pixels as a cold redraw.
static void check_frame(unsigned time,unsigned volume)
{
    memcpy(reference_frame,framebuffer,sizeof framebuffer);
    memset(framebuffer+24,0xa5,216*sizeof *framebuffer);
    ui_screen=0; frame(time,volume);
    assert(!memcmp(framebuffer,reference_frame,sizeof framebuffer));
}

static unsigned led_regs[6],led_edges,adc_channel,adc_starts,adc_aborts,adc_active;
static unsigned adc_ready=1, adc_value=570;
#define LEDS_PC(offset) led_regs[(offset)/4]
#define LEDS_WAIT() ((void)0)
#define LEDS_EDGE() (++led_edges)
static void fm1_adc_start(unsigned channel,unsigned config)
{ (void)config; assert(!adc_active); adc_active=1; adc_channel=channel; ++adc_starts; }
static unsigned fm1_adc_take(void)
{
    assert(adc_active && adc_ready);
    adc_active=0;
    return adc_channel==9 ? 706 : adc_channel==2 ? 512 : adc_value;
}
static void fm1_adc_abort(void) { assert(adc_active); adc_active=0; ++adc_aborts; }
#define FM1_ADC_CON_SDK 0
#define fm1_adc_done() adc_ready
#include "../firmware/hardware/m8_panel_io.h"

static void keys_at(unsigned keys,unsigned ms)
{
    usb_ms=ms;
    uint32_t t=ms*1000u*FM1_TICKS_PER_US;
    panel_display_state(panel_buttons(keys,t));
    panel_display_state(panel_buttons(keys,t));
}

static void double_home(void)
{
    keys_at(KEY_HOME,0); keys_at(0,40);
    keys_at(KEY_HOME,120); keys_at(0,160);
}

static void test_home_with_effects(void)
{
    assert(fx_live.enabled==15 && wet.active);
    // Recall a four-module preset with obsolete category assignments.
    int mode=store_pause_audio();
    memset(nor,0xff,sizeof nor);
    store_supported=1;
    assert(!store_mount() && !llp_mount());
    LlpPreset p={.scene_cc=80};
    llp_capture(&p);
    for (unsigned i=0;i<4;++i) {
        const uint8_t *image=fx_live.slot[i]->image;
        assert(!store_change(p.slot[i].id,image,fx_u32(image+8),0));
        assert(!slot_buttons(&p.slot[i]));
        p.slot[i].reserved[1]=0x80|(1u<<(3-i)); // Old category mask, no provenance.
    }
    p.enabled[0]&=~4u; // MISTRESS is present but bypassed
    assert(!llp_write(0,0,&p));
    store_resume_audio(mode);
    assert(!llp_apply(0));
    panel_default_page();
    assert(page==CHAIN_VIEW && chain_cursor==CH_TITLE);
    frame(0,50);
    // The selected title blends the yellow default into the dark background.
    assert(glass[0][2].fg==WHT && glass[0][2].bg==0x2102 && glass[0][1].bg==chain_color());
    assert(!glass[4][0].text[0] && glass[4][0].bg==BLK);
    unsigned writes=mutations;
    panel_push(); assert(page==LLP_VIEW && llp_field==LLP_SAVE);
    panel_push(); assert(page==CHAIN_VIEW && writes==mutations);
    panel_turn(1); assert(chain_cursor==0);
    panel_turn(-1); panel_turn(-1); assert(chain_cursor==CH_INPUT);
    unsigned gate_enabled=gate.enabled;
    gate.enabled=0; frame(10,50);
    assert(!strcmp(glass[4][0].text,"Smart Gate") && !strcmp(glass[1][1].text,"Gate OFF"));
    gate.enabled=1; panel_dirty=1; frame(20,50); assert(!strcmp(glass[1][1].text,"Gate ON"));
    gate.enabled=gate_enabled;
    panel_push(); assert(page==SETTINGS && service==GATE_SERVICE && field==GATE_LEARN && !in_setup);
    frame(30,50);
    assert(!strcmp(glass[0][0].text,"SMART GATE") && glass[1][0].bg==UI_CARD);
    for (unsigned f=GATE_LEARN; f<=RELEASE; ++f)
        assert(!strcmp(glass[f+1][0].text,fields[f]));
    panel_turn(-1); assert(field==RELEASE);
    panel_push(); assert(page==EDIT_VALUE);
    frame(100,50);
    assert(glass[5][1].fg==YEL && !strcmp(glass[1][0].text,"LEARN"));
    chain_panel_back(); assert(page==SETTINGS && field==RELEASE);
    panel_turn(1); assert(field==GATE_LEARN);
    unsigned threshold=gate.threshold;
    panel_push();
    assert(gate_listening && page==SETTINGS && !strcmp(panel_value(),"LISTENING..."));
    frame(170,50);
    assert(!strcmp(glass[1][1].text,"LISTENING...") && ft_width(&FT_SM,glass[1][1].text)<=106);
    gate_started=fm1_ticks()-3000001u*FM1_TICKS_PER_US;
    panel_gate_service();
    assert(!gate_listening && gate.threshold==threshold);
    chain_panel_back(); assert(page==CHAIN_VIEW && chain_cursor==CH_INPUT);
    static const unsigned shortcuts[]={KEY_FX,KEY_AMP,KEY_MOD,KEY_DLY,KEY_REV,KEY_CAB};
    for (unsigned i=0;i<6;++i) {
        keys_at(shortcuts[i],i*100); keys_at(0,i*100+40);
        if (i<4) assert(page==FX_VIEW && fx_selected==i);
        else assert(page==DIRECT_VIEW && direct_level==DIRECT_EMPTY);
    }
    assert(fx_live.enabled==11);
    panel_shortcut(1); // AMP is open. FX navigates to its assigned drive.
    keys_at(KEY_FX,620); keys_at(0,660);
    assert(fx_selected==0 && fx_live.enabled==11);
    keys_at(KEY_FX,940); keys_at(0,980); assert(fx_selected==0);
    keys_at(KEY_MOD,1060); keys_at(0,1100); assert(fx_selected==2 && !(fx_live.enabled&4));
    keys_at(KEY_MOD,1200); keys_at(KEY_MOD,1900); assert(fx_live.enabled==11);
    keys_at(0,1925); assert(fx_selected==2 && fx_live.enabled==15);
    shortcut_hold(2,2); assert(fx_live.enabled==11);
    shortcut_tap(5); assert(page==DIRECT_VIEW && direct_level==DIRECT_EMPTY && direct_slot==4);
    panel_push(); assert(direct_level==DIRECT_ADD && add_candidate(direct_choice));
    assert(add_candidate(LLFX_CAT_DRV) && add_candidate(LLFX_CAT_MOD));
    shortcut_tap(1); assert(fx_selected==1);
    for (unsigned i=0;i<6;++i) {
        unsigned t=3000+1700*i;
        panel_home();
        keys_at(shortcuts[i],t); keys_at(shortcuts[i],t+699);
        assert(page==CHAIN_VIEW);
        keys_at(shortcuts[i],t+700);
        if (i<4) {
            assert(page==CHAIN_VIEW && !mod_replace_preview && fx_live.enabled==11);
            keys_at(shortcuts[i],t+1399);
            assert(page==CHAIN_VIEW && !mod_replace_preview);
            keys_at(shortcuts[i],t+1400);
            if (shortcuts[i]==KEY_MOD) {
                frame(t+1401,50); assert(!strcmp(glass[0][0].text,"REPLACE FX"));
            } else assert(page==DIRECT_VIEW && direct_level==DIRECT_REPLACE);
        }
        keys_at(0,t+1425);
        if (i<4) assert(page==DIRECT_VIEW && direct_level==DIRECT_REPLACE && direct_slot==i);
        else assert(page==DIRECT_VIEW && direct_level==DIRECT_EMPTY);
        assert(fx_live.enabled==11);
    }
    panel_effect_open(0);
    keys_at(KEY_FX,13500); keys_at(KEY_FX,14199); assert(fx_live.enabled==11);
    keys_at(KEY_FX,14200); assert(fx_live.enabled==10);
    keys_at(KEY_FX,14899); assert(page==FX_VIEW && fx_live.enabled==10);
    keys_at(KEY_FX,14900);
    assert(page==DIRECT_VIEW && direct_level==DIRECT_REPLACE && direct_slot==0 && picking_category);
    keys_at(KEY_FX,15400); keys_at(0,15420);
    assert(page==DIRECT_VIEW && direct_level==DIRECT_REPLACE && fx_live.enabled==10);
    chain_panel_back();
    assert(page==FX_VIEW && fx_selected==0 && fx_live.enabled==10);
    keys_at(KEY_FX,15500); keys_at(KEY_FX,16200); keys_at(0,16220);
    assert(page==FX_VIEW && fx_live.enabled==11);
    panel_home();
    keys_at(KEY_MOD,16400); keys_at(KEY_MOD,17800); assert(mod_replace_preview);
    assert(panel_shift(KEY_MOD,1));
    keys_at(0,17840); assert(page==CHAIN_VIEW && !mod_replace_preview);
    shortcut_tap(2); shortcut_tap(2);
    assert(page==FX_VIEW && fx_selected==2);
    keys_at(KEY_MOD,18000); keys_at(KEY_MOD,19399);
    assert(fx_live.enabled==11 && !mod_replace_preview);
    keys_at(KEY_MOD,19400);
    assert(fx_live.enabled==11 && mod_replace_preview && mod_replace_slot==2);
    keys_at(0,19920);
    assert(page==DIRECT_VIEW && direct_level==DIRECT_REPLACE && direct_slot==2 && fx_live.enabled==15);
    chain_panel_back();
    assert(page==FX_VIEW && fx_selected==2 && !mod_replace_preview);
    assert(!fx_toggle(2));
    keys_at(KEY_FX,20000);
    assert(!llp_apply(0));
    keys_at(0,20900); assert(fx_live.enabled==11); // cancelled, even on same-address recall
    panel_effect_open(0);
    keys_at(KEY_FX,21000); keys_at(KEY_FX,21700); assert(fx_live.enabled==10);
    assert(!llp_apply(0));
    keys_at(KEY_FX,22400); keys_at(0,22420);
    assert(page!=DIRECT_VIEW && fx_live.enabled==11); // recall also cancels the second stage
    // Compose active-low LED output from the current scene across both lanes.
    {
        LlpPreset saved=llp_edit;
        FxInstance *slots[4];
        unsigned cats[4], old_page=page, old_key=direct_key, old_selected=fx_selected;
        for (unsigned i=0;i<4;i++) {
            slots[i]=fx_live.slot[i]; cats[i]=slots[i]->category;
            slot_set_buttons(llp_edit.slot+i,0);
        }
        llp_edit.parallel=1; llp_edit.pre=0; llp_edit.mid=1; llp_edit.end=3;
        for (unsigned key=0; key<BUTTON_NONE; ++key) {
            unsigned cat=0, bit=2u<<key;
            while (cat<LLFX_CAT_COUNT && llfx_categories[cat].button!=key) ++cat;
            assert(cat<LLFX_CAT_COUNT);
            for (unsigned i=0;i<3;i++) slots[i]->category=cat;
            for (unsigned m=0;m<8;m++) {
                fx_live.enabled=m;
                page=CHAIN_VIEW; panel_dirty=1; panel_lights(0);
                assert(!(leds_byte&bit)==!!m);
                page=PLAY; panel_lights(0); assert(!(leds_byte&bit)==!!m);
                direct_key=key;
                for (fx_selected=0;fx_selected<3;fx_selected++) {
                    page=FX_VIEW; panel_lights(0);
                    assert(!(leds_byte&bit)==!!(m&(1u<<fx_selected)));
                    page=FX_EDIT; panel_lights(0);
                    assert(!(leds_byte&bit)==!!(m&(1u<<fx_selected)));
                }
                page=CHAIN_VIEW; panel_lights(0); assert(!(leds_byte&bit)==!!m);
                slot_set_buttons(llp_edit.slot,1u<<key);
                panel_lights(0); assert(!(leds_byte&bit)==!!(m&1));
                slot_set_buttons(llp_edit.slot,0);
            }
            fx_live.enabled=4; fx_live.slot[2]=NULL;
            panel_lights(0); assert(leds_byte&bit);
            fx_live.slot[2]=slots[2];
        }
        for (unsigned i=0;i<4;i++) slots[i]->category=cats[i];
        llp_edit=saved; fx_live.enabled=11; page=old_page; direct_key=old_key; fx_selected=old_selected;
    }
    // Redirect DLY to a bypassed slot while slot 4 remains on.
    page=EDIT_VALUE; button_index=3; button_target=3; button_assign_push();
    panel_lights(10000);
    assert((leds_byte&16) && (leds_byte&8));
    llp_edit.enabled[1]=fx_live.enabled|4u;
    assert(!llp_scene(1));
    panel_lights(10050); assert(!(leds_byte&16) && !(leds_byte&8));
    assert(!llp_scene(0));
    panel_effect_open(0);
    keys_at(KEY_DLY,10100); keys_at(0,10140);
    assert(page==FX_VIEW && fx_selected==2 && !(fx_live.enabled&4));
    keys_at(KEY_DLY,10420); keys_at(KEY_DLY,11120); keys_at(0,11150);
    assert(fx_selected==2 && (fx_live.enabled&4));
    panel_lights(11200); assert(!(leds_byte&16));
    assert(!llp_apply(0));
    assert(assigned_slot(3)<0 && shortcut_slot(3)==3);
    assert(!fx_toggle(2));
    puts("PASS category recall, bypass, scene LEDs and manual priority");
    for (unsigned i=0;i<2;++i) {
        assert(!set_latency(i ? DMA48_8 : DMA48_16,80));
        chain_panel_open();
        clock_display=1;
        unsigned start=2000+500*i, prev=opens, faults=dma.stats->faults;
        frame(start,51);
        unsigned transfers=dma.stats->transfers;
        double_home();
        frame(start+100,51);
        clock_display=0;
        assert(page==LLP_VIEW && dma.stats->transfers>transfers && dma.stats->faults==faults && opens==prev);
        printf("PASS CHAIN/HOME with Gate + KENTAUR + RITMIK + MISTRESS + CPU1 Delay at DMA%u\n",dma.mode->frames);
    }
    unsigned bytes=read_file("web/modules/pedal-effects-v1/orange-squeezer.llfx",fx_transfer,sizeof fx_transfer);
    assert(!fx_install(fx_transfer,bytes,4,0));
    panel_effect_open(4);
    unsigned mask=fx_live.enabled;
    // A long press must target this instance, even on a sparse scan.
    keys_at(KEY_FX,12400); keys_at(0,13800);
    assert(page==DIRECT_VIEW && direct_level==DIRECT_REPLACE && direct_slot==4);
    assert(fx_live.enabled==(mask^16));
    chain_panel_back();
    assert(!fx_toggle(4));
    keys_at(KEY_AMP,14000); keys_at(0,14040);
    assert(page==FX_VIEW && fx_selected==1 && fx_live.enabled==mask);
    // Assign an empty position through Settings, save, then add directly.
    page=SETTINGS; button_index=0; button_assign_push();
    assert(!button_target);
    button_assign_turn(-1); assert(button_target==16);
    button_assign_push();
    assert(!llp_save(0,0) && !llp_apply(0) && shortcut_slot(0)==15);
    panel_home(); shortcut_tap(0);
    assert(direct_level==DIRECT_EMPTY && direct_slot==15);
    panel_push();
    while (direct_choice!=LLFX_CAT_DRV) panel_turn(1);
    panel_push(); panel_push();
    assert(fx_live.slot[15] && fx_selected==15 && !fx_live.slot[5]);
    shortcut_tap(0); assert(fx_selected==15);
    assert(!chain_move(15,6) && shortcut_slot(0)==6);
    assert(!llp_save(0,0) && !llp_apply(0) && shortcut_slot(0)==6);
    page=EDIT_VALUE; button_index=0; button_target=0; button_assign_push();
    assert(shortcut_slot(0)==0 && assigned_slot(0)<0);
    assert(!chain_remove(6));
    FxInstance *first=fx_live.slot[0];
    assert(!chain_move(0,1) && fx_live.slot[1]==first);
    panel_home(); shortcut_tap(0); assert(fx_selected==1 && fx_live.slot[1]==first);
    assert(!chain_remove(4) && !chain_add(0,4)); panel_home(); shortcut_tap(0);
    shortcut_tap(0); assert(fx_selected==4); // two copies keep separate identities
    shortcut_tap(0); assert(fx_selected==1);
    shortcut_tap(1); assert(fx_selected==0);
    assert(!chain_remove(0));
    panel_home(); shortcut_tap(1); assert(page==DIRECT_VIEW && direct_level==DIRECT_EMPTY);
    panel_lights(14500); assert(leds_byte&4);
    panel_push(); assert(direct_choice==LLFX_CAT_AMP);
    panel_push(); panel_push();
    assert(fx_selected==2 && fx_live.slot[2] && !fx_live.slot[0]);
    shortcut_tap(5); assert(direct_level==DIRECT_EMPTY && direct_slot==6);
    keys_at(ROM_KEYS,15000);
    assert(!panel_buttons(ROM_KEYS,16999u*1000u*FM1_TICKS_PER_US));
    assert(panel_buttons(ROM_KEYS,17000u*1000u*FM1_TICKS_PER_US));
    keys_at(0,17010);
    puts("PASS repeated category, instance move/remove, empty CAB, manual slots 16/7 and reset");
    assert(!set_latency(-1,80));
}

#define fm1_adc_read(ch) (620)
static unsigned ui_sound_checks;
#define sound_changed() (++ui_sound_checks,sound_changed())
#include "../firmware/hardware/m8_screen.h"
#undef sound_changed

static void test_tuner_screen(void)
{
    panel_open_tuner();
    assert(tuning);
    tuner.note=69; tuner.cents=0;
    memset(framebuffer,0xa5,sizeof framebuffer);
    for (unsigned i=0;i<2;++i) {
        status_bar(80,DMA48_8,1,50,100);
        assert(frame(100,50)<=12000);
    }
    assert(framebuffer[169][120]==GRN && framebuffer[4][4]==BLK);
    ui_pixels=0;
    frame(300,50);
    assert(!ui_pixels);
    tuner.cents=24;
    frame(400,50);
    assert(framebuffer[169][168]==YEL && framebuffer[169][120]==WHT);
    ui_pixels=0;
    tuner.cents=25;
    frame(500,50);
    assert(ui_pixels<9000);
    tuner.note=70;
    frame(600,50);
    tuner.note=-1;
    frame(700,50);
    assert(framebuffer[169][170]==UI_DIM && framebuffer[169][120]==WHT);
    panel_home();
    status_bar(80,DMA48_8,0,50,800);
    frame(800,50);
    assert(ui_screen!=TUNER_SCREEN);
}

static void para_detent(unsigned contacts)
{
    static const unsigned quadrature[]={1,3,2,0};
    FM1_PR(FM1_PH,FM1_IN)=idle_ph^contacts;
    enc_last=enc_partial=0;
    for (unsigned i=0;i<4;++i) {
        FM1_PR(FM1_PC,FM1_IN)=quadrature[i];
        panel_encoder_tick();
    }
}

static void test_para_shift(void)
{
    panel_effect_open(0);
    keys_at(KEY_PUSH,100);
    keys_at(0,219);
    assert(page==FX_EDIT);
    keys_at(KEY_PUSH,300);
    keys_at(KEY_PUSH,499); assert(!panel_shift(KEY_PUSH,0));
    keys_at(KEY_PUSH,500); assert(panel_shift(KEY_PUSH,0));
    keys_at(0,500); assert(page==FX_VIEW);
    keys_at(KEY_PUSH,600);
    keys_at(KEY_PUSH,1299);
    keys_at(0,1299); assert(page==FX_EDIT);
    keys_at(KEY_PUSH,1300);
    keys_at(KEY_PUSH,2000); assert(page==FX_EDIT);
    keys_at(0,2000); assert(page==DIRECT_VIEW && direct_level==DIRECT_MANAGE);
    chain_panel_back();
    assert(page==FX_EDIT);
    chain_panel_back();
    assert(page==FX_VIEW);

    // TIMER5 sees the detent before the first debounced PARA sample.
    panel_push();
    unsigned begin=encoder_write;
    para_detent(1u<<6);
    assert(para_used && encoder_write==begin+1 && encoder_events[begin%ENC_QUEUE]==1+ENC_PARA);
    encoder_read=encoder_write;
    keys_at(KEY_PUSH,2100);
    FM1_PR(FM1_PH,FM1_IN)=idle_ph;
    unsigned current=page;
    keys_at(0,2850); assert(page==current && !para_used);

    // PARA first, MIDI learn before 200 ms, both release orders.
    for (unsigned i=0;i<2;++i) {
        unsigned t=3000+i*1000;
        keys_at(KEY_PUSH,t);
        keys_at(KEY_PUSH|KEY_MOD,t+20);
        assert(llp_learning && panel_shift(KEY_PUSH|KEY_MOD,0));
        unsigned left=i ? KEY_MOD : KEY_PUSH;
        keys_at(left,t+50);
        assert(panel_shift(left,0));
        keys_at(0,t+800);
        assert(page==current && !panel_shift(0,0) && !para_used && !mod_used);
        llp_learning=0;
    }

    chain_panel_open();
    unsigned mask=fx_live.enabled;
    keys_at(KEY_PUSH,5000); keys_at(0,5250);
    assert(chain_level==CH_BLOCKS && fx_live.enabled==(mask^1));
    keys_at(KEY_PUSH,5300); keys_at(0,5340);
    assert(fx_live.enabled==mask);
    keys_at(KEY_PUSH,5400); keys_at(KEY_PUSH,6100);
    assert(chain_level==CH_BLOCKS); keys_at(0,6100);
    assert(chain_level==CH_ACTION);

    page=SETTINGS_HUB; setup_group=PRESET_GROUP;
    // Bounce on both edges and vary another contact between stable PARA samples.
    uint32_t t=6200000u*FM1_TICKS_PER_US;
    panel_buttons(KEY_PUSH,t); panel_buttons(0,t);
    assert(page==SETTINGS_HUB);
    panel_buttons(KEY_PUSH,t); panel_buttons(KEY_PUSH|KEY_MOD,t);
    panel_buttons(0,t+1000); panel_buttons(KEY_PUSH,t+2000);
    panel_buttons(0,t+3000); panel_buttons(KEY_MOD,t+4000);
    assert(page==SETTINGS_GROUP && !para_used && !para_shift);
    keys_at(0,6350);
    assert(page==SETTINGS_GROUP);
    page=SETTINGS_HUB;
    keys_at(KEY_PUSH,6400); keys_at(0,7100); assert(page==SETTINGS_HUB);
    keys_at(KEY_PUSH,7200); keys_at(0,7240); assert(page==SETTINGS_GROUP);

    page=LLP_VIEW; llp_field=LLP_NAME; llp_editing=1;
    keys_at(KEY_PUSH,7300); keys_at(KEY_PUSH,8000); assert(name_is_open());
    keys_at(0,8000); assert(!name_is_open());
    panel_home();
    // A held detent edits inline, even if the contact opens before polling.
    panel_effect_open(0);
    FxInstance *inst=fx_live.slot[0];
    FxControl range=fx_view_control(inst,0);
    unsigned original=fx_get(inst,0);
    fx_put(inst->image,inst->value,0,range.min);
    keys_at(KEY_PUSH,8100);
    para_detent(1u<<6);
    FM1_PR(FM1_PH,FM1_IN)=idle_ph;
    FM1_PR(FM1_PA,FM1_IN)=idle_pa;
    panel_poll();
    keys_at(0,8900);
    assert(page==FX_VIEW && fx_field==0 && !para_used);
    assert(fx_get(inst,0)==range.min+range.step);
    frame(8900,50);
    assert(glass[2][0].bg==UI_CARD);
    para_detent(0);
    panel_poll();
    assert(page==FX_VIEW && fx_field!=0 && fx_get(inst,0)==range.min+range.step);

    // Holding and turning on the scene bypass row leaves the cursor and mask alone.
    fx_field=inst->image[32];
    unsigned enabled=fx_live.enabled;
    panel_adjust(1,ENC_PARA);
    assert(page==FX_VIEW && fx_field==inst->image[32] && fx_live.enabled==enabled);
    fx_put(inst->image,inst->value,0,original);
    panel_home();
    puts("PASS PARA click, immediate SHIFT, shared contacts, MIDI learn and LONG on release");
}

static void test_library_categories(void)
{
    StoreDirectory saved=library;
    static const char entries[][20]={
        "STUDIO\0CMP", "MISTRESS\0MOD", "Z PITCH\0PITCH", "COMPUTRESSOR\0COMP", "A PITCH\0PIT", "Test Drive\0DRV"
    };
    memset(library.entries,0,sizeof library.entries);
    for (unsigned i=0;i<sizeof entries/sizeof *entries;++i) {
        library.entries[i].id=i+1;
        memcpy(library.entries[i].name,entries[i],sizeof entries[i]);
    }
    ++library.revision;
    direct_key=0;
    direct_library(DIRECT_ADD);
    unsigned expected[]={LLFX_CAT_CMP,LLFX_CAT_DRV,LLFX_CAT_PIT,LLFX_CAT_MOD};
    for (unsigned i=0;i<sizeof expected/sizeof *expected;++i) {
        assert(add_candidate(direct_choice) && direct_choice==expected[i]);
        frame(3800+100*i,50);
        assert(!strcmp(glass[3][0].text,llfx_categories[expected[i]].name));
        assert(ft_width(&FT_SM,glass[3][0].text)<228);
        panel_turn(1);
    }
    assert(direct_choice==LLFX_CAT_CMP);
    panel_push();
    assert(!picking_category && !strcmp((const char *)library.entries[panel_index.modules[direct_choice]].name,"COMPUTRESSOR"));
    panel_turn(1);
    assert(!strcmp((const char *)library.entries[panel_index.modules[direct_choice]].name,"STUDIO"));
    panel_turn(1);
    assert(panel_index.modules[direct_choice]==3);
    chain_panel_back();
    assert(picking_category && direct_choice==LLFX_CAT_CMP);
    panel_turn(1); panel_turn(1); panel_push();
    assert(!picking_category && panel_index.modules[direct_choice]==4);
    panel_turn(1);
    assert(panel_index.modules[direct_choice]==2);
    direct_key=2;
    direct_library(DIRECT_ADD);
    assert(add_candidate(LLFX_CAT_MOD) && add_candidate(LLFX_CAT_DRV));
    while (direct_choice!=LLFX_CAT_DRV) panel_turn(-1);
    panel_push();
    frame(4400,50);
    assert(!picking_category && panel_index.modules[direct_choice]==5);
    assert(!strcmp(glass[3][0].text,"TEST DRIVE"));
    assert(ft_width(&FT_SM,llfx_categories[LLFX_CAT_MOD].name)<98);
    library=saved;
    panel_home();
    puts("PASS canonical category aliases, LCD labels, category order and alphabetical picker");
}

static void test_direct_access(void)
{
    unsigned saved=llp_active;
    slot_set_buttons(&llp_edit.slot[0],1u<<2); // MOD explicitly assigned to a drive
    slot_set_buttons(&llp_edit.slot[4],1u<<5); // CAB targets empty slot 5
    if (!(fx_live.enabled&1)) assert(!fx_toggle(0));
    if (fx_live.enabled&2) assert(!fx_toggle(1));
    llp_missing|=1u<<3; // unresolved slot between the chain and the first free position
    llp_edit.slot[3].id=42;
    assert(!store_edit(fx_u32(mistress_file+12),mistress_file,mistress_size,0));
    unsigned library_revision=library.revision;
    // Each empty hardware shortcut supplies its own color, including FX/Drive.
    static const uint16_t accents[]={0xf647,0xec47,0x077f,0xe79f,0x0637,0xb44b};
    for (unsigned i=0;i<BUTTON_NONE;++i) {
        direct_key=i; direct_page(DIRECT_EMPTY); frame(3900,50);
        assert(!strcmp(glass[1][0].text,button_names[i]) && framebuffer[row_y[3]][0]==accents[i]);
    }
    panel_home(); // Leave the palette fixture before the first physical shortcut.
    keys_at(KEY_CAB,4000); keys_at(0,4040);
    assert(page==DIRECT_VIEW && direct_level==DIRECT_EMPTY);
    frame(4100,50); assert(!strcmp(glass[3][0].text,"+ ADD LLFX"));
    keys_at(KEY_PUSH,4100); keys_at(0,4150);
    assert(direct_level==DIRECT_ADD);
    while (direct_choice!=LLFX_CAT_DRV) panel_turn(1);
    panel_push(); assert(!picking_category);
    frame(4170,50); assert(glass[3][0].bg==accents[0]); // drive selected from CAB
    keys_at(KEY_PUSH,4200); keys_at(0,4240);
    assert(page==FX_VIEW && fx_selected==4 && assigned_slot(5)==4 && !fx_live.slot[3]);
    assert(!fx_toggle(4));
    panel_lights(4250);
    assert((leds_byte&64) && !(leds_byte&8) && !(leds_byte&2));
    unsigned enabled=fx_live.enabled;
    keys_at(KEY_FX,4300); keys_at(KEY_FX,5010); keys_at(0,5040);
    assert(page==FX_VIEW && fx_selected==4 && fx_live.enabled==(enabled^16));
    assert(!fx_toggle(4));
    shortcut_tap(0); assert(fx_selected==0);
    keys_at(KEY_FX,5050); keys_at(0,5090);
    assert(fx_selected==1 && !(fx_live.enabled&2)); // same key cycles through bypassed instances
    keys_at(KEY_CAB,5150); keys_at(0,5190);
    assert(fx_selected==4 && fx_live.enabled==enabled);
    chain_panel_open();
    assert(chain_cursor==4 && shortcut_slot(0)==0 && shortcut_slot(2)==0);
    keys_at(KEY_CAB,5200); keys_at(KEY_CAB,6600); keys_at(0,6620);
    assert(page==DIRECT_VIEW && direct_level==DIRECT_REPLACE && direct_slot==4 && picking_category);
    chain_panel_back();
    assert(fx_selected==4 && chain_cursor==4 && !(fx_live.enabled&16));
    // MOD remains Shift even if PARA arrives after the hold threshold.
    keys_at(KEY_MOD,5600); keys_at(KEY_MOD,6300); assert(!mod_replace_preview);
    keys_at(KEY_MOD|KEY_PUSH,6350); keys_at(KEY_MOD,6380); keys_at(0,6400);
    assert(llp_learning && page==FX_VIEW && !mod_replace_preview && fx_live.enabled==enabled);
    llp_learning=0;

    keys_at(KEY_CAB,6500); keys_at(0,6540);
    assert(page==FX_VIEW && fx_selected==4 && fx_live.enabled==enabled);
    keys_at(KEY_CAB,6700); keys_at(0,6740);
    assert(page==FX_VIEW && fx_selected==4 && fx_live.enabled==enabled);
    for (int active=1;active>=0;--active) {
        if (!!(fx_live.enabled&16)!=active) assert(!fx_toggle(4));
        panel_effect_open(4);
        unsigned t=7000+(1-active)*1000;
        keys_at(KEY_PUSH,t); keys_at(KEY_PUSH,t+700); keys_at(0,t+730);
        assert(page==DIRECT_VIEW && direct_level==DIRECT_MANAGE && direct_slot==4);
        assert(!!(fx_live.enabled&16)==active);
    }
    assert(page==DIRECT_VIEW && direct_level==DIRECT_MANAGE && !direct_action);
    frame(8100,50); assert(!strcmp(glass[2][0].text,"REPLACE FX"));
    panel_turn(-1);
    frame(8130,50);
    assert(!strcmp(glass[4][0].text,"PRESET") && !strcmp(glass[5][0].text,"BACK") && glass[5][0].bg==YEL);
    FxInstance *managed=fx_live.slot[4];
    unsigned mask_before_back=fx_live.enabled;
    keys_at(KEY_PUSH,8140); keys_at(0,8170);
    assert(page==FX_VIEW && fx_selected==4);
    assert(fx_live.slot[4]==managed && fx_live.enabled==mask_before_back && library.revision==library_revision);
    keys_at(KEY_CAB,9200); keys_at(KEY_CAB,9910); keys_at(0,9940);
    assert(page==FX_VIEW && fx_selected==4 && fx_live.slot[4]==managed && fx_live.enabled==(mask_before_back^16));
    assert(!fx_toggle(4));
    chain_panel_open();
    chain_panel_push();
    chain_field=CH_REPLACE;
    chain_panel_push();
    assert(page==DIRECT_VIEW && direct_level==DIRECT_REPLACE && direct_slot==4 && picking_category);
    llp_edit.midi[6]=(LlpMapping){1,63,4,0};
    llp_edit.midi[7]=(LlpMapping){1,67,4,LLP_BYPASS_CONTROL};
    llp_edit.enabled[(llp_edit.scene+1)%4]|=16;
    llp_capture(&llp_edit);
    uint16_t scenes[4]; memcpy(scenes,llp_edit.enabled,sizeof scenes);
    assert(direct_level==DIRECT_REPLACE);
    while (direct_choice!=LLFX_CAT_MOD) panel_turn(1);
    panel_push(); assert(!picking_category);
    chain_panel_back(); assert(picking_category && direct_choice==LLFX_CAT_MOD);
    panel_push(); panel_push();
    assert(page==CONFIRM_VIEW && confirm_choice==1 && slot_id(4)!=fx_u32(mistress_file+12));
    panel_turn(-1); assert(!confirm_choice);
    panel_push(); assert(page==DIRECT_VIEW && !picking_category && fx_live.slot[4]==managed);
    panel_push(); assert(confirm_choice==1);
    panel_push();
    assert(page==FX_VIEW && fx_selected==4 && chain_cursor==4 && slot_id(4)==fx_u32(mistress_file+12));
    scenes[llp_edit.scene]|=16; // Pedal Replace enables only the working scene.
    assert(assigned_slot(5)==4 && !memcmp(scenes,llp_edit.enabled,sizeof scenes) && (fx_live.enabled&16));
    assert(!llp_edit.midi[6].used && llp_edit.midi[7].used);
    keys_at(KEY_PUSH,9820); keys_at(KEY_PUSH,10530); keys_at(0,10560);
    panel_turn(1); panel_push();
    assert(page==CONFIRM_VIEW && !confirm_choice && fx_live.slot[4]);
    panel_turn(1); panel_push();
    assert(page==CHAIN_VIEW && !fx_live.slot[4] && assigned_slot(5)<0);
    assert(!llp_edit.midi[7].used && library.revision==library_revision);
    for (unsigned s=0;s<4;++s) assert(!(llp_edit.enabled[s]&16));
    assert(!llp_apply(saved));
    // Both choices use the real Settings screen and survive reading Flash at boot.
    for (unsigned i=0;i<2;++i) {
        keys_at(KEY_HOME,11000+i*1100); keys_at(KEY_HOME,11720+i*1100); keys_at(0,11760+i*1100);
        panel_turn(1); panel_push();
        turn_to_service(DEFAULT_PAGE_SERVICE);
        panel_push();
        assert(page==EDIT_VALUE && service==DEFAULT_PAGE_SERVICE);
        panel_turn(1); panel_push();
        unsigned live=i==0;
        assert(live_mode==live && page==(live ? PLAY:CHAIN_VIEW));
        live_mode=default_live=!live;
        int mode=store_pause_audio();
        prefs_load();
        store_resume_audio(mode);
        panel_default_page();
        assert(live_mode==live && page==(live ? PLAY:CHAIN_VIEW) && logo_enabled);
    }
    puts("PASS direct FX add, bound/bypassed access, repeated taps, replace/remove, preserved library and default Chain/Live recall");
}

static void test_preset_review(void)
{
    unsigned preset=llp_active;
    assert(!llp_apply(preset) && fx_live.slot[0] && !sound_changed());
    live_mode=0;
    panel_home();
    status_bar(78,DMA48_8,0,50,100);
    frame(100,50);
    assert(!ui_unsaved && framebuffer[11][187]==BLK);
    ui_sound_checks=0;
    for (unsigned ms=160;ms<=1150;ms+=10) status_bar(78,DMA48_8,0,50,ms);
    assert(!ui_sound_checks);
    // A publish without panel_dirty, followed by a panel action before 200 ms.
    assert(!fx_toggle(0) && !panel_dirty);
    status_bar(78,DMA48_8,0,50,1300);
    assert(ui_sound_checks==1 && ui_unsaved && framebuffer[11][187]==RED);
    assert(!fx_toggle(0));
    panel_turn(1);
    status_bar(78,DMA48_8,0,50,1310);
    assert(ui_sound_checks==2 && !ui_unsaved && framebuffer[11][187]==BLK);
    frame(1310,50);
    // An unassigned working chain can still have unsaved edits.
    llp_active=-1;
    status_bar(78,DMA48_8,0,50,1510);
    assert(ui_sound_checks==3 && !ui_unsaved);
    llp_active=preset;
    puts("PASS idle CHAIN status, unassigned chain, publish and immediate dirty dot");
    unsigned old=fx_get(fx_live.slot[0],0);
    FxControl range=fx_control(fx_live.slot[0]->image,0);
    unsigned changed=old==range.max ? old-range.step : old+range.step;
    uint8_t gain[]={0,0,changed,changed>>8};
    unsigned scene=llp_edit.scene;
    assert(!llp_scene((scene+1)%4) && !sound_changed());
    assert(!fx_toggle(0) && sound_changed());
    assert(!llp_scene(scene) && sound_changed());
    assert(!llp_scene((scene+1)%4) && !fx_toggle(0) && !sound_changed());
    assert(!llp_scene(scene));

    live_mode=1; panel_home();
    panel_turn(1); assert(live_target);
    uint8_t edit[15]={ED_EDIT,1,0,0,0,ED_PARAM,128}, reply[128];
    unsigned size;
    uint32_t rev=editor_revision();
    memcpy(edit+7,&rev,4); memcpy(edit+11,gain,sizeof gain);
    assert(!editor_exchange(edit,sizeof edit,reply,&size) && sound_changed() && !live_target);
    unsigned writes=mutations,opened=opens;
    panel_turn(1); live_service(live_turned+150000u*FM1_TICKS_PER_US);
    assert(page==CONFIRM_VIEW && confirm_save && !live_target);
    panel_push(); assert(page==PLAY && llp_active==(int)preset);
    panel_push(); assert(page==LIVE_BANK);
    panel_turn(1);
    for (unsigned i=0;i<10;++i) panel_turn(1);
    unsigned destination=llp_value;
    assert(destination!=preset && page==LIVE_BANK);
    assert(llp_active==(int)preset && fx_get(fx_live.slot[0],0)==changed && mutations==writes && opens==opened);
    panel_push(); assert(page==CONFIRM_VIEW && confirm_save && !confirm_choice);
    keys_at(FOOT_UP,14000); keys_at(0,14050);
    panel_push(); // Cancel
    assert(page==LIVE_BANK && llp_active==(int)preset && llp_value==destination);
    assert(fx_get(fx_live.slot[0],0)==changed && mutations==writes && opens==opened);

    panel_push(); panel_turn(-1); assert(confirm_choice==2);
    panel_push(); assert(llp_active==(int)destination && !sound_changed());
    assert(!llp_apply(preset) && fx_get(fx_live.slot[0],0)==old);
    live_mode=0; panel_home();
    assert(!editor_action(ED_PARAM,gain,sizeof gain));
    keys_at(FOOT_UP,15000); keys_at(0,15050);
    assert(page==CONFIRM_VIEW && confirm_save && !confirm_choice);
    panel_turn(1);
    // A failed save must keep the playing preset and allow a retry.
    int supported=store_supported;
    store_supported=0;
    assert(confirm_push()==FX_IO && page==CONFIRM_VIEW && sound_changed() && llp_active==(int)preset);
    store_supported=supported;
    panel_push(); assert(llp_active!=(int)preset && !sound_changed());
    assert(!llp_apply(preset) && fx_get(fx_live.slot[0],0)==changed && !sound_changed());
    gain[2]=old; gain[3]=old>>8;
    assert(!editor_action(ED_PARAM,gain,sizeof gain) && sound_changed());
    assert(!llp_save(preset,0) && !sound_changed());

    llp_panel_open(); llp_field=LLP_SAVE_AS; panel_push(); llp_value=destination;
    writes=mutations;
    panel_push(); assert(llp_editing==AS_OPTIONS);
    panel_push(); assert(page==CONFIRM_VIEW && !confirm_choice && !confirm_save);
    panel_push(); assert(page==LLP_VIEW && llp_editing && preset==(unsigned)llp_active && mutations==writes);
    // Confirming Save As commits the complete working sound to a different slot.
    LlpPreset source_record=saved_sound, stored_source=llp_bank.preset[preset%8];
    assert(!llp_scene((llp_edit.scene+1)%4));
    uint8_t pick=15;
    assert(!editor_action(ED_PRESET_COLOR,&pick,1) && sound_changed());
    llp_panel_open(); llp_field=LLP_SAVE_AS; panel_push(); llp_value=destination;
    panel_push(); assert(draft_color==15);
    panel_turn(1); panel_push(); assert(editing_copy_name());
    memcpy(name_draft,"Stage 2",8); name_done();
    panel_turn(-1); panel_push(); assert(llp_editing==AS_COLOR);
    panel_turn(1); panel_push();
    LlpPreset expected=llp_edit;
    llp_capture(&expected);
    set_preset_color(&expected,0);
    for (unsigned i=0;i<FX_SLOTS;++i) expected.slot[i].name_char=i<7 ? "Stage 2"[i] : 0;
    panel_push(); assert(page==CONFIRM_VIEW && !confirm_choice);
    panel_turn(1);
    int storage=store_supported; store_supported=0;
    assert(confirm_push()==FX_IO && llp_active==(int)preset && preset_color(&llp_edit)==15);
    store_supported=storage;
    assert(page==LLP_VIEW && llp_editing==AS_OPTIONS && draft_color==0 && !strcmp(name_draft,"Stage 2"));
    panel_push(); panel_turn(1); panel_push();
    assert(llp_active==(int)destination && !memcmp(&expected,&llp_edit,sizeof expected) && !sound_changed());
    // LAST USED commits only the outgoing scene, never the edited sound.
    assert(recall_last);
    stored_source.scene=source_record.scene=expected.scene;
    assert(!llp_apply(preset) && !memcmp(&source_record,&saved_sound,sizeof saved_sound));
    assert(!memcmp(&stored_source,&llp_bank.preset[preset%8],sizeof stored_source));
    assert(!llp_apply(destination) && !memcmp(&expected,&saved_sound,sizeof saved_sound));
    assert(!llp_apply(preset));
    puts("PASS Live preview, Cancel, Discard, Save + load, Flash failure retry and occupied Copy cancellation");
}

static void test_working_preset(void)
{
    assert(!set_panel_option(GLOBAL_RECALL,0));
    unsigned prior=llp_active, dst=next_used_preset(prior,1);
    assert(dst<LLP_SLOTS && dst!=prior);
    for (unsigned live=0;live<2;++live) for (unsigned mode=0;mode<3;++mode) {
        assert(!llp_apply(prior));
        live_mode=live_fsw=live;
        panel_home();
        preset_change=mode;
        assert(!llp_set_bpm(155) && sound_changed());
        keys_at(FOOT_UP,17000+1000*mode); keys_at(0,17040+1000*mode);
        if (mode==PRESET_AUTO_DISCARD) {assert(llp_active==(int)dst && (!live || page==PLAY)); continue;}
        assert(page==CONFIRM_VIEW && confirm_slot==dst);
        keys_at(FOOT_DOWN,17100+1000*mode); keys_at(0,17140+1000*mode);
        assert(page==CONFIRM_VIEW && llp_active==(int)prior);
        keys_at(FOOT_UP,17200+1000*mode); keys_at(0,17240+1000*mode);
        if (mode==PRESET_MANUAL_CONFIRM) {
            assert(page==CONFIRM_VIEW && llp_active==(int)prior);
            panel_turn(-1); panel_push();
        }
        assert(llp_active==(int)dst && (!live || (page==PLAY && live_mode)));
    }
    assert(!midi_global_apply(midi_defaults));
    for (unsigned i=0;i<4;i++) {
        panel_turn(1); assert(live_target);
        controller(0,16,i);
        assert(!live_target && page==PLAY && llp_edit.scene==i && llp_active==(int)dst);
    }
    controller(0,20,127); controller(0,20,0); assert(llp_edit.scene==2);
    controller(0,21,127); controller(0,21,0); assert(llp_edit.scene==3);
    keys_at(FOOT_DOWN,19900); keys_at(0,19940);
    assert(page==PLAY && llp_active==(int)prior);
    frame(19950,50); check_frame(19960,50);
    for (live_numbers=0;live_numbers<2;++live_numbers)
    for (live_fsw=0;live_fsw<4;++live_fsw) {
        for (int ext=0;ext<2;++ext) {
            assert(!llp_apply(prior) && !llp_edit.scene);
            unsigned epoch=preset_epoch;
            model_ext_ready=ext;
            int presets=live_fsw==1 || (live_fsw==2 && ext) || (live_fsw==3 && !ext);
            assert(live_preset_feet()==presets && epoch==preset_epoch);
            unsigned t=20100+2200*live_numbers+500*live_fsw+200*ext;
            panel_turn(-1); assert(live_target);
            keys_at(FOOT_UP,t); keys_at(0,t+40);
            assert(!live_target && page==PLAY && llp_active==(int)(presets ? dst : prior));
            assert(llp_edit.scene==!presets);
        }
    }
    model_ext_ready=0;
    live_mode=live_fsw=live_numbers=0;
    panel_home();

    assert(!llp_apply(prior));
    unsigned gen=llp_generation;
    llp_panel_open();
    frame(16000,50);
    assert(llp_field==LLP_SAVE && !strcmp(glass[2][0].text,"SAVE") &&
           glass[2][0].bg==YEL);
    panel_turn(1); panel_turn(1);
    assert(!llp_set_bpm(156) && sound_changed());
    panel_push();
    assert(page==CONFIRM_VIEW && confirm_kind==ASK_NEW);
    panel_push();
    assert(page==LLP_VIEW && llp_field==LLP_NEW_EMPTY && llp_active==(int)prior);
    fx_selected=FX_SLOTS-1;
    panel_push(); panel_turn(-1); panel_push();
    assert(llp_active==LLP_TEMP && llp_generation==gen && !has_chain());
    assert(page==CHAIN_VIEW && chain_level==CH_BLOCKS && chain_cursor==0);
    ui_sound_checks=0;
    status_bar(78,DMA48_8,0,50,2000);
    frame(2000,50);
    status_bar(78,DMA48_8,0,50,2200);
    assert(!ui_sound_checks && framebuffer[11][187]==RED);
    wet_cut();
    run_periods(64);
    assert(!llp_scene(3) && llp_edit.scene==3);
    assert(!llp_set_bpm(136));
    usb_ms=40000;
    assert(!prefs_save_all(logo_enabled,default_live,PRESET_FOOT_CONFIRM,1));
    assert(work_written && work_unsaved); // Reuse the Preferences Flash pause.
    assert(!llp_set_bpm(138));
    unsigned writes=mutations, started=opens;
    int32_t previous_input=irq_input_level;
    irq_input_level=2048;
    usb_ms=69000; llp_idle_service();
    assert(mutations==writes && !strcmp(work_wait,"30 s write interval"));
    usb_ms=70000; llp_idle_service();
    assert(llp_work_quiet_limit && mutations==writes);
    int32_t silence[32]={0}, noise[32]={0}, tail[32]={0};
    for (unsigned i=0;i<32;++i) noise[i]=2048;
    tail[31]=8192;
    for (unsigned i=0;i<LLP_QUIET_FRAMES/16;++i) llp_observe_audio(noise,silence,32);
    llp_observe_audio(noise,tail,32);
    usb_ms=73000; llp_idle_service();
    assert(mutations==writes && llp_quiet_frames==0);
    for (unsigned i=0;i<LLP_QUIET_FRAMES/16;++i) llp_observe_audio(noise,silence,32);
    usb_audio.capture.enabled=1;
    usb_ms=76000; llp_idle_service();
    assert(mutations==writes && !strcmp(work_wait,"USB Audio active"));
    usb_audio.capture.enabled=0;
    assert(!llp_set_bpm(137));
    // A real signal in the ramp interval cancels the write and restores Master.
    irq_input_level=previous_input;
    master_ramp(&master,50);
    int target=master.target;
    usb_ms=77000; llp_idle_service();
    assert(mutations==writes && opens==started && master.target==target);
    assert(!strcmp(work_wait,"Audio pause deferred"));
    irq_input_level=2048;
    for (unsigned i=0;i<LLP_QUIET_FRAMES/16;++i) llp_observe_audio(noise,silence,32);
    unsigned faults=dma.stats->faults;
    usb_ms=81000; llp_idle_service();
    assert(mutations>writes && llp_generation==gen && opens==started && dma.stats->faults==faults);
    writes=mutations;
    usb_ms=100000; llp_idle_service(); assert(mutations==writes);
    const unsigned idle_at_cut[]={30000,60000,120000};
    int mode_before;
    for (unsigned i=0;i<sizeof idle_at_cut/sizeof *idle_at_cut;++i) {
        usb_ms+=idle_at_cut[i];
        llp_idle_service();
        assert(mutations==writes);
        mode_before=store_pause_audio();
        assert(mode_before!=-2);
        prefs_load();
        assert(keep_last_state && preset_change==PRESET_FOOT_CONFIRM);
        assert(llp_boot() && llp_active==LLP_TEMP && preset_bpm==137 &&
               llp_edit.scene==3 && sound_changed() && !strcmp(work_restore,"Restored TEMP"));
    }
    // A real editor Learn uses the same foreground commit as the pedal.
    uint8_t cmd[]={ED_EDIT,43,0,0,0,ED_GATE_LEARN,0,0,0,0,0}, response[132];
    unsigned length;
    if (gate.enabled) panel_gate_toggle();
    adaptive_service();
    assert(!(adaptive_services&LOAD_GATE));
    gate.attack=6; gate.release=7;
    uint32_t before=editor_revision();
    memcpy(cmd+7,&before,4);
    assert(!editor_exchange(cmd,sizeof cmd,response,&length) && gate_listening);
    assert(editor_revision()!=before);
    uint8_t query[]={ED_STATE,44,0,0,0,14,0};
    assert(!editor_exchange(query,7,response,&length) && length==132 && (response[18]&32));
    while (gate_learn.frames<GATE_LEARN_FRAMES) gate_listen(&gate_learn,NULL,290,16);
    panel_gate_service();
    assert(!gate_listening && gate.threshold==26 && gate.enabled && (adaptive_services&LOAD_GATE));
    assert(gate.attack==6 && gate.release==7);
    panel_gate_toggle();
    adaptive_service();
    int stopped=store_pause_audio();
    SmartGate prior_gate=gate;
    panel_gate_learn();
    while (gate_learn.frames<GATE_LEARN_FRAMES) gate_listen(&gate_learn,NULL,580,16);
    panel_gate_service();
    assert(!gate_listening && !memcmp(&gate,&prior_gate,sizeof gate));
    store_resume_audio(stopped);
    panel_gate_learn();
    while (gate_learn.frames<GATE_LEARN_FRAMES) gate_listen(&gate_learn,NULL,290,16);
    panel_gate_service();
    assert(gate.enabled && gate.threshold==26 && (adaptive_services&LOAD_GATE));
    // SAVE from 00 opens the destination picker, including occupied slots.
    llp_panel_open(); assert(llp_field==LLP_SAVE_AS);
    panel_push(); assert(llp_editing==AS_SLOT);
    llp_value=dst; panel_push(); panel_push();
    assert(page==CONFIRM_VIEW && confirm_kind==ASK_SAVE_AS && llp_active==LLP_TEMP);
    panel_turn(1); panel_push();
    assert(llp_active==(int)dst && !sound_changed());
    gate.threshold=1;
    panel_gate_learn();
    assert(!llp_apply(dst) && !gate_listening && gate.threshold==26 && gate.attack==6 && gate.release==7);

    assert(!llp_apply(prior));
    assert(!set_latency(DMA48_16,80));
    assert(!llp_set_bpm(141) && !llp_scene(2));
    llp_edit.midi[0]=(LlpMapping){1,23,0,0};
    gen=llp_generation;
    usb_ms+=1000; llp_idle_service();
    assert(llp_work_quiet_limit);
    for (unsigned i=0;i<LLP_QUIET_FRAMES/16;++i) llp_observe_audio(noise,silence,32);
    usb_ms+=3000; llp_idle_service();
    assert(llp_generation==gen);

    // Interrupted append and rotation leave a valid working record.
    mode_before=store_pause_audio(); assert(mode_before!=-2);
    LlpWorking last; assert(!llp_work_mount(&last) && last.magic && last.origin==prior);
    for (unsigned i=0;i<LLP_WORK_ROWS-1;++i) assert(!llp_work_write(&last));
    static uint8_t snapshot[LLP_WORK_HI-LLP_WORK_LO];
    memcpy(snapshot,nor+LLP_WORK_LO,sizeof snapshot);
    for (unsigned cut=1;cut<=6;++cut) {
        LlpWorking next=last, recovered;
        next.preset.bpm=142;
        mutations=0; cut_at=cut; fraction=1;
        llp_work_write(&next);
        cut_at=0;
        assert(!llp_work_mount(&recovered) && recovered.magic &&
               (recovered.preset.bpm==141 || recovered.preset.bpm==142));
        memcpy(nor+LLP_WORK_LO,snapshot,sizeof snapshot);
        assert(!llp_work_mount(&recovered));
    }
    assert(llp_boot() && llp_active==(int)prior && preset_bpm==141 && llp_edit.scene==2 &&
           llp_edit.midi[0].cc==23 && sound_changed() && llp_generation==gen &&
           !strcmp(work_restore,"Restored preset") && fixed_mode==DMA48_16);
    assert(!llp_apply(prior)); // Explicit reload discards the old checkpoint.
    assert(store_pause_audio()!=-2 && llp_boot() && preset_bpm!=141 && !sound_changed());
    assert(!strcmp(work_restore,"Checkpoint outdated") && !llp_edit.scene);
    assert(!set_panel_option(GLOBAL_RECALL,1));
    assert(!llp_scene(2) && !llp_apply(dst) && !llp_scene(1));
    assert(!editor_action(ED_LOAD,(uint8_t[]){prior},1) && llp_edit.scene==2);
    assert(!llp_apply(dst) && llp_edit.scene==1);
    assert(!set_panel_option(GLOBAL_RECALL,0));
    assert(!llp_apply(prior) && !llp_edit.scene);
    assert(!prefs_save_all(logo_enabled,default_live,PRESET_FOOT_CONFIRM,0));
    irq_input_level=previous_input;
    assert(store_pause_audio()!=-2 && llp_boot() && llp_active==(int)prior && preset_bpm!=141 && !sound_changed());
    panel_home();
    puts("PASS preset change modes, 00 save/overwrite, delayed Keep Last State, NOR interruption and OFF boot");
}

static void check_ink_centered(unsigned top,unsigned end,uint16_t background)
{
    unsigned first=end, last=0;
    for (unsigned y=top;y<end;++y) {
        for (unsigned x=0;x<240;++x) if (framebuffer[y][x]!=background) {
            if (y<first) first=y;
            last=y;
            break;
        }
    }
    assert(last>=first);
    unsigned above=first-top, below=end-1-last;
    assert(below>=above && below-above<=1);
}

static void test_serial_window(void)
{
    FxSetup saved=fx_live;
    unsigned missing=llp_missing, selected=fx_selected;
    unsigned ms=30000;
    chain_panel_open();
    for (unsigned n=0;n<=FX_SLOTS;++n) {
        fx_live=(FxSetup){.enabled=0x5555};
        llp_missing=0;
        for (unsigned i=0;i<n;++i) fx_live.slot[i]=saved.slot[0];
        chain_cursor=CH_TITLE;
        panel_dirty=1;
        frame(ms,51);
        unsigned first=0, count=n+(n<FX_SLOTS);
        for (unsigned step=0;step<2*count-1;++step) {
            unsigned pos=step<count ? step : 2*count-2-step;
            panel_turn(step<count ? 1 : -1);
            assert(chain_cursor==pos);
            if (pos>=first+8) first+=4;
            if (pos<first) first-=4;
            ms+=120;
            assert(frame(ms,51)<=12000);
            int compact=n<4;
            unsigned edge=compact ? 152 : 141;
            assert(serial_first==first && row_y[2]==108 && row_y[3]==edge && row_y[4]==174);
            unsigned plus=0;
            for (unsigned j=0;j<(compact ? 4 : 8);++j) {
                UiCell *c=&glass[2+j/4][j%4];
                unsigned k=first+j;
                assert(c->width==60 && c->shape==PATH_TILE && c->font==MEDIUM);
                if (compact) {
                    unsigned x=60*j+2;
                    for (unsigned y=108;y<edge;++y)
                        assert(framebuffer[y][x]==(y>=edge-40 && y<edge-6 ? c->bg : BLK));
                }
                assert(ft_width(&FT_SM,c->text)<=56);
                assert(!c->bar);
                if (k<n) {
                    assert(!!c->bar_color==(pos==k));
                    if (k&1) assert(c->bg==UI_BYPASS);
                    if (compact) {
                        unsigned first=edge,last=0;
                        for (unsigned y=edge-40;y<edge-6;++y)
                            for (unsigned x=60*j+2;x<60*j+58;++x)
                                if (framebuffer[y][x]!=c->bg) {
                                    if (y<first) first=y;
                                    last=y;
                                }
                        assert(last>=first);
                        unsigned above=first-(edge-40),below=edge-7-last;
                        assert(below>=above && below-above<=1);
                    }
                } else if (k==n && n<FX_SLOTS) {
                    assert(!strcmp(c->text,"+") && c->bg==(pos==k ? chain_color() : UI_CARD));
                    ++plus;
                } else assert(!*c->text && c->bg==BLK);
            }
            assert(plus==(n<FX_SLOTS && n<first+8));
            // No connector through the gutter or over the next tile.
            for (unsigned x=0;x<240;++x)
                for (unsigned y=edge;y<edge+2;++y) assert(framebuffer[y][x]==BLK);
            if (!compact) for (unsigned y=143;y<149;++y)
                assert(framebuffer[y][5]==glass[3][0].bg);
            // The serial detail background spans the full width, with
            // five clear pixels above and below its centred 29-pixel fill.
            for (unsigned y=174;y<213;++y) {
                unsigned color=y<179 || y>=208 ? BLK : glass[4][0].bg;
                assert(framebuffer[y][0]==color && framebuffer[y][239]==color);
                if (y<179 || y>=208)
                    for (unsigned x=0;x<240;++x) assert(framebuffer[y][x]==BLK);
            }
            check_ink_centered(179,208,glass[4][0].bg);
            check_frame(ms+60,51);
        }
        if (n==8) {
            // Moving onto the trailing gap previews an effect at rank 8,
            // not a simultaneous selection of the ninth (+) target.
            chain_level=CH_DEST; chain_choice=8;
            panel_dirty=1; frame(ms+=120,51);
            assert(!serial_first && glass[3][3].bar_color && path_source(8)==0);
            check_frame(ms+60,51);
            chain_level=CH_BLOCKS;
        }
        panel_turn(-1); assert(chain_cursor==CH_TITLE);
        panel_turn(-1); assert(chain_cursor==CH_INPUT);
    }
    // Cross the single-row boundary in both directions. Count the
    // missing and bypassed slots even with the cursor parked on a gap.
    FxSetup full=fx_live;
    fx_live=(FxSetup){0};
    llp_missing=1u<<6;
    fx_live.slot[2]=fx_live.slot[11]=saved.slot[0];
    for (unsigned j=0;j<5;++j) {
        unsigned n=3+(j<=2 ? j : 4-j);
        fx_live.slot[12]=n>=4 ? saved.slot[0] : NULL;
        fx_live.slot[14]=n>=5 ? saved.slot[0] : NULL;
        chain_cursor=chain_gap(0,FX_SLOTS);
        panel_dirty=1;
        frame(ms+=120,51);
        assert(row_y[3]==(n<4 ? 152 : 141));
        assert(!strcmp(glass[2][1].text,"-") && glass[2][0].bg==UI_BYPASS);
        assert(!strcmp(glass[2+n/4][n%4].text,"+"));
        check_frame(ms+60,51);
    }
    fx_live=full;
    llp_missing=0;
    // Move the first effect into both rows, then beyond the viewport.
    chain_level=CH_DEST; chain_cursor=0;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        chain_choice=i; panel_dirty=1; ms+=120; frame(ms,51);
        unsigned j=i-serial_first;
        assert(j<8 && path_source(i)==0 && glass[2+j/4][j%4].bar_color);
        check_frame(ms+60,51);
    }
    // Sparse physical slots, including an unresolved ID and a trailing
    // occupied slot. Add/remove the ninth item without leaving the window.
    chain_level=CH_BLOCKS;
    for (unsigned i=0;i<FX_SLOTS;i+=2) fx_live.slot[i]=NULL;
    fx_live.slot[9]=NULL; llp_missing=1u<<9;
    chain_cursor=9; panel_dirty=1; frame(ms+=120,51);
    assert(!strcmp(glass[2][0].text,"-") && glass[2][0].bar_color);
    chain_cursor=15; panel_turn(1); frame(ms+=120,51);
    assert(chain_cursor==14 && !strcmp(glass[3][0].text,"+"));
    fx_live.slot[14]=saved.slot[0]; panel_dirty=1; frame(ms+=120,51);
    assert(glass[2][3].bar_color && !strcmp(glass[3][1].text,"+"));
    fx_live.slot[14]=NULL; panel_dirty=1; frame(ms+=120,51);
    assert(!strcmp(glass[3][0].text,"+") && !*glass[3][1].text);
    check_frame(ms+60,51);
    fx_live=saved; llp_missing=missing; fx_selected=selected;
    puts("PASS serial 0..16, forward/back, move preview, missing & sparse slots, clear gutter and incremental LCD");
}

static void test_horizontal_chain(void)
{
    chain_panel_open();
    FxSetup original=fx_live;
    LlpPreset preset=llp_edit;
    unsigned writes=mutations, opened=opens, missing=llp_missing;
    assert(original.slot[0]);
    unsigned paths[][2]={{0,3},{3,0},{0,15},{15,0}};
    for (unsigned i=0;i<sizeof paths/sizeof *paths;++i) {
        unsigned from=paths[i][0], to=paths[i][1];
        if (!original.slot[from]) llp_missing|=1u<<from;
        chain_cursor=from; chain_level=CH_DEST; chain_choice=to; panel_dirty=1;
        assert(frame(16000+300*i,51)<=12000);
        assert(!strcmp(glass[4][0].text,slot_title(from)));
        for (unsigned pos=0;pos<FX_SLOTS;++pos) {
            unsigned expected=pos;
            if (pos==to) expected=from;
            else if (from<to && pos>=from && pos<to) ++expected;
            else if (from>to && pos>to && pos<=from) --expected;
            assert(path_source(pos)==expected);
        }
        check_frame(16100+300*i,51);
        chain_panel_back(); assert(chain_level==CH_ACTION && page==CHAIN_VIEW);
        assert(!memcmp(&original,&fx_live,sizeof original) && !memcmp(&preset,&llp_edit,sizeof preset));
        assert(mutations==writes && opens==opened);
        llp_missing=missing;
    }
    // Category tiles use short, large labels even when the full name fills the LLFX descriptor.
    uint8_t descriptor[64]={0};
    const char longest[]="WWWWWWWWWWWWWWWWWWW";
    memcpy(descriptor+40,longest,sizeof longest);
    FxInstance instance=*original.slot[0]; instance.image=descriptor;
    instance.category=llfx_category(descriptor+40);
    fx_live.slot[0]=&instance;
    chain_panel_open(); chain_cursor=0; panel_dirty=1;
    assert(frame(17400,51)<=12000);
    unsigned edge=row_y[3],top=edge-40;
    assert(edge==152);
    assert(!strcmp(glass[2][0].text,"FX") && !strcmp(glass[4][0].text,longest));
    assert(ft_width(&FT_SM,longest)<=228 && glass[2][0].bar_color==glass[2][0].bg && strstr(glass[1][1].text,"01/16"));
    for (unsigned i=0;i<2;++i) {
        instance.category=i ? LLFX_CAT_MOD : LLFX_CAT_CMP;
        uint16_t color=i ? 0x077f : 0x53fd;
        for (unsigned on=0;on<2;++on) {
            fx_live.enabled=(fx_live.enabled&~1u)|on;
            panel_dirty=1;
            frame(17401+i*4+on*2,51);
            const UiCell *tile=&glass[2][0];
            assert(!strcmp(tile->text,i ? "MOD" : "CMP"));
            assert(tile->bg==(on ? color : UI_BYPASS) && tile->fg==(on ? BLK : WHT));
            assert(tile->bar_color==tile->bg && framebuffer[edge-1][30]==tile->bg);
            assert(glass[4][0].bg==tile->bg && glass[4][0].fg==tile->fg);
        }
    }
    memcpy(descriptor+40,"Example\0DRIVE",14);
    instance.category=llfx_category(descriptor+40);
    fx_live.enabled|=1; panel_dirty=1;
    frame(17420,51);
    uint16_t drive_color=llfx_categories[LLFX_CAT_DRV].color;
    assert(!strcmp(glass[2][0].text,"DRV") && framebuffer[top+6][8]==drive_color);
    assert(framebuffer[top+6][2]==drive_color && framebuffer[edge-1][30]==drive_color);
    assert(framebuffer[top-1][8]==BLK && framebuffer[top][8]==drive_color);
    for (unsigned y=edge-4;y<edge;++y) {
        assert(framebuffer[y][11]==BLK && framebuffer[y][48]==BLK);
        for (unsigned x=12;x<48;++x) assert(framebuffer[y][x]==drive_color);
    }
    assert(framebuffer[edge-5][30]==BLK);
    fx_live.enabled&=~1u; panel_dirty=1;
    frame(17440,51);
    assert(framebuffer[top+6][8]==UI_BYPASS && glass[2][0].fg==WHT && framebuffer[top+6][2]==UI_BYPASS && framebuffer[edge-1][30]==UI_BYPASS);
    assert(glass[4][0].bg==UI_BYPASS && strstr(glass[1][1].text,"BYP"));
    chain_level=CH_DEST; chain_choice=2; panel_dirty=1;
    frame(17450,51);
    assert(!strcmp(glass[2][2].text,"DRV") && glass[2][2].bg==UI_BYPASS && glass[2][2].bar_color==UI_BYPASS);
    chain_level=CH_BLOCKS;
    fx_live.parallel=1; panel_dirty=1;
    frame(17460,51);
    assert(!strcmp(glass[2][1].text,"DRV") && glass[2][1].bg==UI_BYPASS && glass[2][1].fg==WHT);
    fx_live.parallel=0; chain_cursor=1; panel_dirty=1;
    frame(17480,51);
    assert(framebuffer[top+6][2]==UI_BYPASS && framebuffer[edge-1][30]==BLK && framebuffer[edge-1][90]==glass[2][1].bar_color);
    for (unsigned y=row_y[3];y<row_y[4];++y)
        for (unsigned x=0;x<240;++x) assert(framebuffer[y][x]==BLK);
    check_frame(17500,51); ui_pixels=0; frame(17600,51); assert(!ui_pixels);
    fx_live=original;
    panel_effect_open(0);
    for (unsigned view=0;view<2;++view) {
        fx_live.enabled&=~1u; panel_dirty=1; frame(17700+300*view,51);
        assert(glass[0][0].bg==UI_BYPASS && framebuffer[25][1]==UI_BYPASS);
        check_ink_centered(row_y[0],row_y[1],UI_BYPASS);
        fx_live.enabled|=1u; panel_dirty=1; frame(17800+300*view,51);
        assert(framebuffer[25][1]==llfx_categories[fx_live.slot[0]->category].color);
        check_ink_centered(row_y[0],row_y[1],glass[0][0].bg);
        if (!view) {panel_push(); assert(page==FX_EDIT);}
    }
    UiCell old={0}, title={.width=240,.shape=FX_TITLE,.font=NAME,.bg=UI_BYPASS,.fg=WHT};
    const char *names[]={"MISTRESS","Spring Reverb","WWW WWW WWW WWW","WWWWWWWWWWWWWWWWWWW","_"};
    for (unsigned i=0;i<sizeof names/sizeof *names;++i) {
        strcpy(title.text,names[i]);
        paint_cell(0,row_y[0],row_y[1]-row_y[0],&title,&old);
        check_ink_centered(row_y[0],row_y[1],title.bg);
        title.shape=PATH_NAME;
        paint_cell(0,row_y[4],row_y[5]-row_y[4],&title,&old);
        check_ink_centered(179,208,title.bg);
        title.shape=FX_TITLE;
    }
    fx_live=original;
    puts("PASS horizontal CHAIN, color abbreviations, complete detail names, insert preview in both directions, unchanged sound on cancel and idle LCD");
}

static int test_hold_display(void)
{
    uint8_t image[96]={[6]=2,[32]=2,[33]=3,[64+10]=1,[64+14]=1};
    FxInstance listener={.image=image,.hold_field=1};
    listener.value[0]=1;
    panel_home();
    keys_at(FOOT_UP,0); keys_at(0,120);
    assert(!lcd_commands);
    for (unsigned i=0;i<3;i++) {
        unsigned t=1000+i*1000;
        fx_live=(FxSetup){.slot={i ? &listener : NULL},.enabled=i==1};
        page=i ? FX_EDIT : PLAY;
        live_mode=!i;
        panel_dirty=0;
        keys_at(FOOT_UP,t);
        assert(!listener.value[LLFX_FOOT_HELD] && !listener.contacts);
        keys_at(FOOT_UP,t+299);
        assert(lcd_commands==2*i && !listener.contacts);
        keys_at(FOOT_UP,t+300);
        assert(!!listener.value[LLFX_FOOT_HELD]==(i==1));
        assert(!!listener.contacts==(i==1));
        assert(lcd_last==0x20 && lcd_commands==2*i+1 && !panel_dirty);
        keys_at(FOOT_UP,t+700);
        assert(lcd_commands==2*i+1);
        keys_at(0,t+800);
        assert(lcd_last==0x21 && lcd_commands==2*i+2 && !listener.value[LLFX_FOOT_HELD]);
    }
    page=FX_VIEW;
    keys_at(FOOT_UP,4000); keys_at(FOOT_UP,4300);
    keys_at(FEET,4400);
    assert(lcd_commands==8 && lcd_last==0x21);
    keys_at(FOOT_UP,4500); keys_at(0,4600);
    assert(lcd_commands==8);
    keys_at(FOOT_UP,5000); keys_at(FOOT_UP,5300);
    live_mode=1;
    keys_at(FOOT_UP,5400); keys_at(FOOT_UP,5500);
    assert(lcd_commands==10 && lcd_last==0x21);
    keys_at(0,5600);
    keys_at(FOOT_UP,6000); keys_at(FOOT_UP,6300);
    page=SEQUENCE_VIEW;
    keys_at(FOOT_UP,6400); keys_at(0,6500);
    assert(lcd_commands==12 && lcd_last==0x21 && lcd_waits==lcd_commands);
    puts("PASS FOOT UP short, 300 ms, LIVE, edit, active/bypassed/empty, release, chord and mode cancellation");
    return 0;
}

static void test_foot_holds(void)
{
    unsigned preset=llp_active, scene=llp_edit.scene;
    FxSetup saved=fx_live;
    uint8_t image[96]={[6]=2,[32]=2,[33]=3};
    FxInstance listener={.image=image,.retrig_field=1,.sync_field=2}, bypassed={.image=image};
    fx_live=(FxSetup){.slot={&listener,&bypassed},.enabled=1};
    panel_home();
    keys_at(FOOT_UP,0); keys_at(0,320);
    assert(listener.value[LLFX_FOOT_PRESSES]==1 && !listener.value[LLFX_FOOT_HELD]);
    page=SETTINGS_HUB;
    keys_at(FOOT_DOWN,400); keys_at(FOOT_DOWN,710); keys_at(0,730);
    assert(tap_mode && !listener.value[LLFX_FOOT_PRESSES+1] && listener.value[LLFX_HOLD_CANCEL]);
    unsigned saved_bpm=preset_bpm, saved_midi=midi_bpm_on;
    keys_at(FOOT_UP,800); keys_at(0,840);
    assert(!listener.value[LLFX_RETRIG_SEQ]);
    listener.value[0]=1;
    clock_frame=3520;
    keys_at(FOOT_UP,1400); // event at the press, before release
    assert(listener.value[LLFX_RETRIG_SEQ]==1 && llfx_clock_word(listener.value,LLFX_RETRIG_FRAME)==3520);
    assert(master_bpm==100 && !listener.value[LLFX_FOOT_HELD] && listener.value[LLFX_FOOT_PRESSES]==1);
    keys_at(0,1420);
    unsigned group=setup_group;
    panel_adjust(1,0);
    assert(preset_bpm==101 && master_bpm==101 && !tap.started && setup_group==group);
    panel_adjust(-1,0);
    assert(master_bpm==100);
    llp_set_bpm(LLFX_MIN_BPM); panel_adjust(-1,0); assert(master_bpm==LLFX_MIN_BPM);
    llp_set_bpm(LLFX_MAX_BPM); panel_adjust(1,0); assert(master_bpm==LLFX_MAX_BPM);
    llp_set_bpm(100);
    // Double the reference font bitmap and compare every pixel, including
    // the status bar and all the space previously occupied by the menu.
    memset(framebuffer,0,sizeof framebuffer);
    ft_box(0,0,120,"100",&FT_XL,WHT,BLK,1);
    memset(reference_frame,0,sizeof reference_frame);
    unsigned width=ft_width(&FT_XL,"100");
    for (unsigned y=0;y<2u*FT_XL.h;++y)
        for (unsigned x=0;x<2*width;++x)
            reference_frame[120-FT_XL.h+y][120-width+x]=framebuffer[y/2][(120-width)/2+x/2];
    memset(framebuffer,0xa5,sizeof framebuffer);
    status_bar(78,DMA48_8,1,50,1460);
    assert(frame(1460,50)<=12000);
    assert(!memcmp(framebuffer,reference_frame,sizeof framebuffer));
    ui_pixels=0;
    status_bar(77,DMA48_8,0,60,1650);
    frame(1650,50);
    assert(!ui_pixels);
    for (unsigned div=1;div<=18;++div) {
        listener.value[2]=div;
        fx_clock_snapshot(&listener);
        float frames=(115200.f/(1u<<((div-1)%6)))*(div<=6 ? 1.f : div<=12 ? 2.f/3.f : 1.5f);
        assert(__builtin_fabsf(llfx_sync_frames(listener.value,0)-frames)<.02f);
        assert(__builtin_fabsf(llfx_sync_hz(listener.value,0)*frames-48000.f)<.02f);
    }
    llp_set_midi_bpm(1);
    tempo_clock_tick(2000,2000);
    panel_adjust(1,0);
    assert(preset_bpm==100);
    clock_phase=1234;
    keys_at(FOOT_UP,2000); keys_at(0,2040);
    assert(clock_phase==1234 && preset_bpm==100 && listener.value[LLFX_RETRIG_SEQ]==2);
    assert(!bypassed.value[LLFX_RETRIG_SEQ]);
    tempo_clock_idle(2300); llp_set_midi_bpm(saved_midi); llp_set_bpm(saved_bpm);
    keys_at(FOOT_UP,2450); keys_at(FEET,2500); assert(!tap_mode && page==SETTINGS_HUB); keys_at(FEET,2810); keys_at(FOOT_UP,2830); keys_at(0,2850);
    assert(!tap_mode && llp_active==(int)preset && llp_edit.scene==scene);
    status_bar(77,DMA48_8,0,60,2850);
    assert(ui_pixels);
    frame(2850,50);
    check_frame(2850,50);
    unsigned saved_unmuted=llp_edit.long_tap_unmuted;
    for (unsigned mute=0;mute<=1;++mute) {
        unsigned start=3000+mute*4000;
        llp_edit.long_tap_unmuted=!mute;
        keys_at(FOOT_DOWN,start);
        keys_at(FOOT_DOWN,start+299); assert(!tap_mode);
        keys_at(FOOT_DOWN,start+300); assert(tap_mode && !(auto_tap.mode & AUTO_LISTEN));
        assert(!lcd_inverted);
        unsigned commands=lcd_commands;
        clock_phase=CLOCK_BEAT-10;
        keys_at(FOOT_DOWN,start+500);
        clock_phase=10;
        keys_at(FOOT_DOWN,start+510);
        assert(lcd_inverted && lcd_commands==commands+1);
        keys_at(FOOT_DOWN,start+589);
        assert(lcd_inverted && lcd_commands==commands+1);
        keys_at(FOOT_DOWN,start+590);
        assert(!lcd_inverted && lcd_commands==commands+2);
        keys_at(FOOT_DOWN,start+1199);
        assert(!(auto_tap.mode & AUTO_LISTEN) && lcd_commands==commands+2);
        keys_at(FOOT_DOWN,start+1200);
        assert((auto_tap.mode & AUTO_LISTEN) && !!(auto_tap.mode & AUTO_RAMP)==mute);
        clock_phase=CLOCK_BEAT-10;
        keys_at(FOOT_DOWN,start+1210);
        clock_phase=10;
        keys_at(FOOT_DOWN,start+1220);
        assert(lcd_inverted && lcd_commands==commands+3);
        clock_phase=CLOCK_BEAT-10;
        keys_at(FOOT_DOWN,start+1230);
        clock_phase=10;
        keys_at(FOOT_DOWN,start+1240);
        keys_at(0,start+1250);
        assert(tap_mode && (auto_tap.mode & AUTO_LISTEN) && lcd_inverted);
        keys_at(0,start+1300);
        assert(!lcd_inverted && lcd_commands==commands+4);
        unsigned manual=master_bpm;
        auto_tap.pending=1;
        panel_adjust(1,0);
        assert(master_bpm==manual+1 && !tap.started && !auto_tap.pending);
        assert(tap_mode && (auto_tap.mode&AUTO_LISTEN) && clock_phase==10);
        int32_t src[2]={8388607,-8388608}, dst[2];
        for (int n=1;n<=AUTO_FADE;++n) {
            if (auto_tap.mode & AUTO_RAMP) auto_tap_fade(src,dst,1); else memcpy(dst,src,sizeof dst);
            assert(dst[1]==-16384*(AUTO_FADE-(mute?n:0)));
        }
        unsigned previous=master_bpm;
        for (unsigned beat=0;beat<3;++beat) {
            clock_frame=auto_tap.start_frame+4800+beat*28800;
            // Start the synthetic attack with the detector armed. In the
            // model the clock advances independently of the test calls.
            input_onset=0;
            int32_t onset[8]={0,0,0,0,0,0,8388607,-8388608};
            fx_input_attack(onset,4,0);
            assert(auto_tap.onset_frame==clock_frame+3);
            clock_frame+=417;
            unsigned retrig=listener.value[LLFX_RETRIG_SEQ];
            auto_tap_service();
            assert(master_bpm==(beat ? 100u : previous));
            assert(clock_phase==414*master_bpm && listener.value[LLFX_RETRIG_SEQ]==retrig);
            int32_t quiet[2]={0};
            for (unsigned n=0;n<28800;++n) fx_input_attack(quiet,1,0);
        }
        unsigned established_phase=clock_phase;
        uint32_t previous_onset=auto_tap.onset_frame;
        static const unsigned gaps[]={4800,57600};
        for (unsigned i=0;i<sizeof gaps/sizeof *gaps;++i) {
            // A too-early attack is rejected. A missed beat may stay in
            // the interval history but is excluded from the current fit.
            auto_tap.onset_frame=previous_onset+gaps[i];
            clock_frame=auto_tap.onset_frame+417;
            auto_tap.pending=1;
            auto_tap_service();
            assert(clock_phase==established_phase && master_bpm==100);
        }
        llp_set_midi_bpm(1);
        for (unsigned i=0;i<=24;++i) {
            unsigned ms=start+2100+i*500/24;
            tempo_clock_tick(ms,ms);
        }
        // The accepted onset is consumed by the display only once.
        keys_at(0,start+2600);
        assert(lcd_inverted && lcd_commands==commands+5);
        keys_at(0,start+2680);
        assert(!lcd_inverted && lcd_commands==commands+6);
        uint32_t external_phase=clock_phase;
        clock_frame+=14400;
        fx_input_attack(src,1,0);
        auto_tap_service();
        assert(master_bpm==120 && preset_bpm==100 && clock_phase==external_phase);
        tempo_clock_idle(start+2900);
        llp_set_midi_bpm(saved_midi);
        clock_phase=CLOCK_BEAT-10;
        keys_at(0,start+2930);
        clock_phase=10;
        keys_at(0,start+2940);
        assert(lcd_inverted && lcd_commands==commands+7);
        uint32_t phase_before_exit=clock_phase;
        keys_at(FOOT_DOWN,start+2950);
        assert(tap_mode && (auto_tap.mode & AUTO_LISTEN));
        keys_at(0,start+3000);
        assert(clock_phase==phase_before_exit);
        assert(!(auto_tap.mode & AUTO_LISTEN) && !tap_mode && page==SETTINGS_HUB && master_bpm==100);
        assert(!lcd_inverted && lcd_commands==commands+8);
        for (int n=1;n<=AUTO_FADE;++n) {
            if (auto_tap.mode & AUTO_RAMP) auto_tap_fade(src,dst,1); else memcpy(dst,src,sizeof dst);
            assert(dst[1]==-16384*(mute?n:AUTO_FADE));
        }
    }
    unsigned t=12000;
    keys_at(FOOT_DOWN,t); keys_at(FOOT_DOWN,t+300); keys_at(0,t+340);
    assert(tap_mode && !(auto_tap.mode & AUTO_LISTEN));
    keys_at(FOOT_DOWN,t+500);
    keys_at(FOOT_DOWN,t+1699);
    assert(tap_mode && !(auto_tap.mode & AUTO_LISTEN));
    keys_at(FOOT_DOWN,t+1700);
    assert(tap_mode && (auto_tap.mode & AUTO_LISTEN));
    keys_at(0,t+1740); assert(tap_mode && (auto_tap.mode & AUTO_LISTEN));
    keys_at(FOOT_DOWN,t+1800); assert(tap_mode);
    keys_at(0,t+1840); assert(!tap_mode && !lcd_inverted);

    keys_at(FOOT_DOWN,t+2000); keys_at(FOOT_DOWN,t+2300); keys_at(0,t+2340);
    keys_at(FOOT_DOWN,t+2500); assert(tap_mode);
    keys_at(0,t+2540); assert(!tap_mode && page==SETTINGS_HUB);

    const unsigned exits[]={KEY_HOME,KEY_FX,KEY_AMP,KEY_MOD,KEY_DLY,KEY_REV,KEY_CAB,KEY_PUSH};
    for (unsigned i=0;i<sizeof exits/sizeof *exits;++i) {
        t=15000+2500*i;
        keys_at(FOOT_DOWN,t); keys_at(FOOT_DOWN,t+300); keys_at(0,t+340);
        assert(tap_mode);
        keys_at(exits[i],t+500); assert(!tap_mode && !lcd_inverted);
        keys_at(exits[i],t+2000); keys_at(0,t+2040); keys_at(0,t+2320);
        assert(page==SETTINGS_HUB && !tap_mode && llp_edit.scene==scene);
    }
    t=36000;
    llp_edit.long_tap_unmuted=0;
    keys_at(FOOT_DOWN,t); keys_at(FOOT_DOWN,t+300); keys_at(FOOT_DOWN,t+1200);
    assert(tap_mode && (auto_tap.mode & AUTO_LISTEN));
    keys_at(FOOT_DOWN|ROM_KEYS,t+1250);
    assert(!tap_mode && !(auto_tap.mode & AUTO_LISTEN) && !lcd_inverted);
    keys_at(ROM_KEYS,t+1300); keys_at(0,t+1400);
    assert(!tap_mode && page==SETTINGS_HUB);
    puts("PASS TAP entry, rehold to AUTO TAP, short release and panel exits");
    llp_edit.long_tap_unmuted=saved_unmuted;
    llp_set_bpm(saved_bpm);
    panel_home();
    fx_live=saved; live_mode=0;
}

static void test_midi_lists(void)
{
    LlpPreset saved=llp_edit;
    assert(!midi_map(0,0,MIDI_BYPASS,21,1,0,0));
    assert(!midi_map(1,0,0,22,0,0,0));
    frame(2250,50);
    assert(!strcmp(glass[0][1].text,"1/8") && !strcmp(glass[2][1].text,"BYPASS"));
    assert(!strcmp(glass[3][1].text,"21") && !strcmp(glass[4][1].text,"TOGGLE"));
    panel_turn(-1); frame(2251,50);
    assert(mp.field==MAP_DELETE && !strcmp(glass[4][0].text,"DELETE"));
    panel_turn(1); panel_push(); panel_turn(1); frame(2252,50);
    assert(mp.row==0 && !strcmp(glass[0][1].text,"2/8") && !strcmp(glass[3][1].text,"22"));
    assert(!strcmp(glass[4][0].text,"MIN"));
    panel_push();
    panel_turn(1); panel_push(); panel_turn(1); frame(2258,50);
    assert(!strcmp(glass[2][1].text,"--") && llp_edit.midi[1].slot==0);
    panel_turn(-1); panel_push();
    for (unsigned f=MAP_TARGET;f<=MAP_HIGH;++f) panel_turn(1);
    frame(2253,50);
    assert(!strcmp(glass[4][0].text,"MAX") && glass[4][0].bg==YEL);
    panel_push(); frame(2254,50);
    assert(glass[4][1].bg==YEL && glass[4][0].bg==WHT);
    check_frame(2255,50);
    panel_push(); panel_turn(1); panel_push(); frame(2256,50);
    assert(!mp.field && !llp_edit.midi[1].used && !strcmp(glass[1][1].text,"Empty"));
    assert(!strcmp(glass[2][1].text,"--") && !glass[4][0].text[0]);
    check_frame(2257,50);
    llp_edit=saved;
    midi_panel_open();
}

// FNV-1a over the advance and every pixel emitted by 0.7.6, including
// the right-hand portion of the XL glyphs beyond bit 31.
static uint32_t panel_raster(const op_font *face)
{
    uint32_t hash=2166136261u;
    for (unsigned g=0;g<face->n;++g) {
        char label[]={face->n==95 ? (char)(32+g) : face->chars[g],0};
        unsigned w=ft_advance(face,g);
        assert(ft_box(0,0,w,label,face,1,0,0)==w);
        hash=(hash^w)*16777619u;
        assert(position_in_window==w*face->h);
        for (unsigned y=0;y<face->h;++y)
            for (unsigned x=0;x<w;++x)
                hash=(hash^framebuffer[y][x])*16777619u;
    }
    return hash;
}

static void check_settings_order(void)
{
    static const char *const preset[]={"Panel buttons","Color","MIDI Assignments","Smart Gate",
        "Master BPM","MIDI BPM","LONG TAP MUTE","USB send","USB return","BASE LATENCY","Overclock","DSP limit","Back"};
    static const char *const global[]={
#if COMPUTE_LIB6
        "PRESET BANK",
#endif
        "MASTER RANGE","LATENCY OVERRIDE","LIVE VIEW","LIVE FSW","RECALL SCENE","PRESET CHANGE","KEEP LAST STATE",
        "MIDI","MIDI CLOCK SOURCE","MIDI THRU","Tuner","Default Page","Startup Logo","CPU usage","Back"};
    int saved=preset_fixed_mode;
    assert(!strcmp(group_names[0],"PRESET SETTINGS") && !strcmp(group_names[1],"GLOBAL SETTINGS") &&
           !strcmp(group_names[2],"MASTER EQ") && !strcmp(group_names[HUB_COUNT-1],"ABOUT"));
    for (unsigned pass=0;pass<3;pass++) {
        unsigned is_global=pass==2;
        const char *const *names=is_global ? global : preset;
        unsigned n=is_global ? sizeof global/sizeof *global : sizeof preset/sizeof *preset-(pass==0);
        preset_fixed_mode=pass==0 ? -1 : DMA48_8;
        setup_group=is_global ? GLOBAL_GROUP : PRESET_GROUP;
        panel_push();
        assert(page==SETTINGS_GROUP && setup_count()==n);
        for (unsigned i=0;i<n;++i) {
            assert(setup_cursor==i);
            const SetupItem *item=setup_item(i);
            assert(!strcmp(item->name,names[i+(!pass && i==n-1)]));
            panel_push();
            if (i==n-1) {assert(page==SETTINGS_HUB); break;}
            int kind=item->service;
            assert(page==(kind==CPU_SERVICE ? CPU_VIEW : kind==TUNER_SERVICE ? TUNER :
                kind==MIDI_SETTING ? MIDI_VIEW : kind==GLOBAL_PICK || kind==LLP_SETTING ? SETTING_PICK :
                kind==BUTTON_SERVICE || kind==GATE_SERVICE ? SETTINGS : EDIT_VALUE));
            chain_panel_back();
            assert(page==SETTINGS_GROUP && setup_cursor==i);
            panel_turn(1);
        }
    }
    preset_fixed_mode=saved;
    setup_group=PRESET_GROUP;
    puts("PASS SETTINGS order, all destinations and return, conditional DSP limit");
}

static void test_live_scroll(void)
{
    int slot=llp_active;
    unsigned scene=llp_edit.scene,epoch=preset_epoch,writes=mutations,opened=opens;
    LlpGroup saved[LLP_GROUPS];
    memcpy(saved,llp_groups,sizeof saved);
    memset(llp_groups,0,sizeof saved);
    llp_active=LLP_TEMP;
    panel_turn(-1); assert(!live_target);
    llp_groups[0].used=1;
    panel_turn(-1); assert(live_target==1);
    panel_home();
    llp_active=0;
    panel_turn(1); assert(!live_target);
    llp_groups[4].used=128;
    llp_groups[2].used=1;
    live_numbers=1;
    assert(frame(470,50)<=12000);
    for (int i=0;i<LLP_SLOTS;i++) {
        llp_active=i;
        assert(frame(471,50)<=12000);
        check_frame(471,50);
    }
    llp_active=0;
    panel_turn(-1); assert(live_target==40);
    assert(frame(471,50)<=12000);
    check_frame(472,50);
    panel_turn(-1); assert(live_target==17);
    ui_graphic(50,0,0,473);
    ui_graphic(50,0,0,474); // change direction halfway through a redraw
    panel_turn(1); assert(live_target==40);
    panel_turn(1); assert(!live_target);
    frame(475,50); check_frame(476,50);
    llp_active=slot;
    memcpy(llp_groups,saved,sizeof saved);
    assert(opens==opened && mutations==writes && epoch==preset_epoch);
    frame(480,50);
    panel_turn(1); assert(live_target && page==PLAY);
    assert(!editor_action(ED_SCENE,(uint8_t[]){scene},1) && !live_target);
    assert(!llp_scene((scene+1)%4));
    ui_pixels=0; frame(490,50);
    assert(ui_pixels==2*60*48); // no name or digits
    check_frame(491,50);
    assert(!llp_scene(scene));
    panel_turn(1);
    unsigned target=live_target;
    live_turned=UINT32_MAX-100;
    live_service(live_turned+149999u*FM1_TICKS_PER_US);
    assert(live_target==target && llp_active==slot && preset_epoch==epoch);
    live_service(live_turned+150000u*FM1_TICKS_PER_US);
    assert(!live_target && llp_active==(int)target-1 && preset_epoch==epoch+1);
    panel_turn(-1);
    keys_at(KEY_PUSH,500); assert(!live_target && llp_active==slot);
    keys_at(0,550); assert(page==PLAY);
    panel_turn(1); frame(560,50);
    fail_read=1;
    panel_push();
    fail_read=0;
    assert(!live_target && llp_active==slot && page==PLAY);
    frame(570,50); check_frame(580,50);
    live_numbers=0;
    puts("PASS LIVE directory wrap, cancel, redraw, timer rollover, press and failed recall");
}

// Run last, using a local dummy graph. The last column of the footer is
// unused. A canary there detects a rebuild even if zero pixels reach the LCD.
static void test_idle_chain(void)
{
    uint8_t bytes[96]={[40]='X'};
    FxInstance effect={.image=bytes,.category=LLFX_CAT_MOD};
    llp_missing=adaptive_warning=0;
    llp_message=NULL;
    chain_panel_open();
    for (unsigned split=0;split<2;++split) {
        fx_live=(FxSetup){.slot={&effect,&effect},.enabled=3,.parallel=split};
        chain_cursor=CH_TITLE;
        panel_dirty=1;
        frame(0,51);
        assert(!strcmp(glass[1][1].text,split ? "Parallel" : "Serial"));
        char *canary=target[5][3].text;
        *canary='!';
        unsigned pixels=ui_pixels;
        for (unsigned ms=60;ms<=1050;ms+=10) assert(ui_graphic(51,0,0,ms));
        assert(*canary=='!' && ui_pixels==pixels);
        panel_turn(1);
        assert(panel_dirty && ui_graphic(51,0,0,1060) && !*canary);
        frame(1070,51);
        check_frame(1130,51);
    }
    // Neither an asynchronous graph publish nor an IRQ fault needs a turn.
    fx_live.enabled^=1;
    ++adaptive_revision;
    frame(1230,51);
    assert(glass[2][1].bg==UI_BYPASS);
    for (unsigned i=0;i<ROWS;++i) assert(ui_graphic(51,0,1,1330+10*i));
    assert(!strcmp(glass[5][0].text,dma_fault_hint()));
    frame(1430,51);
    assert(strcmp(glass[5][0].text,dma_fault_hint()));
    adaptive_notice("Overload");
    frame(1530,51);
    assert(!strcmp(glass[5][0].text,"Overload"));
    adaptive_warning=0;
    pref_saved(1,1);
    frame(1630,51);
    assert(!strcmp(glass[5][0].text,preset_receipt));
    receipt_at-=1200000u*FM1_TICKS_PER_US;
    frame(1730,51);
    assert(!llp_message && strcmp(glass[5][0].text,preset_receipt));
    check_frame(1790,51);
    fx_live=(FxSetup){0};
    puts("PASS idle serial/split CHAIN, panel, deferred publish, fault, warning and receipt expiry");
}

static void test_display(void)
{
    assert(panel_raster(&FT_SM)==0xdac318ffu);
    assert(panel_raster(&FT_MD)==0xdf4d537bu);
    assert(panel_raster(&FT_NM)==0xa48b457fu);
    assert(panel_raster(&FT_XL)==0xa5b31282u);
    memset(framebuffer,0,sizeof framebuffer);
    ui_pixels=0;
    panel_home();
    test_foot_holds();
    unsigned preset=llp_active, current_scene=llp_edit.scene;
    keys_at(KEY_HOME,0); keys_at(0,60); keys_at(0,340);
    assert(live_mode && page==PLAY); panel_lights(340); assert(!(leds_byte&1));
    unsigned peak=frame(350,50);
    assert(ui_screen==LIVE_SCREEN && peak<=12000);
    for (unsigned i=0;i<4;++i) {
        unsigned x=(i%2)*LIVE_TILE_W+8, y=LIVE_TOP+(i/2)*LIVE_TILE_H;
        assert(framebuffer[y+6][x]==(i==current_scene ? llp_edit.scene_color[i] : 0x1082));
        assert(framebuffer[y+2][x]==(i==current_scene ? WHT : UI_CARD));
    }
    check_frame(360,50);
    ui_pixels=0; frame(370,70); assert(!ui_pixels);
    keys_at(FOOT_UP,400); keys_at(0,699);
    assert(llp_edit.scene==(current_scene+1)%4 && llp_active==(int)preset);
    ui_pixels=0; peak=frame(460,70);
    assert(ui_pixels==2*LIVE_TILE_W*LIVE_TILE_H && peak==LIVE_TILE_W*LIVE_TILE_H);
    check_frame(470,70);
    test_live_scroll();
    panel_push(); panel_turn(1); assert(page==LIVE_BANK && llp_value!=preset && llp_active==(int)preset);
    chain_panel_back(); assert(page==PLAY && live_mode && llp_active==(int)preset);
    panel_turn(1); panel_push(); assert(page==PLAY && live_mode && llp_active!=(int)preset);
    panel_turn(-1); panel_push(); assert(llp_active==(int)preset);
    panel_turn(1); assert(live_target);
    keys_at(KEY_HOME,600); keys_at(0,660); keys_at(0,940); assert(!live_target);
    panel_lights(940); assert(!live_mode && (leds_byte&1) && page==CHAIN_VIEW && chain_level==CH_BLOCKS);
    keys_at(FOOT_UP,1000); keys_at(0,1050); assert(llp_active!=(int)preset);
    keys_at(FOOT_DOWN,1100); keys_at(0,1150); assert(llp_active==(int)preset);
    assert(page==CHAIN_VIEW);
    keys_at(KEY_HOME,1160); keys_at(0,1190); keys_at(0,1470);
    assert(page==PLAY && live_mode);
    double_home(); assert(page==LLP_VIEW);
    const unsigned actions[]={LLP_SAVE,LLP_LOAD,LLP_NEW_EMPTY,LLP_SAVE_AS,LLP_NAME,LLP_COLOR,LLP_SCENE,LLP_COPY_SCENE,LLP_BACK};
    for (unsigned i=0;i<sizeof actions/sizeof *actions;++i) {
        assert(llp_field==actions[i]);
        panel_turn(1);
    }
    assert(llp_field==LLP_SAVE);
    panel_turn(-1); assert(llp_field==LLP_BACK);
    live_mode=0; panel_home();
    keys_at(KEY_HOME,1500); keys_at(KEY_HOME,2210); keys_at(0,2240);
    assert(page==SETTINGS_HUB && !live_mode);
    check_settings_order();
    panel_push(); assert(page==SETTINGS_GROUP && setup_group==PRESET_GROUP);
    assert(setup_cursor==0 && setup_item(0)->service==BUTTON_SERVICE);
    panel_push(); panel_push(); assert(page==EDIT_VALUE);
    keys_at(KEY_HOME,2250); keys_at(0,2270); assert(page==SETTINGS);
    keys_at(KEY_HOME,2290); keys_at(0,2310); assert(page==SETTINGS_GROUP && !setup_cursor);
    panel_turn(1); assert(setup_item(1)->field==LLP_COLOR);
    panel_push(); assert(page==SETTING_PICK && llp_field==LLP_COLOR);
    chain_panel_back();
    turn_to_service(LATENCY_SERVICE);
    panel_push(); assert(page==EDIT_VALUE && service==LATENCY_SERVICE && field==LATENCY_MODE);
    chain_panel_back(); assert(page==SETTINGS_GROUP);
    turn_to_service(MIDI_SETTING);
    panel_push();
    assert(page==MIDI_VIEW && !mp.field);
    test_midi_lists();
    unsigned channel=llp_edit.channel;
    panel_turn(1); chain_panel_back();
    assert(page==SETTINGS_GROUP && llp_edit.channel==channel);
    for (unsigned i=0;i<setup_count();++i) assert(strcmp(setup_item(i)->name,"Effect chain"));
    chain_panel_back(); assert(page==SETTINGS_HUB);
    panel_turn(1); panel_push(); turn_to_service(CPU_SERVICE); panel_push();
    assert(page==CPU_VIEW && setup_cursor==setup_count()-2);
    chain_panel_back();
    turn_to_service(LOGO_SERVICE);
    panel_push();
    assert(page==EDIT_VALUE && service==LOGO_SERVICE);
    chain_panel_back(); assert(page==SETTINGS_GROUP && setup_group==GLOBAL_GROUP);
    turn_to_service(MIDI_SETTING);
    panel_push();
    assert(page==MIDI_VIEW && !mp.field);
    frame(2260,50);
    assert(!strcmp(glass[1][0].text,"RX CHANNEL") && !strcmp(glass[4][0].text,"SCENE NEXT"));
    assert(glass[1][0].bg==YEL && glass[1][1].bg==WHT);
    panel_turn(-1); frame(2261,50);
    assert(!strcmp(glass[4][0].text,"BANK NEXT") && glass[4][0].bg==YEL);
    assert(!strcmp(glass[3][0].text,"BANK PREV"));
    assert(midi_global.value[8]==MIDI_OFF && midi_global.value[9]==MIDI_OFF);
    panel_turn(-1); panel_turn(-1); frame(2261,50);
    assert(!strcmp(glass[3][0].text,"TUNER") && glass[3][0].bg==YEL);
    panel_push(); frame(2262,50);
    assert(glass[3][1].bg==YEL && glass[3][0].bg==WHT);
    check_frame(2263,50);
    for (unsigned i=0;i<130 && mp.value!=MIDI_LEARN;++i) panel_turn(1);
    panel_push(); frame(2264,50);
    assert(llp_learning && !strcmp(glass[5][0].text,"Move CC   Push: cancel"));
    panel_push();
    assert(!llp_learning && !mp.editing);
    chain_panel_back();
    chain_panel_back(); assert(page==SETTINGS_HUB);
    panel_turn(1); assert(setup_group==MASTER_EQ_ENTRY);
    panel_push(); assert(page==MASTER_EQ_VIEW && master_eq_edit);
    chain_panel_back(); assert(page==MASTER_EQ_VIEW && !master_eq_edit);
    chain_panel_back(); assert(page==SETTINGS_HUB && setup_group==MASTER_EQ_ENTRY);
    panel_turn(1);
#if COMPUTE_BLE
    assert(setup_group==BT_ENTRY);
    panel_turn(1);
#endif
    assert(setup_group==ABOUT_ENTRY);
    status_bar(78,DMA48_8,0,50,1890);
    memcpy(reference_frame,framebuffer,24*sizeof *framebuffer);
    panel_push(); assert(page==ABOUT_VIEW);
    status_bar(78,DMA48_8,1,50,1900);
    for (unsigned i=0;i<16;++i) ui_graphic(50,0,0,1900+i);
    assert(ui_screen==ABOUT_SCREEN);
    status_bar(78,DMA48_8,0,50,1918);
    for (unsigned y=0;y<15;y++) for (unsigned x=0;x<240;x++)
        assert(framebuffer[y][x]==BLK);
    for (unsigned y=0;y<36;y++) for (unsigned x=0;x<162;x++) {
        unsigned bit=logo_bits[y/6*LOGO_STRIDE+x/48] & (128u>>(x/6%8));
        assert(framebuffer[15+y][39+x]==(bit ? COMPUTE_YELLOW : BLK));
    }
    panel_push(); assert(page==SETTINGS_HUB && setup_group==ABOUT_ENTRY);
    status_bar(78,DMA48_8,0,50,1940);
    assert(!memcmp(reference_frame,framebuffer,24*sizeof *framebuffer));
    frame(1940,50); check_frame(2000,50);
    keys_at(KEY_HOME,2300); keys_at(0,2340); keys_at(0,2620);
    assert(page==CHAIN_VIEW && !live_mode);
    panel_effect_open(0);
    keys_at(KEY_HOME,2700); keys_at(0,2740); keys_at(0,3020);
    assert(page==CHAIN_VIEW && !live_mode);
    keys_at(KEY_FX,3100); keys_at(KEY_FX,3810); assert(page==CHAIN_VIEW && chain_cursor==0);
    keys_at(KEY_FX,4510); keys_at(0,4540);
    assert(page==DIRECT_VIEW && direct_level==DIRECT_REPLACE && direct_slot==(unsigned)shortcut_slot(0));
    keys_at(FEET,4600); keys_at(FEET,5310); keys_at(0,5350);
    assert(page==TUNER);
    uint8_t cp[7]={CP_STATE,1}, snap[40];
    unsigned snap_size;
    assert(!editor_exchange(cp,sizeof cp,snap,&snap_size));
    assert(tuning && m3_available() && snap_size==5 && snap[0]==2 && snap[1]==255);
    tuner.note=69; tuner.cents=-3;
    assert(!editor_exchange(cp,sizeof cp,snap,&snap_size) && snap[1]==69 && (int8_t)snap[2]==-3 && fx_u16(snap+3)==440);
    cp[0]=CP_ACTION; cp[5]=CP_TUNER_OFF;
    assert(!editor_exchange(cp,sizeof cp,snap,&snap_size) && !tuning && page==CHAIN_VIEW && snap_size==39 && !snap[0]);
    cp[5]=CP_TUNER_ON;
    assert(!editor_exchange(cp,sizeof cp,snap,&snap_size) && tuning && snap_size==5 && snap[1]==255);
    keys_at(FOOT_UP,3600); keys_at(0,3650);
    cp[0]=CP_STATE; cp[5]=0;
    assert(!editor_exchange(cp,sizeof cp,snap,&snap_size) && !snap[0] && snap_size==39 && !tuning);
    panel_open_tuner();
    assert(tuner.reference_offset==0);
    for (unsigned i=0;i<60;++i) panel_turn(-1);
    assert(TUNE_A4_DEFAULT+tuner.reference_offset==TUNE_A4_MIN);
    for (unsigned i=0;i<60;++i) panel_turn(1);
    assert(TUNE_A4_DEFAULT+tuner.reference_offset==TUNE_A4_MAX);
    tuner_prefs_service(); assert(!saved_reference_offset);
    panel_home(); tuner_prefs_service();
    tuner.reference_offset=0;
    int paused_mode=store_pause_audio();
    prefs_load();
    store_resume_audio(paused_mode);
    assert(TUNE_A4_DEFAULT+tuner.reference_offset==TUNE_A4_MAX);
    panel_open_tuner();
    while (tuner.reference_offset) panel_turn(-1);
    panel_home(); tuner_prefs_service();
    assert(!saved_reference_offset);
    assert(!llp_scene(current_scene));
    const int mode_order[]={DMA48_16,DMA48_32,DMA48_64,DMA48_128,DMA48_8};
    const char *const labels[]={"1.1 ms","1.8 ms","3.1 ms","5.8 ms","0.8 ms"};
    assert(!strcmp(latency_labels[0],"MINIMAL"));
    assert(!strcmp(global_label(GLOBAL_LATENCY,0),"PRESET"));
    assert(!strcmp(global_label(GLOBAL_LATENCY,1),"AUTO SAFE"));
    for (unsigned i=2;i<=4;++i) assert(!strcmp(global_label(GLOBAL_LATENCY,i),labels[i-1]));
    const unsigned views[]={PLAY,FX_VIEW,FX_EDIT,CPU_VIEW,PLAY};
    for (unsigned i=0;i<5;++i) {
        page=views[i]; live_mode=i==4;
        status_bar(78,mode_order[i],i==2,50,1000+i);
        memcpy(reference_frame,framebuffer,sizeof framebuffer);
        assert(ft_width(&FT_SM,labels[i])<=55);
        ft_box(page==PLAY ? 78 : 128,4,55,labels[i],&FT_SM,UI_DIM,BLK,1);
        assert(!memcmp(reference_frame,framebuffer,sizeof framebuffer));
    }
    ui_pixels=0; status_bar(78,DMA48_8,0,50,1010); assert(!ui_pixels);
    status_bar(78,-1,0,50,1011);
    for (unsigned y=4;y<4u+FT_SM.h;y++)
        for (unsigned x=128;x<183;x++) assert(framebuffer[y][x]==BLK);
    live_mode=0;
    lcd_rect(0,0,240,240,BLK);
    wordmark_strip(0,LOGO_W,COMPUTE_YELLOW);
    unsigned phase=8;
    for (unsigned ms=0;ms<1250;ms+=10) {
        unsigned pixels=ui_pixels, edges=led_edges, old=phase;
        phase=startup_step(ms,phase);
        assert(phase==ms/160 && leds_byte==(uint8_t)~(phase==7 ? 127u : 1u<<phase));
        assert(ui_pixels-pixels<=2*24*48);
        if (old==phase) assert(edges==led_edges && pixels==ui_pixels);
        for (unsigned y=0;y<240;++y)
            for (unsigned x=0;x<240;++x) {
                unsigned col=x-(240-LOGO_W)/2, row=y-(240-LOGO_H)/2;
                unsigned bit=col<LOGO_W && row<LOGO_H &&
                    (logo_bits[row/8*LOGO_STRIDE+col/64] & (128u>>(col/8%8)));
                assert(framebuffer[y][x]==(bit ? (col/32==phase ? WHT : COMPUTE_YELLOW) : BLK));
            }
    }
    for (unsigned tick=0;tick<8;++tick) {
        unsigned started=adc_starts;
        for (unsigned i=0;i<7;++i) {
            // The first battery conversion after changing channels is stale.
            adc_value=i==5 ? 1023 : 570+(tick&1);
            panel_sample(10*tick+i);
        }
        assert(adc_starts==started+6 && panel_master_sample()==512 && analog_key==KEY_DLY);
        assert(battery==(tick<7 ? -1 : 39));
    }
    for (unsigned tick=0;tick<8;++tick) {
        adc_value=630;
        for (unsigned i=0;i<7;++i) panel_sample(2010+10*tick+i);
        assert(panel_master_sample()==512);
    }
    assert(battery==53);
    for (unsigned i=0;i<5;++i) panel_sample(4020+i);
    assert(sar_phase==SAR_BATTERY_DISCARD && adc_active);
    adc_ready=0;
    panel_sample(4027);
    assert(!adc_aborts);
    panel_sample(4028);
    assert(adc_aborts==1 && !adc_active && battery==53 && panel_master_sample()==512);
    panel_sample(4030);
    assert(adc_active && adc_channel==9);
    panel_sample(4050);
    assert(adc_aborts==2 && !adc_active && panel_master_sample()==-1);
    adc_ready=1;
    analog_key=0;
    assert(ladder_decode(617)==KEY_CAB && ladder_decode(788)==KEY_REV && !ladder_decode(1023));
    panel_home(); service=CHAIN_SERVICE;
    frame(100,50); ui_pixels=0;
    frame(200,50); assert(!ui_pixels);
    frame(300,51); assert(!ui_pixels); // Master changes only its transient status field.
    chain_panel_open(); assert(page==CHAIN_VIEW); frame(400,51);
    while (chain_cursor!=0) panel_turn(1);
    panel_push(); panel_push();
    assert(page==FX_VIEW); frame(500,51);
    panel_push(); panel_adjust(1,1); frame(600,51);
    chain_panel_back(); assert(page==FX_VIEW);
    chain_panel_back(); assert(page==CHAIN_VIEW && chain_level==CH_ACTION && chain_field==CH_PARAMS);
    chain_panel_back(); assert(working_screen()); frame(700,51);
    assert(!set_latency(DMA48_8,80));
    unsigned opened=opens, faults=dma.stats->faults, transfers=dma.stats->transfers;
    ui_pixels=0;
    clock_display=1;
    double_home();
    assert(page==LLP_VIEW);
    peak=frame(800,51);
    clock_display=0;
    assert(peak<22000 && ui_pixels<51840 && opens==opened && dma.stats->faults==faults);
    assert(active_mode==DMA48_8 && dma.stats->transfers>transfers && back_paint_ticks && !back_paint_pending);
    printf("HOME chain -> presets: %u total pixels, %u max per pass, %u DMA8 transfers during LCD writes, no new faults\n",
        ui_pixels,peak,dma.stats->transfers-transfers);
    unsigned back_total=ui_pixels;
    check_frame(860,51);
    frame(900,51); assert(ui_screen==4);
    llp_field=LLP_LOAD; llp_panel_push(); llp_value=39;
    frame(1000,51); assert(strstr(glass[3][0].text,"39"));
    keys_at(KEY_HOME,1500); keys_at(KEY_HOME,2210); keys_at(0,2240); frame(1100,51);
    assert(ui_screen==5 && page==SETTINGS_HUB);
    panel_push(); turn_to_service(BUTTON_SERVICE);
    panel_push(); button_index=5; panel_push();
    button_target=1; panel_push(); assert(assigned_slot(5)==0);
    assert(llp_active>=0 && !llp_save(llp_active,0));
    unsigned saved=llp_active;
    slot_set_buttons(&llp_edit.slot[0],0);
    assert(!llp_apply(saved) && assigned_slot(5)==0);
    panel_home(); panel_shortcut(5);
    assert(page==FX_VIEW && fx_selected==0);
    unsigned before=fx_live.enabled;
    panel_shortcut(5); assert(before==fx_live.enabled && page==FX_VIEW);
    leds_init(); panel_lights(1190);
    assert(!!(leds_byte&64)==!(fx_live.enabled&1));
    unsigned edges=led_edges;
    panel_lights(1250); assert(edges==led_edges);
    llp_capture(&llp_edit);
    assert(slot_buttons(&llp_edit.slot[0]) & 32);
    // Manual targets also drive the LEDs. MOD still modifies the encoder.
    static const unsigned keys[]={KEY_FX,KEY_AMP,KEY_MOD,KEY_DLY,KEY_REV,KEY_CAB};
    slot_set_buttons(&llp_edit.slot[0],63);
    for (unsigned i=0;i<6;++i) {
        panel_home();
        panel_buttons(keys[i],0); panel_buttons(keys[i],0);
        panel_buttons(0,1000); panel_buttons(0,1000);
        assert(page==FX_VIEW && fx_selected==0);
    }
    panel_push(); assert(page==FX_EDIT);
    before=fx_live.enabled;
    panel_buttons(KEY_MOD,0); panel_buttons(KEY_MOD,0);
    FM1_PR(FM1_PH,FM1_IN)=idle_ph^PH_MOD;
    static const unsigned quadrature[]={1,3,2,0};
    enc_last=enc_partial=0;
    for (unsigned i=0;i<4;++i) { FM1_PR(FM1_PC,FM1_IN)=quadrature[i]; panel_encoder_tick(); }
    assert(mod_used);
    FM1_PR(FM1_PH,FM1_IN)=idle_ph;
    panel_buttons(0,1000); panel_buttons(0,1000);
    assert(page==FX_EDIT && before==fx_live.enabled && !mod_used);
    test_tuner_screen();
    test_para_shift();
    test_library_categories();
    test_direct_access();
    test_preset_review();
    test_working_preset();
    test_serial_window();
    test_horizontal_chain();
    // Render a full bank of tiles, including repeated module descriptors.
    FxSetup saved_setup=fx_live;
    for (unsigned i=0;i<FX_SLOTS;++i) fx_live.slot[i]=fx_live.slot[0];
    chain_panel_open(); chain_cursor=FX_SLOTS-1;
    frame(1170,51);
    assert(glass[0][2].text[0] && glass[0][1].bg==BLK && strstr(glass[1][1].text,"16/16"));
    assert(glass[3][3].bar_color==glass[3][3].bg);
    check_frame(1230,51);
    fx_live=saved_setup;
    fx_live.slot[FX_SLOTS-1]=0;
    llp_missing|=1u<<(FX_SLOTS-1);
    chain_panel_open();
    while (chain_cursor!=FX_SLOTS-1) panel_turn(1);
    frame(1320,51); assert(!strcmp(glass[4][0].text,"Missing LLFX"));
    fx_live.parallel=1; chain_cursor=CH_TITLE; panel_dirty=1; frame(1400,51); assert(!strcmp(glass[1][1].text,"Parallel"));
    printf("PASS five graphical views, all slots, buttons and incremental back (%u pixels)\n",back_total);
    test_idle_chain();
}
