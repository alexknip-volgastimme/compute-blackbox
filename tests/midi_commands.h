// SPDX-License-Identifier: GPL-3.0-only
static void controller(unsigned source,unsigned key,unsigned value)
{
    LlfxMidiEvent event={.source=source,.length=3,.bytes={0xb0,key,value}};
    midi_ingest(&event,usb_ms,usb_ms);
}

static int test_commands(const char *file)
{
    memset(nor,255,sizeof nor);
    store_supported=require_drained=1;
    assert(!llp_boot() && !store_mount());
    assert(!memcmp(midi_global.value,(uint8_t[]){0,16,20,21,22,23,17,24},8));
    // Simulate an existing install with per-preset controllers on 21/22.
    assert(!midi_global_set(MIDI_SCENE_NEXT,MIDI_OFF));
    assert(!midi_global_set(MIDI_PRESET_PREV,MIDI_OFF));
    assert(!midi_global_set(MIDI_PRESET_NEXT,MIDI_OFF));
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,n));
    assert(!store_edit(fx_u32(fx_transfer+12),fx_transfer,n,0));
    assert(!chain_add(0,0) && !chain_add(0,1));
    FxInstance *a=fx_live.slot[0], *b=fx_live.slot[1];
    assert(a && b && a!=b && a->foot_cc && b->foot_cc);
    unsigned cc=a->foot_cc-1, source=cc-1;
    assert(!fx_get(a,source) && !fx_edit_control(a,source,2,0));
    assert(!fx_edit_control(b,source,1,0) && !fx_edit_control(b,cc,19,0));
    page=FX_EDIT;
    fx_selected=0; fx_field=cc; fx_menu=0;
    panel_effect_turn(-1,0);
    assert(llp_learning==LEARN_FOOT && fx_get(a,cc)==0);
    panel_effect_turn(1,0);
    assert(!llp_learning);
    unsigned rev=editor_revision();
    assert(!editor_action(ED_LEARN,(uint8_t[]){LEARN_FOOT,0,0},3));
    controller(1,18,127);
    assert(!llp_learning && fx_get(a,cc)==18 && !a->contacts && rev!=editor_revision());
    controller(1,18,0); controller(1,18,64); controller(1,18,127);
    assert(a->contacts && !b->contacts && a->value[LLFX_FOOT_PRESSES]==1);
    fx_foot(0,FX_FOOT_PRESS);
    midi_disconnect(1);
    assert(a->contacts==1 && a->value[LLFX_FOOT_PRESSES]==1 && !b->contacts);
    fx_foot(0,FX_FOOT_RELEASE);
    assert(!a->contacts && !a->value[LLFX_FOOT_HELD]);
    controller(0,19,127); controller(1,19,127); midi_disconnect(1);
    assert(b->contacts && b->value[LLFX_FOOT_PRESSES]==1);
    assert(!midi_arm(LEARN_GLOBAL,0,MIDI_TUNER));
    controller(0,19,0);
    assert(!b->contacts && midi_global.value[MIDI_TUNER]==19);
    assert(midi_global_set(MIDI_TAP,19)==FX_ORDER);
    assert(!midi_global_set(MIDI_TUNER,MIDI_OFF));
    controller(1,19,127);
    assert(b->contacts && !fx_edit_control(b,source,3,0) && !b->contacts);
    assert(!fx_edit_control(b,source,1,0));
    assert(!midi_map(0,0,1,21,1,10,90));
    assert(!midi_map(1,1,1,21,1,80,20));
    assert(!midi_map(2,0,MIDI_BYPASS,22,1,0,0));
    assert(!midi_map(3,1,MIDI_BYPASS,22,0,0,0));
    controller(0,21,127);
    assert(fx_get(a,1)==90 && fx_get(b,1)==20);
    controller(0,21,0);
    assert(fx_get(a,1)==10 && fx_get(b,1)==80);
    controller(1,22,127); controller(1,22,127);
    assert(fx_live.enabled==2);
    controller(1,22,63);
    assert(!fx_live.enabled);
    controller(1,22,64);
    assert(fx_live.enabled==3);
    assert(!llp_save(0,1));
    int mode=store_pause_audio();
    assert(mode!=-2 && !llp_mount() && !llp_cache(0));
    LlpPreset check;
    uint8_t bytes[LLP5_FILE_BYTES];
    llp_encode(bytes,sizeof bytes,&llp_bank.preset[0]);
    assert(!llp_decode(bytes,sizeof bytes,&check) && check.custom==7 && check.range[1].lo==80);
    bytes[711]^=1; assert(llp_decode(bytes,sizeof bytes,&check)==FX_FORMAT);
    // Simulate LLW1, power loss during rotation, retry and cold remount.
    LlpWorking old={.magic=LLP_WORK_OLD,.sequence=10,.preset=llp_edit}, next;
    unsigned len=20+LLP4_PRESET_BYTES, crc=llp_crc(&old,len);
    memset(nor+LLP_WORK_LO,255,LLP_WORK_HI-LLP_WORK_LO);
    memcpy(nor+LLP_WORK_LO,&old,len-4);
    memcpy(nor+LLP_WORK_LO+len-4,&crc,4);
    assert(!llp_work_mount(&next) && next.sequence==10 && !next.preset.custom);
    fraction=1; cut_at=mutations+2;
    assert(llp_work_write(&old)==FX_IO);
    cut_at=0;
    assert(!llp_work_mount(&next) && next.sequence==10);
    assert(!llp_work_write(&old) && !llp_work_mount(&next) && next.sequence==11 && next.preset.custom==7);
    assert(store_resume_audio(mode) && !llp_apply(0));
    assert(fx_get(fx_live.slot[1],cc)==19 && fx_get(fx_live.slot[0],source)==2);
    assert(!midi_global_set(MIDI_SCENE_NEXT,21));
    controller(1,21,127); controller(1,21,127); controller(1,21,0);
    assert(llp_edit.scene==1 && fx_get(fx_live.slot[0],1)==10);
    assert(!midi_global_set(MIDI_SCENE_PREV,23));
    controller(1,23,127); controller(1,23,0); controller(1,23,127);
    assert(llp_edit.scene==3);
    assert(!midi_global_set(0,16));
    llp_midi(0x0210bf0b);
    assert(llp_edit.scene==2);
    assert(!midi_global_set(MIDI_TAP,24));
    midi_command(1,1000,0x7f18b00b); midi_command(1,1030,0x0018b00b);
    midi_command(1,1600,0x7f18b00b);
    assert(master_bpm==100);
    assert(!midi_global_set(MIDI_TUNER,25));
    controller(1,25,127); controller(1,25,0); assert(page==TUNER);
    controller(1,25,127); assert(page!=TUNER);
    puts("PASS MIDI ranges, global priority, BLE Learn, BOTH, disconnect, DIRECT/TOGGLE, OMNI, TAP, tuner, LLP5 and interrupted LLW1 migration");
    return 0;
}
