// SPDX-License-Identifier: GPL-3.0-only
// Run the packaged schema through the firmware's controls, NOR and LLP transport.
static void ps_edit(unsigned field,unsigned value)
{
    assert(!editor_action(ED_PARAM,(uint8_t[]){0,field,value,value>>8},4));
}

static int test_ui_probe(const char *path)
{
    unsigned n=read_file(path,fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,n));
    FxInstance inst={.image=fx_transfer};
    unsigned selector=fx_seq_ref(&inst,0)-1;
    assert(selector==9 && fx_step_index(&inst,1)==7 && fx_step_index(&inst,18)==8);
    assert(!fx_writable(&inst,0) && !fx_writable(&inst,10));
    assert(fx_display_value(&inst,1)==23 && !fx_writable(&inst,1));
    fx_copy_factory(&inst);
    assert(fx_get(&inst,selector)==4 && fx_get(&inst,1)==23 && fx_get(&inst,18)==24);
    assert(fx_writable(&inst,0) && fx_view_control(&inst,0).max==1 && !fx_writable(&inst,10));
    uint8_t *u=(uint8_t *)fx_ui(inst.image);
    assert(u[0]==2 && u[1]==3);
    fx_live.slot[0]=&inst;
    fx_selected=0;
    fx_field=1;
    seq_open(&inst);
    assert(seq_current() && seq.length==16 && !seq.length_ref);
    sequence_draw(100);
    panel_adjust(-1,ENC_PARA);
    assert(!seq.resizing && seq.length==16 && !seq.cursor);
    seq_exit();
    u[6]=u[7]; // duplicate an assigned step, with a valid outer CRC
    uint32_t crc=fx_crc32(fx_transfer,n-4);
    memcpy(fx_transfer+n-4,&crc,4);
    assert(fx_validate(fx_transfer,n)==FX_FORMAT);
    puts("PASS independent sequencer layout, read-only and conditional controls, pattern binding and damaged metadata");
    return 0;
}

static int test_sequence32(const char *path)
{
    unsigned n=read_file(path,fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,n));
    uint8_t mailbox=0;
    FxInstance inst={.image=fx_transfer,.state=&mailbox}, other=inst;
    fx_live.slot[0]=&inst; fx_live.slot[1]=&other; fx_live.enabled=3;
    unsigned lengths[]={2,8,9,16,17,24,32};
    for (unsigned j=0;j<sizeof lengths/sizeof *lengths;++j) {
        unsigned length=lengths[j];
        for (unsigned i=0;i<32;++i) fx_put(inst.image,inst.value,i,2);
        fx_put(inst.image,inst.value,32,length);
        panel_effect_open(0); fx_field=31;
        keys_at(KEY_PUSH,100); keys_at(0,180);
        assert(page==SEQUENCE_VIEW && seq_current() && seq.length==length);
        for (unsigned k=0;k<length-1;++k) panel_adjust(1,0);
        assert(seq.cursor==length-1);
        keys_at(KEY_PUSH,200); keys_at(0,240);
        panel_adjust(1,0);
        unsigned last=32-length;
        assert(fx_get(&inst,last)==4 && fx_get(&other,last)==0);
        mailbox=1;
        sequence_draw(300); assert(seq.cursor==length-1);
        unsigned pixels=ui_pixels;
        mailbox=length; sequence_draw(400);
        assert(seq.cursor==length-1 && ui_pixels-pixels<=2*24*5);
        keys_at(KEY_PUSH,500);
        panel_adjust(-1,ENC_PARA);
        sequence_draw(550);
        assert(seq.resizing && seq.cursor==(length>2 ? length-2 : 1));
        keys_at(0,600);
        assert(page==SEQUENCE_VIEW && seq.mode==SEQ_VALUE && !seq.resizing);
        assert(fx_get(&inst,last)==4);
        keys_at(KEY_PUSH,1500); keys_at(0,1540);
        assert(page==SEQUENCE_VIEW && seq.mode==SEQ_SELECT);
        keys_at(KEY_PUSH,1550);
        panel_adjust(1,ENC_PARA);
        keys_at(0,1580);
        assert(seq.mode==SEQ_SELECT && !seq.resizing && seq.length==(length==2 ? 3 : length));
        keys_at(FOOT_UP,1600); keys_at(0,1640);
        assert(page==FX_VIEW && fx_get(&inst,last)==4);
        assert(fx_get(&inst,32)==(length==2 ? 3 : length));
        assert(!llfx_foot_held(inst.value,LLFX_FOOT_UP));
    }
    const unsigned exits[]={KEY_HOME,KEY_FX,KEY_AMP,KEY_MOD,KEY_DLY,KEY_REV,KEY_CAB,FOOT_DOWN,FOOT_UP,KEY_PUSH|KEY_FX};
    for (unsigned j=0;j<sizeof exits/sizeof *exits;++j) {
        fx_put(inst.image,inst.value,31,2);
        seq_open(&inst); seq_click(); seq_adjust(1,0);
        assert(fx_get(&inst,31)==4);
        if (j&1) assert(!editor_action(ED_PARAM,(uint8_t[]){0,31,6,0},4));
        keys_at(exits[j],1800); keys_at(exits[j],2800); keys_at(0,2840);
        assert(page==FX_VIEW && fx_get(&inst,31)==(j&1 ? 6u : 4u) && !tap_mode);
    }
    puts("PASS 2/8/9/16/17/24/32 steps, playhead, PARA length editing, all exit keys, retained local/remote edits");
    return 0;
}

static int test_pitsch_host(const char *path)
{
    unsigned n=read_file(path,fx_transfer,sizeof fx_transfer);
    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
    assert(!llp_boot() && !store_mount() && !fx_validate(fx_transfer,n));
    assert(!store_change(fx_u32(fx_transfer+12),fx_transfer,n,0));
    assert(!fx_install(fx_transfer,n,0,0));
    mode_is(8);
    FxInstance *inst=fx_live.slot[0];
    assert(fx_seq_ref(inst,0)==PS_PATTERN+1 && master_bpm==120 && fx_get(inst,PS_SYNC)==5);
    ps_edit(PS_RETRIG,1);
    Master unity={.gain=GAIN_ONE,.position=50};
    for (unsigned frames=8;frames<=16;frames+=8) {
        fx_input_attack(NULL,0,0); // begin with a rearmed detector
        int32_t in[32]={0}, out[32]={0};
        in[2*(frames-2)+1]=0xf00000; // negative 24-bit right-only input
        m3_transfer(&unity,in,out,frames*2);
        assert(inst->value[LLFX_INPUT_ATTACK]==frames-1);
        memset(in,0,sizeof in);
        m3_transfer(&unity,in,out,frames*2);
        assert(inst->value[LLFX_INPUT_ATTACK]==255);
    }
    panel_effect_open(0);
    edit_view();
    assert(!strcmp(target[0][0].text,"PITSCHMASCHINE") && target[0][0].shape==FX_TITLE);
    assert(ft_width(&FT_SM,target[0][0].text)<=target[0][0].width-12u);
    fx_clock_snapshot(inst);
    assert(llfx_sync_frames(inst->value,0)==6000.f);
    assert(fx_field_order(inst,0)==PS_MODE && fx_field_order(inst,1)==PS_ALGORITHM);
    assert(!fx_field_visible(inst,PS_FALL) && fx_view_control(inst,PS_MOMENTARY).max==1);
    for (unsigned mode=0;mode<4;++mode) {
        ps_edit(PS_MODE,mode);
        assert(fx_field_visible(inst,PS_MOM_RETRIG)==(mode==1 || mode==2));
        for (unsigned k=PS_FIRST_STEP;k<PS_COUNT;++k) assert(fx_field_visible(inst,k)==(mode==2));
    }
    ps_edit(PS_MODE,0); assert(fx_get(inst,PS_MOMENTARY)==2);
    assert(fx_field_visible(inst,PS_FALL) && fx_field_visible(inst,PS_GLISS_TIME));
    assert(!fx_foot(LLFX_FOOT_UP,FX_FOOT_PRESS) && llfx_foot_held(inst->value,LLFX_FOOT_UP));
    fx_foot(LLFX_FOOT_UP,FX_FOOT_RELEASE);
    assert(!llfx_foot_held(inst->value,LLFX_FOOT_UP));
    ps_edit(PS_MODE,2);
    assert(!fx_display_value(inst,PS_MOMENTARY) && !fx_foot(LLFX_FOOT_UP,FX_FOOT_PRESS));
    fx_foot(LLFX_FOOT_UP,FX_FOOT_RELEASE);
    ps_edit(PS_ALGORITHM,1); ps_edit(PS_FALL,13);
    ps_edit(PS_RATE,127);
    assert(fx_get(inst,PS_RATE)==127);
    fx_clock_snapshot(inst);
    assert(!fx_field_visible(inst,PS_SYNC) && !llfx_sync_frames(inst->value,0));
    assert(fx_field_visible(inst,PS_PATTERN) && fx_get(inst,PS_PATTERN)==4);
    direct_slot=0; direct_id=slot_id(0);
    uint8_t prior_params[24];
    memcpy(prior_params,inst->value+LLFX_SEQUENCE_VALUES,24);
    unsigned writes=mutations;
    micro_panel_open();
    assert(micro_count==4 && direct_level==DIRECT_MICRO);
    direct_turn(2);
    assert(fx_get(inst,PS_FIRST_STEP)==0 && fx_get(inst,PS_COUNT-1)==48);
    direct_back();
    assert(!memcmp(prior_params,inst->value+LLFX_SEQUENCE_VALUES,24) && writes==mutations);
    micro_panel_open(); direct_turn(-1); direct_execute();
    assert(direct_level==DIRECT_MICRO_NAME);
    memcpy(name_draft,"Test",5); micro_panel_save();
    assert(page==FX_VIEW && !micro_open() && micro_bank.count==1);
    assert(!memcmp(prior_params,micro_bank.rows[0].values,24));
    MicroRecord record=micro_bank.rows[0];
    record.schema^=1;
    assert(micro_apply(inst,&record)==FX_ABI && !memcmp(prior_params,inst->value+LLFX_SEQUENCE_VALUES,24));
    // USB edits pin both the instance and the global library revision.
    uint8_t cmd[13+MICRO2_RECORD_BYTES]={ED_MICRO,1};
    uint8_t response[128];
    unsigned length=0;
    uint32_t rev=editor_revision();
    memcpy(cmd+7,&rev,4); cmd[11]=MP_EXPORT; cmd[12]=MICRO_USER;
    assert(!editor_exchange(cmd,13,response,&length) && length==MICRO2_RECORD_BYTES);
    memcpy(cmd+13,response,length);
    cmd[11]=MP_IMPORT;
    assert(!editor_exchange(cmd,sizeof cmd,response,&length));
    assert(!editor_exchange(cmd,sizeof cmd,response,&length)); // lost ACK
    assert(!micro_open() && micro_bank.count==2);
    cmd[1]++; cmd[11]=MP_DELETE; cmd[12]=MICRO_USER+1;
    assert(editor_exchange(cmd,13,response,&length)==FX_ORDER);
    rev=editor_revision(); memcpy(cmd+7,&rev,4);
    assert(!editor_exchange(cmd,13,response,&length));
    assert(!micro_open() && micro_bank.count==1);
    // Appended fields use current defaults. A changed descriptor rejects the snapshot.
    MicroRecord prefix=micro_bank.rows[0];
    prefix.count=PS_ALGORITHM;
    prefix.schema=micro_schema(inst->image,prefix.count);
    assert(!micro_apply(inst,&prefix) && fx_get(inst,PS_ALGORITHM)==0);
    assert(!micro_apply(inst,&micro_bank.rows[0]) && fx_get(inst,PS_ALGORITHM)==1);
    ps_edit(PS_PATTERN,2);
    assert(!fx_writable(inst,PS_FIRST_STEP) && fx_display_value(inst,PS_FIRST_STEP)==0);
    panel_effect_open(0); fx_field=PS_FIRST_STEP;
    panel_push(); seq_click(); seq_adjust(1,0);
    assert(fx_get(inst,PS_PATTERN)==4 && fx_get(inst,PS_FIRST_STEP)==1);
    seq_exit();
    assert(page==FX_VIEW && fx_get(inst,PS_FIRST_STEP)==1);
    ps_edit(PS_PATTERN,2);
    assert(!editor_action(ED_COPY_CUSTOM,(uint8_t[]){0},1));
    assert(fx_get(inst,PS_PATTERN)==4 && fx_get(inst,PS_FIRST_STEP)==0 && fx_get(inst,PS_COUNT-1)==48);
    for (unsigned i=0;i<16;++i) ps_edit(PS_FIRST_STEP+i,3*i);
    ps_edit(PS_STEPS,2);
    assert(fx_field_visible(inst,PS_FIRST_STEP+2));
    ps_edit(PS_MODE,0);
    for (unsigned mode=0;mode<=2;++mode) {
        ps_edit(PS_MOMENTARY,mode);
        ps_edit(PS_MOM_RETRIG,mode==0);
        assert(!fx_foot(LLFX_FOOT_UP,FX_FOOT_PRESS));
        assert(llfx_foot_held(inst->value,LLFX_FOOT_UP));
        fx_foot(LLFX_FOOT_UP,FX_FOOT_RELEASE);
    }
    ps_edit(PS_MOM_RETRIG,1);
    fx_foot(LLFX_FOOT_UP,FX_FOOT_PRESS);
    assert(llfx_foot_held(inst->value,LLFX_FOOT_UP));
    tempo_mode_toggle();
    assert(!llfx_foot_held(inst->value,LLFX_FOOT_UP) && !fx_foot(LLFX_FOOT_UP,FX_FOOT_PRESS));
    unsigned seq=inst->value[LLFX_RETRIG_SEQ];
    tempo_tap(400);
    assert(inst->value[LLFX_RETRIG_SEQ]==(uint8_t)(seq+1));
    tempo_mode_toggle();
    assert(!llp_save(0,1));
    assert(store_pause_audio()>=0 && llp_boot());
    inst=fx_live.slot[0];
    assert(fx_get(inst,PS_ALGORITHM)==1 && fx_get(inst,PS_FALL)==13);
    assert(fx_get(inst,PS_RATE)==127 && fx_get(inst,PS_PATTERN)==4 && fx_get(inst,PS_STEPS)==2);
    for (unsigned i=0;i<16;++i) assert(fx_get(inst,PS_FIRST_STEP+i)==3*i);
    uint8_t q[11+LLP4_FILE_BYTES]={LLP_READ,1}, reply[128];
    memcpy(q+7,&llp_generation,4);
    for (unsigned at=0;at<LLP4_FILE_BYTES;at+=n) {
        q[11]=at; q[12]=at>>8;
        assert(!llp_exchange(q,13,reply,&n) && n && n<=sizeof reply);
        if (!at) assert(fx_u32(reply)==LLP4_MAGIC && fx_u32(reply+4)==LLP4_FILE_BYTES);
        // Use a separate buffer for the request's offset and the accumulated file.
        memcpy(fx_transfer+at,reply,n);
    }
    q[0]=STORAGE_LLP_PUT; q[5]=LLP4_FILE_BYTES&255; q[6]=LLP4_FILE_BYTES>>8; q[7]=8;
    memcpy(q+8,&llp_generation,4);
    fx_upload.size=fx_upload.received=LLP4_FILE_BYTES;
    fx_upload.slot=fx_upload.parallel=0;
    assert(!llp_large_request(q,12));
    assert(!llp_apply(8));
    panel_home();
    live_mode=1;
    unsigned scene=llp_edit.scene;
    keys_at(FOOT_UP,1000);
    keys_at(FOOT_UP,1299);
    assert(!llfx_foot_held(fx_live.slot[0]->value,LLFX_FOOT_UP) && llp_edit.scene==scene);
    keys_at(FOOT_UP,1300);
    assert(llfx_foot_held(fx_live.slot[0]->value,LLFX_FOOT_UP) && llp_edit.scene==scene);
    keys_at(0,1301);
    assert(!llfx_foot_held(fx_live.slot[0]->value,LLFX_FOOT_UP) && llp_edit.scene==scene);
    keys_at(FOOT_UP,1400);
    keys_at(0,1699);
    assert(llp_edit.scene==(scene+1)%4 && llp_active==8);
    assert(!llp_scene(scene));
    live_mode=0;
    keys_at(FOOT_UP,1800);
    assert(llp_active==8);
    keys_at(0,1850);
    assert(llp_active==0);
    assert(!llp_apply(8));
    inst=fx_live.slot[0];
    ps_edit(PS_PATTERN,4); ps_edit(PS_STEPS,16);
    for (unsigned i=0;i<16;++i) assert(fx_get(inst,PS_FIRST_STEP+i)==3*i);
    // Build the old 33-control snapshot from this edited sound. It omitted
    // RATE bit 7 and both appended fields, but used the same MIDI indices.
    LlpPreset legacy=llp_edit;
    llp_capture(&legacy);
    uint8_t prior[24]={0};
    const uint8_t *current=inst->value+LLFX_SEQUENCE_VALUES;
    for (unsigned bit=0;bit<186;++bit)
        prior[bit/8]|=llfx_bits(current,bit+(bit>=21),1)<<(bit%8);
    memcpy(legacy.slot[0].parameter,prior,16);
    memcpy(legacy.extra[0],prior+16,8);
    legacy.slot[0].count=PS_COUNT;
    int mode=store_pause_audio();
    assert(mode>=0 && !llp_write(16,0,&legacy) && store_resume_audio(mode));
    assert(!llp_apply(16));
    inst=fx_live.slot[0];
    assert(fx_get(inst,PS_ALGORITHM)==0 && !fx_get(inst,PS_FALL));
    assert(fx_get(inst,PS_RATE)==127 && fx_get(inst,PS_GLISS_TIME)==350);
    for (unsigned i=0;i<16;++i) assert(fx_get(inst,PS_FIRST_STEP+i)==3*i);
    // A pre-micro factory selection overrides the dormant custom steps on recall.
    unsigned bit=fx_param(inst->image,PS_PATTERN)[20]-1;
    for (unsigned j=0;j<3;++j) {
        prior[(bit+j)/8]&=~(1u<<((bit+j)%8));
        prior[(bit+j)/8]|=((2u>>j)&1u)<<((bit+j)%8);
    }
    memcpy(legacy.slot[0].parameter,prior,16);
    memcpy(legacy.extra[0],prior+16,8);
    mode=store_pause_audio();
    assert(mode>=0 && !llp_write(16,0,&legacy) && store_resume_audio(mode));
    assert(!llp_apply(16)); inst=fx_live.slot[0];
    assert(fx_get(inst,PS_PATTERN)==2 && fx_display_value(inst,PS_FIRST_STEP)==0 && fx_display_value(inst,PS_COUNT-1)==48);
    // Keep all five active extension sectors occupied, then interrupt each NOR
    // command updating one group. Every other group must still mount intact.
    assert(store_pause_audio()>=0);
    LlpPreset before=llp_edit;
    llp_capture(&before);
    for (unsigned group=0;group<LLP_GROUPS;++group) assert(!llp_write(8*group,0,&before));
    LlpPreset after=before;
    after.extra[0][7]^=1;
    static uint8_t snapshot[LLP_EXT_HI-LLP_LO];
    memcpy(snapshot,nor+LLP_LO,sizeof snapshot);
    unsigned start=mutations;
    assert(!llp_write(0,0,&after));
    unsigned commands=mutations-start;
    for (unsigned i=1;i<=commands;++i) {
        memcpy(nor+LLP_LO,snapshot,sizeof snapshot);
        assert(!llp_mount());
        cut_at=mutations+i; fraction=2;
        assert(llp_write(0,0,&after)==FX_IO);
        cut_at=0;
        assert(!llp_mount());
        for (unsigned g=0;g<LLP_GROUPS;++g) {
            assert(!llp_cache(8*g));
            LlpPreset *saved=&llp_bank.preset[0];
            assert(!memcmp(saved,&before,sizeof before) || (!g && !memcmp(saved,&after,sizeof after)));
        }
    }
    puts("PASS PITSCHMASCHINE factory/user micro presets, preview rollback, editable steps, press and tap ownership, LLP4 round trip and power cuts");
    return 0;
}
