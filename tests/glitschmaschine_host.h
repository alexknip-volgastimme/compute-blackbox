// SPDX-License-Identifier: GPL-3.0-only
// Exercise GLITSCHMASCHINE through the M8 Flash loader, editor and LLP path.
static int test_glitschmaschine_host(char **paths)
{
    wet_fft_failed=1; // Host has no FFT registers. COMPUMULATOR covers accelerated CAB.
    unsigned n = read_file(paths[1],fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,n));
    memset(nor,0xff,sizeof nor);
    store_supported = require_drained = 1;
    assert(!llp_boot() && !store_mount());
    assert(!store_change(fx_u32(fx_transfer+12),fx_transfer,n,0));
    assert(!fx_install(fx_transfer,n,0,0));
    mode_is(8);
    FxInstance *inst = fx_live.slot[0];
    assert(inst->category==LLFX_CAT_SFX && llfx_categories[inst->category].color==0xeaca);
    const uint8_t fields[] = {1,1,3,23,0,72,36,24,15,92,54,1,35,112,1,57};
    unsigned foot_source=fixture_control_index(inst,"FOOT SOURCE");
    unsigned foot_cc=fixture_control_index(inst,"FOOT CC");
    assert(foot_source==sizeof fields && foot_cc==sizeof fields+1);
    assert(fixture_control_index(inst,"WET")==12 && fixture_control_index(inst,"DRY")==15);
    assert(fx_get(inst,12)==61 && fx_get(inst,15)==0);
    static const uint8_t levels[][2]={{49,59},{59,49},{60,45}};
    MicroRecord row;
    for (unsigned i=0;i<3;i++) {
        assert(!micro_row(inst,i,&row) && !micro_apply(inst,&row));
        assert(fx_get(inst,12)==levels[i][0] && fx_get(inst,15)==levels[i][1]);
    }
    char display[18];
    for (unsigned sync=0;sync<=18;++sync) {
        assert(!editor_action(ED_PARAM,(uint8_t[]){0,2,sync,0},4));
        assert(fx_view_control(inst,4).max==(sync ? 29 : 23));
        for (unsigned k=3;k<=4;++k) for (unsigned v=0;v<(k==3?24:30);++v) {
            const char *raw=fx_choice(inst->image,k,v);
            const char *split=strchr(raw,' ');
            assert(split);
            const char *value=fx_panel_choice(inst,k,v,display);
            if (sync) assert(!strcmp(value,split+1));
            else {
                char expected[18];
                snprintf(expected,sizeof expected,"%s%.*s ms",*raw=='.'?"0":"",(int)strspn(raw,"0123456789."),raw);
                assert(!strcmp(value,expected));
            }
        }
    }
    assert(!strcmp(fx_choice(inst->image,13,112),"+12 dB"));
    for (unsigned i=0; i<sizeof fields; ++i)
        assert(!editor_action(ED_PARAM,(uint8_t[]){0,i,fields[i],0},4));
    panel_effect_open(0);
    fx_field=fixture_control_index(inst,"GRAIN");
    panel_push();
    llp_learn(0,2);
    llp_midi(0x0037b00b);
    llp_midi(0x0037b00b);
    frame(20,50);
    assert(!fx_get(inst,2) && !strcmp(glass[3][0].text,"768 ms"));
    llp_midi(0x7f37b00b);
    frame(60,50);
    assert(fx_get(inst,2)==18 && !strcmp(glass[3][0].text,"1/1D"));
    panel_home();
    assert(!editor_action(ED_PARAM,(uint8_t[]){0,2,fields[2],0},4));
    assert(!llp_set_bpm(73));
    assert(!llp_save(0,1) && !llp_scene(1));
    slot_set_buttons(&llp_edit.slot[0],1u); // holding FX toggles its bound module
    assert(assigned_slot(0)==0);
    panel_effect_open(0);
    unsigned hold=fixture_control_index(inst,"HOLD");
    fx_field=hold;
    keys_at(KEY_FX,0); keys_at(KEY_FX,710); keys_at(0,740);
    frame(750,50);
    assert(page==FX_VIEW && fx_field==hold && !fx_live.enabled && !strcmp(glass[1][2].text,"BYP"));
    panel_push();
    keys_at(KEY_FX,800); keys_at(KEY_FX,1510); keys_at(0,1540);
    frame(1550,50);
    assert(page==FX_EDIT && fx_field==hold && fx_live.enabled==1 && !strcmp(glass[1][2].text,"ON"));
    chain_panel_open();
    keys_at(KEY_PUSH,100); keys_at(0,150);
    frame(160,50);
    assert(!fx_live.enabled && page==CHAIN_VIEW && strstr(glass[1][1].text," BYP"));
    keys_at(KEY_PUSH,300); keys_at(0,350);
    frame(360,50);
    assert(fx_live.enabled==1 && strstr(glass[1][1].text," ON"));
    keys_at(KEY_PUSH,500); keys_at(KEY_PUSH,1210); keys_at(0,1250);
    assert(chain_level==CH_ACTION && fx_live.enabled==1);
    chain_panel_back();
    keys_at(KEY_PUSH,1400); panel_turn(1); keys_at(0,1450);
    assert(fx_live.enabled==1 && chain_level==CH_BLOCKS);
    panel_turn(-1);
    keys_at(KEY_PUSH,1600); keys_at(0,1650);
    assert(!fx_live.enabled && !llp_save(0,0));
    assert(!llp_scene(0) && fx_live.enabled == 1);
    assert(!llp_save(0,0));
    assert(store_pause_audio() >= 0 && llp_boot());
    inst = fx_live.slot[0];
    assert(!strcmp(fx_panel_choice(inst,3,fx_get(inst,3),display),"1/1D"));
    assert(llp_packed(&llp_edit.slot[0]) && llfx_master_bpm(inst->value) == 73);
    for (unsigned i=0; i<sizeof fields; ++i) assert(fx_get(inst,i) == fields[i]);
    // Published v10/v11 N4 snapshot. MIX 50 must not turn into a dB index.
    LlpPreset previous=llp_edit;
    memset(previous.extra[0],0,sizeof previous.extra[0]);
    previous.slot[0].count=17;
    previous.slot[0].reserved[0]='N';
    const uint8_t values[16]={1,1,3,23,20,72,36,24,15,92,54,1,50,112,0xbd,2};
    memcpy(previous.slot[0].parameter,values,sizeof values);
    llp_restore_controls(inst,&previous,0);
    assert(fx_get(inst,2)==3 && fx_get(inst,4)==20 && fx_get(inst,12)==61 && fx_get(inst,15)==0);
    assert(fx_get(inst,13)==112 && fx_get(inst,14)==1);
    assert(fx_get(inst,foot_source)==2 && fx_get(inst,foot_cc)==87);
    row=(MicroRecord){.id=0x474c4954,.count=17,.schema=0x24116bb3};
    memcpy(row.values,values,sizeof values);
    fx_put(inst->image,inst->value,12,23);
    assert(!micro_apply(inst,&row) && fx_get(inst,12)==61 && fx_get(inst,15)==0);
    fx_put(inst->image,inst->value,2,0);
    assert(fx_display_value(inst,4)==20 && !strcmp(fx_panel_choice(inst,4,20,display),"464 ms"));
    fx_put(inst->image,inst->value,4,29);
    assert(fx_display_value(inst,4)==0);
    // P4 predates native Sync. The legacy layout preserves the binary
    // clock value and both grain coordinates. Re-select the division on upgrade.
    LlpPreset legacy=llp_edit;
    static const uint8_t old_controls[]={0x00, 0x01, 0x01, 0x11, 0x07, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x00, 0x64, 0x64, 0x00, 0x00};
    static const uint16_t migrated[]={0, 1, 1, 17, 7, 0, 0, 40, 0, 0, 0, 0, 61, 100, 0, 0};
    memcpy(legacy.slot[0].parameter,old_controls,sizeof old_controls);
    memset(legacy.extra[0],0,sizeof legacy.extra[0]);
    legacy.slot[0].count=15;
    legacy.slot[0].reserved[0]='P';
    int previous_mode=store_pause_audio();
    assert(previous_mode>=0 && !llp_write(1,legacy.scene,&legacy) && store_resume_audio(previous_mode));
    assert(!llp_apply(1));
    inst=fx_live.slot[0];
    for (unsigned k=0;k<sizeof migrated/sizeof migrated[0]; ++k)
        assert(fx_get(inst,k)==migrated[k]);
    assert(!fx_get(inst,foot_source) && !fx_get(inst,foot_cc));
    assert(!llp_save(1,0) && llp_edit.slot[0].reserved[0]=='Y');
    assert(!llp_apply(1) && !llp_apply(0));
    inst=fx_live.slot[0];
    assert(fx_live.enabled == 1 && !llp_scene(1) && !fx_live.enabled);
    assert(!llp_scene(0) && fx_live.enabled == 1);
    panel_home(); live_mode=1;
    uint8_t presses=llfx_foot_presses(inst->value,LLFX_FOOT_UP);
    keys_at(FOOT_UP,2000);
    assert(!inst->contacts && !inst->value[LLFX_FOOT_HELD]);
    keys_at(0,2299);
    assert(llp_edit.scene==1 && !fx_live.enabled && !inst->value[LLFX_FOOT_HELD]);
    assert(llfx_foot_presses(inst->value,LLFX_FOOT_UP)==presses);
    keys_at(FOOT_DOWN,2400); keys_at(0,2450);
    assert(llp_edit.scene==0 && fx_live.enabled);
    keys_at(FOOT_UP,2500); keys_at(FOOT_UP,2800);
    assert(inst->value[LLFX_FOOT_HELD] && llfx_foot_presses(inst->value,LLFX_FOOT_UP)==(uint8_t)(presses+1));
    keys_at(0,2801);
    assert(llp_edit.scene==0 && !inst->value[LLFX_FOOT_HELD]);
    keys_at(FOOT_DOWN,2900); keys_at(0,2940);
    assert(llp_edit.scene==3);
    keys_at(FOOT_UP,3000); keys_at(0,3040);
    assert(llp_edit.scene==0 && !inst->value[LLFX_FOOT_HELD]);
    live_mode=0;
    // End the latched freeze before measuring the live audio route.
    assert(!editor_action(ED_PARAM,(uint8_t[]){0,1,0,0},4));
    amp_size=read_file(paths[2],amp_file,sizeof amp_file);
    assert(!fx_install(amp_file,amp_size,1,0) && fx_live.slot[1]->process==ritmik_process);
    static uint8_t ir[LIR_MAX],cab[16000];
    unsigned ir_size=read_file(paths[4],ir,sizeof ir);
    assert(!persist_ir(ir,ir_size,11));
    n=read_file(paths[3],cab,sizeof cab);
    assert(!fx_install(cab,n,2,0));
    FxInstance *cabinet=fx_live.slot[2];
    assert(cabinet->head && cabinet->tail);
    fx_put(cabinet->image,cabinet->value,3,1);
    split_service();
    assert(spl.long_on && spl.state && fx_live.enabled==7);
    mode_is(8);
    Master unity={.gain=GAIN_ONE,.position=50};
    int32_t audio[16],output[16];
    unsigned faults=dma.stats->faults, jobs=completed;
    int audible=0;
    for (unsigned i=0;i<1024;++i) {
        for (unsigned j=0;j<16;++j) audio[j]=((i+j)&31)*3000;
        m3_transfer(&unity,audio,output,16);
        run_job();
        for (unsigned j=0;j<16;++j) audible |= output[j];
    }
    assert(audible && completed>jobs && dma.stats->faults==faults && spl.long_on);
    mode_is(8);
    // Force an actual state-allocation rejection through the panel's Add path.
    // The existing three-device route must survive the failed addition.
    unsigned slot=3;
    while (fx_room(&fx_live,fx_state_bytes(inst->image),1)) {
        assert(!fx_install(inst->image,fx_u32(inst->image+8),slot++,0));
    }
    chain_panel_open();
    chain_cursor=slot;
    chain_level=CH_LIBRARY;
    add_menu_open(0);
    chain_choice=LLFX_CAT_SFX;
    assert(add_candidate(chain_choice));
    add_select_category(&chain_choice);
    while (library.entries[panel_index.modules[chain_choice]].id!=fx_u32(inst->image+12))
        chain_choice=add_step(chain_choice,1);
    chain_panel_push();
    assert(!fx_live.slot[slot] && !strcmp(chain_message,"No contiguous state RAM"));
    assert(fx_live.slot[0]==inst && fx_live.slot[2]==cabinet);
    puts("PASS GLITSCHMASCHINE + RITMIK AMP + long CAB, DMA8 and panel RAM rejection");
    puts("PASS GLITSCHMASCHINE in the M8 model: Flash install, DMA8, editor, preset recall, BPM and scenes");
    return 0;
}
