// SPDX-License-Identifier: GPL-3.0-only
static void boot_with_presets(int restored)
{
    const FxSetup empty={0};
    if (active_mode>=0) assert(!fx_publish(&empty));
    assert(store_pause_audio()!=-2);
    store_ready=0;
    unsigned writes=mutations;
    prefs_load();
    assert(llp_boot_chain()==restored);
    if (active_mode<0) assert(!fx_publish(&fx_live));
    assert(store_ready && mutations==writes);
}

static int test_preset_boot(const char *file)
{
    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
    assert(!store_mount());
    unsigned size=read_file(file,fx_transfer,sizeof fx_transfer);
    unsigned id=fx_u32(fx_transfer+12);
    assert(!store_change(id,fx_transfer,size,0));

    for (unsigned keep=0;keep<=1;++keep) {
        assert(!prefs_save_all(0,0,PRESET_FOOT_CONFIRM,keep));
        boot_with_presets(0);
        assert(keep_last_state==keep && llp_active==-1 && !llp_generation);
        assert(!fx_live.slot[0] && !fx_live.enabled && library.entries[0].id==id);
        unsigned writes=mutations;
        usb_ms+=120000;
        llp_idle_service();
        assert(mutations==writes && !sound_changed() && !llp_work_quiet_limit);
    }

    assert(!chain_add(0,0) && fx_live.slot[0] && fx_live.enabled==1);
    LlpWorking checkpoint={.origin=LLP_SLOTS,.dirty=1,.preset=llp_edit};
    llp_capture(&checkpoint.preset);
    int mode=store_pause_audio();
    assert(mode!=-2 && !llp_work_write(&checkpoint) && store_resume_audio(mode));
    // Break the checksum without changing the generation or the preset bank.
    unsigned byte=llp_work_address(0)+offsetof(LlpWorking,crc);
    nor[byte]^=1;
    boot_with_presets(0);
    assert(llp_active==-1 && !fx_live.slot[0] && !llp_generation);
    nor[byte]^=1;
    boot_with_presets(1);
    assert(llp_active==LLP_TEMP && fx_live.slot[0] && fx_live.enabled==1);

    assert(!prefs_save_all(0,0,PRESET_FOOT_CONFIRM,0));
    boot_with_presets(0);
    assert(llp_active==-1 && !fx_live.slot[0]);
    assert(!chain_add(0,0) && !llp_save(0,1));
    boot_with_presets(1);
    assert(llp_active==0 && fx_live.slot[0] && fx_live.enabled==1);
    assert(!llp_new() && !llp_save(1,1));
    boot_with_presets(1);
    assert(llp_active==1 && !fx_live.slot[0] && !fx_live.enabled);
    assert(!llp_apply(0) && fx_live.slot[0] && fx_live.enabled==1);
    puts("PASS cold empty boot with LLFX, Keep Last State, invalid checkpoint, add, saved empty and populated recall");

    // Recall two settings of the same installed image through the real
    // loader. Only the first encounter may profile each configuration.
    FxInstance *shared=fx_live.slot[0];
    unsigned initial=fx_get(shared,0);
    FxControl c=fx_control(shared->image,0);
    unsigned edited=initial==c.min ? c.max : c.min;
    fx_put(shared->image,shared->value,0,edited);
    fx_controls_written();
    assert(!llp_save(2,1) && !llp_load(0,0));
    assert(fx_live.slot[0]==shared && fx_get(shared,0)==initial);
    memset(hints,0,sizeof hints);
    hint_cursor=0;
    simulated_ticks=300;
    assert(!llp_load(2,0) && fx_live.slot[0]==shared && fx_get(shared,0)==edited);
    unsigned cost=shared->ticks8;
    assert(!shared->profile_pending && !shared->hint_hit && cost>=300);
    assert(fx_hint_find(shared,fx_profile_key(shared)));
    simulated_ticks=0;
    assert(!llp_load(0,0) && fx_get(shared,0)==initial && shared->ticks8<cost);
    unsigned warmed=hint_cursor;
    unsigned pairs=dma.stats->transfers, resumes=warm_resumes;
    assert(!llp_load(2,0) && shared->hint_hit && shared->ticks8==cost && hint_cursor==warmed);
    // One fade, then three pairs each for outgoing drain, candidate open
    // and post-Flash open. The latter must still validate both banks.
    unsigned ramp=RAMP_FRAMES/dma.mode->frames;
    assert(warm_resumes==resumes+2 && dma.stats->transfers-pairs==ramp+9);
    // Reject stale silence, a changed fault count and an audible Master.
    // The NOR model checks every TX word and worker ownership at write.
    for (unsigned i=0;i<4;++i) {
        if (!i) dma.silent_banks=1;
        if (i==1) ++dma.stats->faults;
        if (i==2) { master_ramp(&master,50); run_periods(ramp); }
        pairs=dma.stats->transfers;
        unsigned scene=llp_last_scene(2);
        assert(!llp_cold_cursor(2,scene^1,scene,NULL));
        // The fourth call can reuse the previous validated startup.
        assert(dma.stats->transfers-pairs==(i<3 ? ramp+6 : 3) && dma.silent_banks==3);
    }
    // A failed cursor write must leave the previous controls and price.
    cut_at=mutations+1;
    assert(llp_load(0,0)==FX_IO);
    cut_at=0;
    assert(running && llp_active==2 && llp_selected==2 && fx_live.slot[0]==shared);
    assert(fx_get(shared,0)==edited && shared->ticks8==cost && shared->hint_hit);
    puts("PASS configured recall, warm profile reuse and cursor rollback");
    return 0;
}

static void llp_power_cuts(void)
{
    uint8_t snapshot[LLP_HI-LLP_LO];
    memcpy(snapshot,nor+LLP_LO,sizeof snapshot);
    unsigned slot=llp_selected;
    assert(!llp_cache(slot));
    LlpPreset old=llp_bank.preset[slot%LLP_PER_GROUP], next=old;
    next.slot[0].parameter[0]=old.slot[0].parameter[0]+1;
    unsigned scene=(old.scene+1)%4;
    for (unsigned cursor=0;cursor<2;++cursor) {
        unsigned before=mutations;
        assert(!llp_write(slot,scene,cursor ? NULL : &next));
        unsigned commands=mutations-before;
        for (unsigned j=1;j<=commands;++j) {
            for (fraction=0;fraction<=3;++fraction) {
                memcpy(nor+LLP_LO,snapshot,sizeof snapshot);
                assert(!llp_mount());
                cut_at=mutations+j;
                assert(llp_write(slot,scene,cursor ? NULL : &next)==FX_IO);
                cut_at=0;
                assert(!llp_mount());
                assert(!llp_cache(slot));
                LlpPreset actual=llp_bank.preset[slot%LLP_PER_GROUP];
                LlpPreset expected=cursor ? old : next;
                expected.scene=scene;
                assert(!memcmp(&actual,&expected,sizeof actual) || !memcmp(&actual,&old,sizeof actual));
            }
        }
        memcpy(nor+LLP_LO,snapshot,sizeof snapshot);
        assert(!llp_mount());
    }
    fraction=0;
    for (unsigned i=0;i<80;++i) assert(!llp_write(slot,i%4,NULL));
    assert(!llp_mount() && llp_last_scene(slot)==3);
}

// Mount a real LLP1 layout with a journal entry and one occupied high slot.
// An ordinary save upgrades the alternate sector, leaving the old one intact.
static void test_old_scene_colors(const LlpPreset *preset)
{
    uint8_t snapshot[2*M6_SECTOR], *sector=nor+llp_address(4,0);
    int mode=store_pause_audio();
    memcpy(snapshot,sector,sizeof snapshot);
    memset(sector,0xff,sizeof snapshot);
    uint32_t header[]={LLP1_MAGIC,18,128,39};
    memcpy(sector,header,sizeof header);
    memcpy(sector+16+7*LLP1_PRESET_BYTES,preset,LLP1_PRESET_BYTES);
    uint32_t crc=llp_crc(sector,LLP1_BANK_BYTES);
    memcpy(sector+LLP1_BANK_BYTES-4,&crc,4);
    LlpCursor cursor={LLP_CURSOR,19,39*4+3,0};
    cursor.crc=llp_crc(&cursor,sizeof cursor);
    memcpy(sector+((LLP1_BANK_BYTES+15)&~15u),&cursor,sizeof cursor);
    assert(!llp_mount() && !llp_cache(39));
    LlpPreset upgraded=llp_bank.preset[7];
    assert(upgraded.scene==3 && !memcmp(&upgraded,preset,424));
    assert(!memcmp(upgraded.scene_color,default_scene_colors,sizeof upgraded.scene_color));
    upgraded.scene_color[3]=0x1234;
    assert(!llp_write(39,2,&upgraded));
    assert(fx_u32(sector)==LLP1_MAGIC && fx_u32(sector+M6_SECTOR)==LLP_MAGIC);
    assert(!llp_mount() && !llp_cache(39) && llp_bank.preset[7].scene_color[3]==0x1234);
    memcpy(sector,snapshot,sizeof snapshot);
    assert(!llp_mount());
    store_resume_audio(mode);
}

static void test_full_bank(const uint8_t *bytes)
{
    LlpPreset file={0};
    memcpy(&file,bytes+8,LLP2_PRESET_BYTES);
    test_old_scene_colors(&file);
    file.scene_cc=80; // A saved pre-M9 assignment survives recall.
    assert(preset_clock_mode(&file)==OC_OFF);
    for (unsigned slot=0; slot<40; ++slot) {
        set_preset_clock_mode(&file,slot%3);
        set_preset_color(&file,slot%PRESET_COLORS);
        file.slot[0].parameter[0] = slot+1;
        file.scene = slot%4;
        assert(!llp_import(slot,llp_generation,&file));
    }
    uint8_t info[7]={LLP_INFO,1}, reply[132];
    unsigned n=0;
    assert(!llp_exchange(info,sizeof info,reply,&n));
    assert(n==12 && reply[4]==40 && reply[10]==0);
    for (unsigned i=5;i<10;++i) assert(reply[i]==255);
    assert(llp_import(40,llp_generation,&file)==FX_FORMAT);

    // Saving to a distant group does not change the last selected preset.
    assert(store_pause_audio()>=0);
    assert(llp_boot() && llp_active==0 && fx_get(fx_live.slot[0],0)==1);
    assert(!midi_global_set(MIDI_SCENE_PREV,30) && !midi_global_set(MIDI_SCENE_NEXT,31));
    for (unsigned slot=0; slot<40; ++slot) {
        LlfxMidiEvent pc={.source=slot%2 ? LLFX_MIDI_BLE : LLFX_MIDI_USB,.length=2,.bytes={0xc2,slot}};
        midi_ingest(&pc,0,0);
        char label[3];
        slot_number(label,slot);
        assert(label[0]==(char)('0'+slot/10) && label[1]==(char)('0'+slot%10));
        assert(llp_active==(int)slot && llp_edit.scene==slot%4 && llp_edit.scene_cc==80);
        llp_midi(0x7f1fb20b); llp_midi(0x001fb20b);
        assert(llp_edit.scene==(slot+1)%4);
        llp_midi(0x7f1eb20b); llp_midi(0x001eb20b);
        assert(llp_edit.scene==slot%4);
        assert(fx_get(fx_live.slot[0],0)==slot+1 && preset_color(&llp_edit)==slot%PRESET_COLORS);
        assert(llp_groups[slot/8].color[slot%8]==slot%PRESET_COLORS);
        assert(preset_clock_mode(&llp_edit)==slot%3);
        if (slot%3!=OC_AUTO) assert(clock_domain==(slot%3==OC_ON ? 396u : 360u));
        const uint8_t *raw=nor+llp_address(slot/8,llp_groups[slot/8].side);
        assert(!(raw[16+slot%8*LLP2_PRESET_BYTES+434]&0xf8));
        assert(fx_u32(raw+LLP2_BANK_BYTES-4)==llp_crc(raw,LLP2_BANK_BYTES));
    }
    assert(store_pause_audio()>=0);
    // Interleave cursor records from the first and last groups across rollover.
    for (unsigned i=0;i<50;++i) {
        assert(!llp_write(0,i%4,NULL));
        assert(!llp_write(39,(i+1)%4,NULL));
    }
    assert(!llp_write(39,3,NULL));
    llp_power_cuts();
    assert(llp_boot() && llp_active==39 && llp_edit.scene==3 && fx_get(fx_live.slot[0],0)==40);
    page=LLP_VIEW; llp_field=LLP_LOAD; llp_editing=0;
    panel_push();
    panel_adjust(-1,1);
    assert(llp_value==29);
    llp_editing=0;
    unsigned before=mutations;
    llp_field=LLP_NEW_EMPTY;
    assert(!llp_panel_push() && llp_active==LLP_TEMP && before==mutations);
    char temp_label[3];
    assert(llp_edit.scene_cc==16);
    slot_number(temp_label,llp_active);
    assert(!strcmp(temp_label,"--"));
    llp_field=LLP_SAVE_AS;
    llp_panel_push();
    assert(llp_editing==AS_SLOT && before==mutations);
    uint8_t read[13]={LLP_READ,1,0,0,0,0,0};
    memcpy(read+7,&llp_generation,4);
    assert(!llp_exchange(read,sizeof read,reply,&n) && n==128);
    assert(llp_active==LLP_TEMP && llp_selected==39 && llp_exists(39));
    assert(!llp_apply(39));
    // Pedal and editor share operations. Preserve full names and CC/scene
    // ownership across moves of two independent copies of the same module.
    const uint8_t name[]="0123456789ABCDEF";
    assert(!rename_preset(name,16));
    FxInstance *first=fx_live.slot[0], *second=fx_live.slot[1];
    unsigned mask=fx_live.enabled;
    chain_panel_open();
    assert(page==CHAIN_VIEW);
    // Select slot 1, then Move in its action list, then slot 2.
    while (chain_cursor!=0) panel_turn(1);
    panel_push(); panel_turn(1); panel_turn(1); panel_push(); panel_turn(1); panel_push();
    assert(fx_live.slot[0]==second && fx_live.slot[1]==first);
    assert(fx_live.enabled==((mask&~3u)|((mask&1)<<1)|((mask&2)>>1)));
    assert(llp_edit.midi[0].used && llp_edit.midi[0].slot==0);
    char actual[17]; preset_name(&llp_edit,actual);
    assert(!strcmp(actual,(const char *)name));
    // Slots 1..5: two independent drives, Delay, a gap, an unresolved LLFX.
    assert(!fx_live.slot[3] && !fx_live.slot[4] && !llp_missing);
    llp_missing=1u<<4;
    llp_edit.slot[4].id=12345;
    llp_edit.slot[4].parameter[0]=78;
    slot_set_buttons(&llp_edit.slot[4],1u<<5);
    llp_edit.enabled[1]|=1u<<4;
    llp_capture(&llp_edit);
    LlpPreset original=llp_edit;
    FxSetup graph=fx_live;
    llp_learning=1; llp_learn_slot=2;
    assert(!editor_action(ED_MOVE,(uint8_t[]){0,4},2));
    unsigned sources[]={1,2,3,4,0};
    for (unsigned to=0;to<5;++to) {
        unsigned src=sources[to];
        assert(fx_live.slot[to]==graph.slot[src]);
        LlpInstance record=original.slot[src];
        record.name_char=original.slot[to].name_char;
        assert(!memcmp(&llp_edit.slot[to],&record,sizeof record));
        for (unsigned scene=0;scene<4;++scene)
            assert(((llp_edit.enabled[scene]>>to)&1)==((original.enabled[scene]>>src)&1));
    }
    assert(llp_missing==8 && llp_edit.midi[0].slot==4 && llp_learn_slot==1);
    assert(chain_move(2,0)==FX_ORDER);
    assert(!chain_move(3,2) && llp_missing==4 && !chain_move(2,3));
    assert(!chain_move(4,0) && !memcmp(&llp_edit,&original,sizeof original));
    assert(!memcmp(fx_live.slot,graph.slot,sizeof graph.slot) && fx_live.enabled==graph.enabled);
    llp_learning=0;
    llp_forget(4);
    assert(!llp_save(39,0));
    assert(store_pause_audio()>=0 && llp_boot());
    preset_name(&llp_edit,actual);
    assert(!strcmp(actual,(const char *)name));
    assert(!strcmp(llp_groups[4].name[7],actual));

    uint8_t request[27]={ED_EDIT,1,2,3,4,ED_NAME,0};
    uint32_t rev=editor_revision();
    memcpy(request+7,&rev,4);
    memcpy(request+11,"Recalled",8);
    assert(!editor_exchange(request,19,reply,&n));
    assert(!editor_exchange(request,19,reply,&n)); // Lost acknowledgement.
    request[1]++;
    assert(editor_exchange(request,19,reply,&n)==FX_ORDER);
    request[5]=ED_SCENE_COLOR;
    request[1]++;
    memcpy(request+7,&(uint32_t){editor_revision()},4);
    request[11]=2; request[12]=0x34; request[13]=0x12;
    assert(!editor_exchange(request,14,reply,&n));
    assert(!llp_save(39,0) && !llp_apply(39));
    unsigned before_open=opens, before_write=mutations;
    request[0]=ED_STATE;
    request[5]=0;
    assert(!editor_exchange(request,7,reply,&n) && n==128 && reply[117]==preset_bpm && reply[119]==master_bpm && !strcmp((char*)reply+36,"Recalled"));
    assert(fx_u16(reply+124)==0x1234 && before_open==opens && before_write==mutations);
    request[5]=1;
    assert(!editor_exchange(request,7,reply,&n) && n==129 && reply[128]==7);
    request[5]=3;
    assert(!editor_exchange(request,7,reply,&n) && n==131 && reply[130]==!llp_edit.long_tap_unmuted);
    request[0]=ED_NAMES; request[5]=LLP_SLOTS;
    memcpy(request+7,&(uint32_t){editor_revision()},4);
    assert(!editor_exchange(request,11,reply,&n) && n==56 && !memcmp(reply,preset_palette,14) && fx_u16(reply+14)==PANEL_AMBER);
    for (unsigned i=0;i<40;++i) assert(reply[16+i]==i%8);
    request[5]=LLP_SLOTS+1;
    assert(!editor_exchange(request,11,reply,&n) && n==72 && !memcmp(reply,preset_palette,32));
    for (unsigned i=0;i<40;++i) assert(reply[32+i]==i%PRESET_COLORS);
    assert(opens==before_open && mutations==before_write);

    request[0]=CP_STATE; request[5]=0;
    assert(!editor_exchange(request,7,reply,&n) && n==39 && !reply[0]);
    assert(fx_u32(reply+1)==preset_epoch && reply[5]==39 && fx_u16(reply+7)==preset_palette[7]);
    assert(!strcmp((char *)reply+17,"Recalled") && reply[38]==255);
    request[0]=CP_PREVIEW; request[5]=0;
    memcpy(request+7,&preset_epoch,4);
    assert(!editor_exchange(request,11,reply,&n) && n==19 && llp_active==39);
    assert(!strcmp((char *)reply+2,llp_groups[0].name[0]));
    assert(opens==before_open && mutations==before_write);
    request[0]=CP_ACTION; request[5]=CP_SCENE; request[11]=1;
    assert(!editor_exchange(request,12,reply,&n) && n==39 && reply[6]==1);
    request[5]=CP_LOAD; request[11]=0;
    request[7]^=1;
    assert(editor_exchange(request,12,reply,&n)==FX_ORDER && llp_active==39);
    request[7]^=1;
    assert(!editor_exchange(request,12,reply,&n) && llp_active==0 && reply[5]==0);
    assert(!llp_apply(39));
    puts("PASS Copilot scene, read-only preview and guarded preset recall");

    puts("PASS M8 named cold recall, pedal reorder, instance/scene/CC ownership, stale editor edit and lost ACK");
    puts("PASS 40 stored presets, MIDI USB/BLE PC 0..39, five-group directory, cross-group journals and cold boot into 40/D");
}

static void check_micro_output(int32_t gain)
{
    // Feed the mono pedals a changing in-phase signal to avoid L/R cancellation.
    mono_input=1;
    for (unsigned i=0;i<32;++i) {
        irq_input_level=-irq_input_level;
        run_periods(1);
        run_job();
    }
    mono_input=0;
    assert(gain && master.gain==gain && !master.remaining);
    unsigned i=0;
    while (i<2*dma.mode->words && !jl_heap[i]) ++i;
    assert(i<2*dma.mode->words);
}

static void test_micro_resume(void)
{
    assert(active_mode==DMA48_8 && fx_live.slot[0]);
    master.position=50;
    model_cold_output(50);
    run_periods(20);
    int32_t gain=master.gain;
    FxInstance *inst=fx_live.slot[0];
    unsigned value=fx_get(inst,0), mask=fx_live.enabled;
    unsigned started=opens, stopped=closes, faults=dma.stats->faults;
    unsigned warm=warm_resumes;
    uint8_t save[18]={MP_SAVE,0,'D','M','A'}, out[sizeof(MicroRecord)];
    unsigned size=0;
    lose_cold_tx=1;
    unsigned rc=micro_exchange(inst,save,sizeof save,out,&size);
    printf("Micro save rc=%u opens=%u warm=%u reclaimed=%u mode=%d amp=%u\n",
           rc,opens-started,warm_resumes-warm,stats[DMA48_8].reclaimed,active_mode,amp);
    fflush(stdout);
    assert(!rc && opens==started && closes==stopped && amp && running);
    assert(warm_resumes==warm+1 && dma.stats->faults==faults && !cold_tx_losses);
    assert(fx_live.slot[0]==inst && fx_live.enabled==mask && fx_get(inst,0)==value);
    check_micro_output(gain);
    MicroRecord saved=micro_bank.rows[0];
    micro_cached=0;
    assert(!micro_exchange(inst,(uint8_t[]){MP_EXPORT,MICRO_USER},2,out,&size));
    assert(size==micro_record_bytes(&saved) && !memcmp(out,&saved,size));
    assert(warm_resumes==warm+2 && opens==started && closes==stopped && amp);
    check_micro_output(gain);
    assert(!micro_write(0,NULL) && !micro_bank.count && dma.stats->faults==faults);
    // A regular Save uses the same zero-bank park. Neither a rejected
    // request nor an interrupted write may strand the live graph in mute.
    lose_cold_tx=0;
    unsigned slot=llp_active;
    unsigned writes=mutations;
    warm=warm_resumes;
    assert(llp_save(LLP_SLOTS,0)==FX_ORDER && writes==mutations);
    check_micro_output(gain);
    cut_at=mutations+1;
    assert(llp_save(slot,0)==FX_IO);
    cut_at=0;
    assert(amp && running && opens==started && warm_resumes==warm+2);
    check_micro_output(gain);
    assert(fx_live.slot[0]==inst && fx_live.enabled==mask && fx_get(inst,0)==value);
    lose_cold_tx=1;
    // If I2S really stops, two cold reclaims must not loop forever.
    // FIXED stays muted and retains its reason until an explicit restart.
    assert(fixed_mode==DMA48_8 && store_pause_audio()==DMA48_8);
    assert(!store_resume_audio(DMA48_8));
    for (unsigned i=0;i<5;++i) {
        clock_ticks+=1000000u*FM1_TICKS_PER_US;
        store_recover_audio();
        adaptive_service();
        assert(!running && !amp && active_mode<0 && fixed_mode==DMA48_8);
    }
    printf("Fixed cold TX losses after 5 s: %u\n",cold_tx_losses);
    fflush(stdout);
    assert(cold_tx_losses==4 && !strcmp(audio_stop_reason,"TX half reclaimed"));
    lose_cold_tx=0;
    assert(!set_latency(DMA48_8,77) && active_mode==DMA48_8);
    // Requalify the fixed mode after the injected failures.
    for (unsigned i=0;i<40;++i) {run_periods(1); run_job();}
    assert(!set_latency(-1,77) && active_mode==DMA48_8);
    // A mixed active-bank/TX failure and a pinned USB stream are both
    // ineligible for promotion, even on a MINIMAL graph.
    for (unsigned pinned=0;pinned<2;++pinned) {
        assert(store_pause_audio()==DMA48_8);
        lose_cold_tx=pinned ? 1 : 2;  // 2 also delivers an active TX half
        adaptive_usb_request=pinned ? LOAD_IN|LOAD_OUT : 0;
        unsigned reclaims=stats[DMA48_8].reclaimed;
        assert(!store_resume_audio(DMA48_8));
        assert(stats[DMA48_8].reclaimed>reclaims && resume_pressure==pinned);
        adaptive_service();
        assert(!running && !amp && active_mode<0 && resume_mode==DMA48_8);
        lose_cold_tx=adaptive_usb_request=0;
        assert(store_resume_audio(DMA48_8));
        model_cold_output(50);
        check_micro_output(gain);
    }
    assert(store_pause_audio()==DMA48_8);
    lose_cold_tx=1;
    unsigned first=cold_tx_losses;
    uint32_t begin=clock_ticks;
    assert(!store_resume_audio(DMA48_8));
    adaptive_service();
    assert(cold_tx_losses==first+2 && active_mode==DMA48_16 && running && !amp);
    assert(dma.silent_banks==3 && dma_recovery.pending && resume_mode<0);
    assert(fx_live.slot[0]==inst && fx_live.enabled==mask && fx_get(inst,0)==value);
    printf("MINIMAL reclaims=%u restart DMA%u in %u model ticks\n",
           cold_tx_losses-first,dma.mode->frames,clock_ticks-begin);
    model_cold_output(50);
    check_micro_output(gain);
    // A real failed downshift rolls back to the healthy DMA. Keep playing
    // there instead of repeatedly muting it to retry the same cold open.
    for (unsigned i=0;i<48;++i) {run_periods(1); run_job();}
    first=cold_tx_losses;
    // The failed start belongs to the previous observation window.
    // Arm recovery with sound present, then let the actual mix decay.
    adaptive_service();
    assert(active_mode==DMA48_16 && dma_recovery.pending && cold_tx_losses==first);
    int level=irq_input_level;
    irq_input_level=0;
    for (unsigned i=0;i<3*48000/16 && dma_quiet_frames<DMA_QUIET_FRAMES;++i) {
        run_periods(1);
        run_job();
    }
    assert(dma_quiet_frames>=DMA_QUIET_FRAMES);
    clock_ticks+=TOPOLOGY_SETTLE_TICKS;
    next_event=clock_ticks+period;
    adaptive_service();
    irq_input_level=level;
    printf("Downshift losses=%u pending=%u mode=%d\n",cold_tx_losses-first,dma_recovery.pending,active_mode);
    fflush(stdout);
    assert(cold_tx_losses==first+1 && active_mode==DMA48_16 && running && !dma_recovery.pending);
    model_cold_output(50);
    check_micro_output(gain);
    lose_cold_tx=0;
    assert(!set_latency(DMA48_8,77) && active_mode==DMA48_8);
    // Pressure must not roll back to DMA8 solely because the overloaded
    // stream timed out while draining. The new epoch must still start muted.
    for (unsigned i=0;i<40;++i) {run_periods(1); run_job();}
    assert(!set_latency(-1,77) && active_mode==DMA48_8);
    model_cold_output(50);
    check_micro_output(gain);
    started=opens;
    unsigned timeouts=dma.stats->drain_timeouts;
    suppress_drain=1;
    // Three genuine losses followed by clean periods while foreground
    // is busy must still be serviced. A transient estimate may expire.
    for (unsigned j=0;j<3;++j) adaptive_observe(period,0,1);
    assert(adaptive_pending & DMA_FAULT_PENDING);
    assert(!fx_publish_route(&fx_live,DMA_HOLD));
    assert(active_mode==DMA48_8 && (adaptive_pending & DMA_FAULT_PENDING));
    dma_meter.previous_service=period/2;
    dma_meter.block_window=period;
    for (unsigned j=0;j<40;++j) adaptive_observe(period/2,1,0);
    assert(adaptive_pending);
    adaptive_service();
    assert(!suppress_drain && stats[DMA48_8].drain_timeouts==timeouts+1);
    assert(opens==started+1 && active_mode==DMA48_16 && !amp && running);
    assert(dma.silent_banks==3 && !resume_pressure && dma_recovery.pending);
    model_cold_output(50);
    check_micro_output(gain);
    assert(!set_latency(DMA48_8,77) && active_mode==DMA48_8);
}

static int test_presets(unsigned k)
{
    // A synchronous bypass step ramps its residual over four DMA8 callbacks.
    int32_t dry[16], mix[16], blended[16];
    for (unsigned i=0; i<16; ++i) { dry[i]=12000; mix[i]=44000; }
    scene_transition(dry,mix,blended,8);
    scene_arm=1;
    for (unsigned b=0; b<SCENE_RAMP_FRAMES/8; ++b) {
        assert(scene_transition(dry,dry,blended,8)==blended);
        for (unsigned f=0; f<8; ++f)
            assert(blended[2*f]==44000-(int)(8*b+f)*(32000/SCENE_RAMP_FRAMES) && blended[2*f]==blended[2*f+1]);
    }
    assert(scene_transition(dry,dry,blended,8)==dry);
    memset(nor,0xff,sizeof nor);
    store_supported=1;
    assert(!llp_boot() && !llp_bank.used);
    prefs_load(); assert(logo_enabled && master_range==MASTER_RANGE_UNITY);
    // A tagged word from older firmware has no range bits.
    assert(!prefs_save(0,1));
    master_range=4;
    prefs_load(); assert(master_range==MASTER_RANGE_UNITY && !logo_enabled && default_live);
    setup_group=GLOBAL_GROUP;
    for (setup_cursor=0;strcmp(setup_item(setup_cursor)->name,"MASTER RANGE");++setup_cursor)
        assert(setup_cursor+1<setup_count());
    for (unsigned range=0;range<MASTER_RANGE_COUNT;++range) {
        setup_open_item();
        setup_pick_turn((int)range-(int)llp_value,0);
        setup_pick_apply();
        assert(page==SETTINGS_GROUP && master_range==range);
        master_range=MASTER_RANGE_UNITY;
        prefs_load();
        assert(master_range==range && !logo_enabled && default_live);
    }
    assert(!prefs_save_config(1,0,preset_change,keep_last_state,midi_clock_source,midi_thru,MASTER_RANGE_UNITY));
    assert(!prefs_save(0,1)); logo_enabled=1; prefs_load(); assert(!logo_enabled && default_live && live_mode);
    assert(!prefs_save(1,0)); logo_enabled=0; prefs_load(); assert(logo_enabled);
    uint8_t kentaur[8192];
    assert(k<=sizeof kentaur);
    memcpy(kentaur,fx_transfer,k);
    assert(!store_mount());
    assert(!store_change(fx_u32(kentaur+12),kentaur,k,0));
    assert(!store_change(fx_u32(delay_file+12),delay_file,delay_size,0));
    // Empty positions are collapsed. Sparse positions remain addressable over USB.
    panel_default_page();
    assert(page==CHAIN_VIEW && chain_cursor==CH_TITLE);
    panel_turn(1); assert(chain_cursor==0);
    chain_panel_push(); assert(chain_level==CH_LIBRARY && picking_category);
    chain_panel_push(); assert(!picking_category);
    chain_panel_back(); assert(picking_category);
    chain_panel_push();
    unsigned choice=panel_index.modules[chain_choice];
    chain_panel_push(); assert(fx_live.slot[0]);
    assert(!chain_move(0,15) && fx_live.slot[15] && !fx_live.slot[0]);
    assert(chain_add(choice,15)==FX_SLOT_USED);
    uint8_t add[9];
    memcpy(add,&library.entries[choice].id,4);
    memcpy(add+4,&library.entries[choice].generation,4);
    add[8]=5;
    llp_missing=1u<<5;
    assert(editor_action(ED_ADD,add,sizeof add)==FX_SLOT_USED);
    llp_missing=0;
    assert(!editor_action(ED_ADD,add,sizeof add) && fx_live.slot[5] && fx_live.slot[15]);
    assert(!chain_remove(15) && !chain_remove(5));
    assert(!chain_route(1) && !chain_add(choice,2));
    assert(!chain_move(2,15) && fx_live.slot[15] && !chain_remove(15));
    assert(chain_split(1,2,1,3,50)==FX_BOUNDS && fx_live.parallel);
    assert(!chain_route(0));
    fx_selected=0;
    panel_home();
    assert(!fx_install(kentaur,k,0,0));
    assert(!fx_install(kentaur,k,1,0));
    assert(!fx_install(delay_file,delay_size,2,0));
    FxInstance *a=fx_live.slot[0], *b=fx_live.slot[1], *delay=fx_live.slot[2];
    assert(a!=b && a->state!=b->state && a->image==b->image);
    fx_put(a->image,a->value,0,17);
    fx_put(b->image,b->value,0,67);
    fx_put(delay->image,delay->value,0,777);
    // Manual tempo belongs to the preset even while Clock supplies live BPM.
    assert(master_bpm==120 && !midi_bpm_on);
    uint8_t bpm=97, on=1;
    assert(!editor_action(ED_BPM,&bpm,1) && !editor_action(ED_MIDI_BPM,&on,1));
    assert(llp_set_bpm(29)==FX_BOUNDS && llp_set_bpm(251)==FX_BOUNDS);
    uint32_t beat_start=UINT32_MAX-250;
    for (unsigned i=0;i<=24;++i) tempo_clock_tick(beat_start+i*500/24,beat_start+i*500/24);
    assert(master_bpm==120 && llfx_master_bpm(delay->value)==120 && preset_bpm==97);
    // A missed beat, a bounce and millisecond wrap during a tap series.
    uint32_t ms=UINT32_MAX-400;
    tap_reset();
    tap_press(ms);
    tap_press(ms+=620); tap_press(ms+50); tap_press(ms+=618);
    tap_press(ms+=1240); tap_press(ms+=618);
    assert(preset_bpm==97 && master_bpm==120);
    tap_press(ms+=4000);
    assert(preset_bpm==97);
    tap_press(ms+=750);
    assert(preset_bpm==80 && master_bpm==120);
    tap_press(ms+=3000); tap_press(ms+=619);
    LlpPreset clocked=llp_edit;
    llp_capture(&clocked);
    assert(clocked.bpm==97 && (clocked.usb_flags&4) && llp_valid(&clocked));
    assert(!llp_set_midi_bpm(0) && master_bpm==97);
    assert(!llp_set_midi_bpm(1) && master_bpm==120);
    tempo_clock_idle(beat_start+750);
    assert(master_bpm==97 && llfx_master_bpm(delay->value)==97);
    gate.threshold=4; gate.attack=4; gate.enabled=1;
    assert(!set_latency(DMA48_16,77));
    llp_panel_open();
    assert(page==LLP_VIEW);
    for (unsigned i=1;i<4;++i) llp_edit.enabled[i]=fx_live.enabled;
    while (llp_field!=LLP_SAVE_AS) panel_turn(1);
    panel_push(); panel_push(); assert(llp_editing==AS_OPTIONS); panel_push();
    assert(llp_active==0 && llp_bank.used==1);
    assert(!llp_scene(1));
    assert(!fx_toggle(0) && !fx_toggle(2));
    assert(wet.owner==delay && !wet.active);
    assert(!llp_scene(2));
    assert(!fx_toggle(1));
    assert(!llp_scene(3));
    assert(!fx_toggle(0) && !fx_toggle(1));
    assert(llp_edit.long_tap_unmuted);
    assert(!editor_action(ED_LONG_TAP_MUTE,(uint8_t[]){1},1));
    assert(!llp_edit.long_tap_unmuted);
    assert(!editor_action(ED_LONG_TAP_MUTE,(uint8_t[]){0},1));
    llp_edit.channel=2;
    assert(!midi_global_set(0,2));
    llp_learn(1,0);
    llp_midi(0x0037b20b);
    llp_midi(0x7f37b20b);
    assert(fx_get(b,0)==fx_control(b->image,0).max);
    unsigned cold=opens, parks=warm_resumes;
    assert(!llp_save(0,0));
    assert(opens==cold && warm_resumes==parks+1 && running);
    uint16_t masks[]={7,2,5,4};
    assert(!memcmp(llp_bank.preset[0].enabled,masks,sizeof masks));
    unsigned opened=opens, closed=closes, waited=foreground_waits, written=mutations;
    assert(llp_edit.scene_cc==16);
    for (unsigned port=LLFX_MIDI_USB;port<=LLFX_MIDI_BLE;++port) {
        LlfxMidiEvent scene={.source=port,.length=3,.bytes={0xb2,16,0}};
        for (unsigned i=0;i<5;++i) {
            scene.bytes[2]=i;
            midi_ingest(&scene,0,0);
            assert(llp_edit.scene==(i<4 ? i : 3));
        }
    }
    assert(!editor_action(ED_SCENE_CC,(uint8_t[]){55},1));
    assert(!editor_action(ED_SCENE_CC,(uint8_t[]){80},1));
    LlfxMidiEvent legacy_scene={.source=LLFX_MIDI_BLE,.length=3,.bytes={0xb2,80,0}};
    midi_ingest(&legacy_scene,0,0);
    assert(midi_global.value[1]==80 && llp_edit.scene_cc==16);
    assert(!llp_set_scene_cc(16));
    assert(llp_edit.scene==0 && fx_live.enabled==7 && wet.owner==delay);
    for (unsigned j=0;j<4;++j) {
        llp_panel_foot(1);
        assert(fx_live.enabled==masks[llp_edit.scene]);
        assert(fx_live.slot[0]==a && fx_live.slot[1]==b && fx_live.slot[2]==delay);
    }
    assert(opens==opened && closes==closed && foreground_waits==waited && mutations==written);
    assert(active_mode==DMA48_16 && fixed_mode==DMA48_16);
    llp_field=LLP_BPM; llp_editing=0; llp_panel_push();
    llp_panel_turn(1,1); llp_panel_push();
    assert(master_bpm==107 && delay->value[LLFX_BPM]==107);
    assert(!llp_set_midi_bpm(0));
    assert(!llp_save(1,0) && llp_bank.selected==1 && llp_bank.used==3);
    llp_field=LLP_COPY_SCENE;
    llp_panel_push();
    llp_panel_turn(1,0);
    llp_panel_push();
    assert(llp_edit.scene==0 && llp_edit.enabled[1]==llp_edit.enabled[0]);
    assert(!fx_toggle(1) && !llp_save(1,0));
    // Recall on a sounding input from a bypassed, stale, closed Gate.
    gate.enabled=0;
    assert(!set_latency(DMA48_16,77));
    gate.gain=gate.envelope=0.f; gate.open=gate.hold=0; gate.floor=32000.f;
    model_cold_output(50);
    run_periods(16);
    opened=opens; closed=closes;
    unsigned resumed=warm_resumes, faults=dma.stats->faults;
    assert(llp_selected==1);
    preset_change=PRESET_AUTO_DISCARD;
    llp_midi(0x0000c20c);
    preset_change=PRESET_FOOT_CONFIRM;
    assert(llp_active==0 && fx_live.enabled==7 && preset_bpm==97 && midi_bpm_on);
    // One warm resume for the graph, one after persisting its new cursor.
    assert(amp && opens==opened && closes==closed && warm_resumes==resumed+2 && llp_selected==0);
    assert(dma.stats->faults==faults && dma.silent_banks==3 && !master.gain);
    assert(gate.enabled && gate.open && gate.gain==1.f && !gate.prime && gate.attack==4);
    assert(restore_output(31,31,50) && master.remaining==RAMP_FRAMES);
    // Cross-size recall must still reopen the driver. A failed read resumes
    // the same muted stream and keeps the current preset and gate settings.
    assert(!set_latency(DMA48_8,77));
    test_micro_resume();
    opened=opens; closed=closes;
    assert(!llp_apply(0) && active_mode==DMA48_16 && opens==opened+1 && closes==closed+1);
    opened=opens; closed=closes;
    fail_read=1;
    assert(llp_apply(1)==FX_IO && llp_active==0 && active_mode==DMA48_16);
    fail_read=0;
    assert(opens==opened && closes==closed && gate.enabled && gate.attack==4);
    puts("PASS preset recall: same DMA keeps I2S and amp on, changed DMA reopens, read failure resumes, sustained note opens Gate in the muted preroll");
    assert(!recall_last && llp_last_scene(0)==3 && !llp_edit.scene);
    unsigned before_scene=mutations;
    assert(!llp_scene(2) && llp_quiet_frames<0);
    llp_idle_service();
    assert(!editor_action(ED_LOAD,(uint8_t[]){0},1) && !llp_edit.scene);
    assert(mutations==before_scene && llp_last_scene(0)==3);
    assert(!editor_action(ED_PANEL,(uint8_t[]){2,1},2));
    assert(!llp_scene(1));
    online=0;
    assert(llp_scene(2)==FX_MODE);
    online=1;
    assert(llp_edit.scene==1 && fx_live.enabled==2 && llp_last_scene(0)==3 && running);
    assert(store_pause_audio()>=0);
    llp_power_cuts();
    unsigned index=0;
    while (library.entries[index].id!=fx_u32(delay_file+12)) ++index;
    assert(!store_change(fx_u32(delay_file+12),0,0,library.entries[index].generation));
    fx_live=(FxSetup){.enabled=0};
    guitar_route=(EffectRoute){0};
    memset(&wet,0,sizeof wet);
    memset(&llp_edit,0,sizeof llp_edit);
    llp_active=-1; llp_missing=0; gate=(SmartGate){0};
    assert(llp_boot() && llp_active==0 && llp_edit.scene==3);
    assert(master_bpm==97 && midi_bpm_on && llp_edit.long_tap_unmuted && llp_edit.channel==2);
    assert(fixed_mode==DMA48_16 && dsp_limit==77 && gate.enabled && gate.threshold==4);
    assert(fx_live.slot[0] && fx_live.slot[1] && !fx_live.slot[2] && llp_missing==4);
    assert(fx_get(fx_live.slot[0],0)==17 && llp_edit.midi[0].cc==55);
    assert(!llp_save(0,0));
    assert(llp_bank.preset[0].slot[2].parameter[0]==777 && llp_bank.preset[0].enabled[3]==4);
    int mode=store_pause_audio();
    assert(!store_change(fx_u32(delay_file+12),delay_file,delay_size,0));
    store_resume_audio(mode);
    assert(!llp_apply(0) && !llp_missing && fx_live.enabled==4);
    assert(fx_get(fx_live.slot[2],0)==777);
    // Capture a transient and switch to an all-bypassed scene before its echo.
    // The same CPU1 lane must return the echo across the scene boundary.
    delay=fx_live.slot[2];
    fx_put(delay->image,delay->value,0,20);
    fx_put(delay->image,delay->value,2,100);
    Master unity={.gain=GAIN_ONE};
    int32_t signal[16]={0}, output[16];
    for (unsigned i=0;i<32;++i) {
        signal[0]=i==4 ? 4000000 : 0;
        m3_transfer(&unity,signal,output,16);
        run_job();
    }
    llp_edit.enabled[2]=0;
    assert(!llp_scene(2) && !fx_live.enabled && !wet.active && wet.owner==fx_live.slot[2]);
    unsigned heard=0;
    for (unsigned i=0;i<600;++i) {
        m3_transfer(&unity,signal,output,16);
        for (unsigned j=0;j<16;++j) if (output[j]>100 || output[j]<-100) ++heard;
        run_job();
    }
    assert(heard);
    // Scene edits use the same compatible-size decision as other enables.
    gate.enabled=0;
    // Requalify the fixed mode after the injected failures.
    for (unsigned i=0;i<40;++i) {run_periods(1); run_job();}
    assert(!set_latency(-1,77) && active_mode==DMA48_8);
    unsigned old_ticks=delay->ticks8;
    delay->ticks8=modes[DMA48_8].period_ticks;
    assert(plan_graph(&(FxSetup){.slot={[2]=delay},.enabled=4},requested_services(),-1,77).mode!=DMA48_8);
    assert(!llp_scene(3) && active_mode!=DMA48_8 && fixed_mode==-1);
    delay->ticks8=old_ticks;
    // Requalify the fixed mode after the injected failures.
    for (unsigned i=0;i<40;++i) {run_periods(1); run_job();}
    assert(!set_latency(-1,77) && active_mode==DMA48_8);
    opened=opens; closed=closes; waited=foreground_waits; written=mutations;
    assert(!llp_scene(2));
    assert(llp_edit.scene==2 && llp_last_scene(0)==3);
    // With no new echo, every dry sample across a switch must pass at unity.
    no_events=1;
    for (unsigned block=0; block<LLP_QUIET_FRAMES/8+16; ++block) {
        for (unsigned j=0; j<16; ++j) signal[j]=block&1 ? 30000+(int)j : -30000-(int)j;
        if (block==LLP_QUIET_FRAMES/8 || block==LLP_QUIET_FRAMES/8+1) {
            // Manual transfers don't advance ALNK. Let the old route
            // finish one silent pair at each edit without seeding an echo.
            int level=irq_input_level;
            unsigned pairs=dma.stats->transfers;
            irq_input_level=0;
            next_event=clock_ticks+period;
            no_events=0;
            assert(!llp_scene(block==LLP_QUIET_FRAMES/8 ? 3 : 2));
            no_events=1;
            irq_input_level=level;
            assert(dma.stats->transfers==pairs+1);
            run_job();
        }
        m3_transfer(&unity,signal,output,16);
        run_job();
        if (block>=LLP_QUIET_FRAMES/8) assert(!memcmp(signal,output,sizeof signal));
        llp_idle_service();
    }
    assert(llp_quiet_frames==0);
    memset(signal,0,sizeof signal);
    while (llp_quiet_frames<LLP_QUIET_FRAMES-8) {
        m3_transfer(&unity,signal,output,16);
        run_job();
        llp_idle_service();
    }
    assert(opens==opened && closes==closed && foreground_waits==waited && mutations==written);
    m3_transfer(&unity,signal,output,16);
    run_job();
    assert(llp_quiet_frames>=LLP_QUIET_FRAMES);
    adaptive_usb_request=LOAD_IN;
    llp_idle_service();
    assert(mutations==written && opens==opened);
    adaptive_usb_request=0;
    no_events=0; next_event=clock_ticks+period;
    llp_idle_service();
    assert(llp_quiet_frames<0 && llp_last_scene(0)==2 && mutations>written && running);
    written=mutations;
    llp_idle_service();
    assert(written==mutations);
    assert(store_pause_audio()>=0);
    assert(llp_boot() && llp_active==0 && llp_edit.scene==2);
    puts("PASS live scenes at DMA16 and MINIMAL/DMA8: zero driver restarts, Flash writes or worker waits during playback; dry samples unchanged, delay tail audible, one deferred cursor commit");
    uint8_t request[11+456]={LLP_INFO,1}, file[456], out[128];
    unsigned n=0, base=llp_bank.generation;
    assert(!llp_exchange(request,7,out,&n) && n==12 && out[4]==40 && out[5]==3);
    request[0]=LLP_READ;
    memcpy(request+7,&base,4);
    for (unsigned offset=0;offset<sizeof file;offset+=n) {
        request[11]=offset; request[12]=offset>>8;
        assert(!llp_exchange(request,13,out,&n) && n && n<=128);
        memcpy(file+offset,out,n);
    }
    request[0]=LLP_PUT; request[5]=4;
    memcpy(request+11,file,sizeof file);
    assert(!llp_exchange(request,sizeof request,out,&n) && llp_bank.selected==0 && llp_bank.used==19);
    unsigned writes=mutations;
    assert(!llp_exchange(request,sizeof request,out,&n) && mutations==writes);
    request[5]=5;
    assert(llp_exchange(request,sizeof request,out,&n)==FX_ORDER);
    request[20]^=1;
    assert(llp_exchange(request,sizeof request,out,&n)==FX_FORMAT);
    // Re-import the same preset as an old 448-byte file. Default colors
    // expand before the retry comparison, so no extra NOR write is needed.
    request[5]=4;
    uint32_t header[]={LLP1_MAGIC,448};
    memcpy(request+11,header,8);
    memcpy(request+19,file+8,LLP1_PRESET_BYTES);
    uint32_t crc=llp_crc(request+11,448);
    memcpy(request+11+444,&crc,4);
    assert(!llp_exchange(request,459,out,&n) && mutations==writes);
    // Exercise the panel command from a populated preset with saved assignments.
    LlpPreset previous=llp_bank.preset[0];
    llp_panel_open();
    assert(llp_field==LLP_SAVE); panel_turn(1); panel_turn(1);
    assert(llp_field==LLP_NEW_EMPTY && !strcmp(llp_labels[llp_field],"NEW EMPTY"));
    panel_push();
    assert(llp_active==LLP_TEMP && llp_selected==0 && !llp_exists(2));
    assert(page==CHAIN_VIEW && chain_level==CH_BLOCKS && chain_cursor==0);
    assert(!memcmp(&previous,&llp_bank.preset[0],sizeof previous));
    assert(!llp_save(2,1) && llp_selected==2 && llp_exists(2));
    for (unsigned boot=0;boot<2;++boot) {
        if (boot) { assert(store_pause_audio()>=0); assert(llp_boot()); }
        assert(llp_active==2 && !llp_edit.scene && !fx_live.enabled && !llp_missing);
        for (unsigned i=0;i<FX_SLOTS;++i) assert(!fx_live.slot[i] && !llp_edit.slot[i].id);
        for (unsigned i=0;i<4;++i) assert(!llp_edit.enabled[i]);
        for (unsigned i=0;i<8;++i) assert(!llp_edit.midi[i].used);
        assert(!gate.enabled && fixed_mode==-1 && master_bpm==120 && dsp_limit==80);
    }
    assert(!llp_apply(0) && fx_live.slot[0]);
    // USB capture clips to PCM16, the monitor keeps EQ headroom for Master.
    int32_t hot[]={0x900000,-0x900000,536870912,-536870912};
    uint32_t packet[2];
    Master half={.gain=GAIN_ONE/2};
    usb_stream_set(&usb_audio.capture,48000,1);
    usb_stream_set(&usb_audio.playback,48000,1);
    usb_audio.playback.playing=1;
    usb_audio.playback.ready[0]=0;
    usb_audio.playback.ready[1]=0x80007fff;
    usb_audio.playback.produced=2;
    usb_send_pcm(hot,packet,2,1);
    assert(packet[0]==0x80007fff && packet[1]==0x80007fff);
    assert(usb_mix_pcm(hot,hot,packet,2,0)==hot);
    assert(hot[2]==536870912 && hot[3]==-536870912);
    graph_transfer(&half,hot,4);
    assert(hot[0]==0x480000 && hot[1]==-0x480000);
    // Neither an open MIDI interface nor a completed recording pins NEW.
    usb.up=usb.config=1;
    uac_defaults();
    for (unsigned dir=0;dir<=LOAD_OUT;dir+=LOAD_IN) {
        if (dir) {
            unsigned iface=dir==LOAD_IN ? UAC_AS_IF : UAC_ASO_IF;
            assert(set_interface(iface,1)==0x48);
            adaptive_service();
            assert(set_interface(iface,0)==0x48);
        }
        assert(!llp_new() && !adaptive_usb_request && !adaptive_services);
        assert(!chain_add(0,0) && fx_live.enabled==1 && active_mode==DMA48_8);
    }
    assert(!llp_new());
    for (unsigned send=0;send<3;++send) for (unsigned ret=0;ret<3;++ret) {
        assert(!editor_action(ED_USB_ROUTES,(uint8_t[]){send,ret},2));
        assert(send_gated==send && usb_return==ret);
        assert(editor_action(ED_USB_ROUTES,(uint8_t[]){3,0},2)==FX_BOUNDS);
        assert(send_gated==send && usb_return==ret);
        assert(set_interface(UAC_AS_IF,1)==0x48 && set_interface(UAC_ASO_IF,1)==0x48);
        adaptive_service();
        assert(adaptive_services==usb_services(LOAD_IN|LOAD_OUT));
        int32_t raw[16], out[16];
        Master unity={.gain=GAIN_ONE};
        UsbStream *play=&usb_audio.playback, *cap=&usb_audio.capture;
        for (unsigned i=0;i<8;++i) {
            raw[2*i]=0x100000;
            raw[2*i+1]=-0x100000;
            play->ready[i]=0xf8000800u;
        }
        play->produced=8;
        play->playing=1;
        m3_transfer(&unity,raw,out,16);
        assert(play->consumed==8 && cap->write==8);
        for (unsigned i=0;i<8;++i) {
            int v=ret==RETURN_OFF ? 0x100000 : 0x180000;
            assert(out[2*i]==v && out[2*i+1]==-v);
            assert(cap->samples[i]==(send==SEND_OUTPUT && ret==RETURN_INPUT ? 0xe8001800u : 0xf0001000u));
        }
        assert(set_interface(UAC_AS_IF,0)==0x48 && set_interface(UAC_ASO_IF,0)==0x48);
        adaptive_service();
    }
    page=EDIT_VALUE;
    service=USB_SERVICE;
    field=USB_SEND;
    panel_push(); assert(page==EDIT_VALUE && field==USB_SEND);
    panel_turn(-1);
    assert(!strcmp(panel_value(),"POST GATE"));
    panel_turn(1);
    assert(!strcmp(panel_value(),"OUTPUT"));
    field=OUTPUT;
    panel_turn(-1);
    assert(!strcmp(panel_value(),"INPUT"));
    uint8_t routes_request[]={ED_STATE,1,0,0,0,14,0}, routes_reply[132];
    unsigned routes_size=0;
    assert(!editor_exchange(routes_request,7,routes_reply,&routes_size) && routes_size==132);
    assert(routes_reply[17]==(llp_edit.scene | SEND_OUTPUT<<2 | RETURN_INPUT<<4));
    routes_request[5]=12;
    assert(!editor_exchange(routes_request,7,routes_reply,&routes_size) && routes_reply[17]==llp_edit.scene);
    assert(!llp_save(2,0));
    assert(store_pause_audio()>=0 && llp_boot());
    assert(send_gated==SEND_OUTPUT && usb_return==RETURN_INPUT);
    uint8_t exported[LLP2_FILE_BYTES];
    llp_encode(exported,sizeof exported,&llp_edit);
    LlpPreset portable;
    assert(!llp_decode(exported,sizeof exported,&portable) && !portable.usb_extra);
    assert(!llp_new() && !send_gated && !usb_return);
    assert(!llp_save(2,0));
    // Recall the empty preset at both frequencies during full-duplex USB.
    assert(!llp_apply(2));
    for (unsigned j=1;j<=2;++j) {
        int mode=latency_modes[j];
        unsigned rate=j==1 ? 44100 : 48000;
        usb.up=usb.config=1; uac_defaults();
        host_rate(0x84,rate); host_rate(4,rate);
        assert(!set_latency(mode,80));
        assert(set_interface(UAC_AS_IF,1)==0x48 && set_interface(UAC_ASO_IF,1)==0x48);
        adaptive_service();
        for (int on=1;on>=0;--on) {
            set_preset_clock_mode(&llp_edit,on ? OC_ON : OC_OFF);
            assert(!llp_save(2,0) && !llp_apply(2));
            assert(clock_domain==(on ? 396u : 360u) && active_mode==mode);
            assert(usb_audio.capture.enabled && usb_audio.playback.enabled);
            assert(usb_audio.capture.rate==rate && usb_audio.playback.rate==rate);
        }
        assert(set_interface(UAC_AS_IF,0)==0x48 && set_interface(UAC_ASO_IF,0)==0x48);
        adaptive_service();
    }
    assert(!llp_apply(0));
    // Separate active and worst scenes. Feed matched tick costs at each rate
    // so this deterministic comparison does not masquerade as pedal timing.
    unsigned before_clock=clock_changes;
    LlpPreset probe;
    llp_empty_defaults(&probe);
    set_preset_clock_mode(&probe,OC_AUTO);
    FxInstance inst=*fx_live.slot[0];
    inst.crc^=0x8142763bu;
    FxSetup probe_graph={.slot={&inst}};
    unsigned old_services=adaptive_usb_request;
    adaptive_usb_request=0;
    unsigned old_reamp=reamp; reamp=0;
    for (unsigned j=1;j<=2;++j) {
        probe.latency=j;
        int mode=latency_modes[j];
        unsigned deadline=modes[mode].period_ticks;
        inst.ticks8=inst.ticks16=deadline/20;
        probe.enabled[3]=1;
        assert(recall_clock(&probe,&probe_graph)==360);
        probe_graph.enabled=1;
        unsigned light=plan_graph(&probe_graph,0,mode,100).headroom;
        clock_domain=396;
        unsigned light_oc=plan_graph(&probe_graph,0,mode,100).headroom;
        clock_domain=360;
        inst.ticks8=inst.ticks16=deadline*3/5;
        assert(recall_clock(&probe,&probe_graph)==396);
        unsigned heavy=plan_graph(&probe_graph,0,mode,100).headroom;
        clock_domain=396;
        unsigned heavy_oc=plan_graph(&probe_graph,0,mode,100).headroom;
        clock_domain=360;
        assert(heavy_oc>heavy && light_oc>=light);
        printf("DMA%u model headroom 360/396 MHz: light %u/%u%%, heavy %u/%u%%\n",
               modes[mode].frames,light,light_oc,heavy,heavy_oc);
        probe.enabled[3]=0;
        assert(recall_clock(&probe,&probe_graph)==360);
    }
    adaptive_usb_request=old_services; reamp=old_reamp;
    uint8_t snapshot[136], state_request[7]={ED_STATE,9,0,0,0,2,0};
    unsigned size=0;
    assert(!editor_action(ED_OVERCLOCK,(uint8_t[]){OC_ON},1));
    assert(!editor_exchange(state_request,7,snapshot,&size) && size==130 && snapshot[129]==OC_ON);
    assert(editor_action(ED_OVERCLOCK,(uint8_t[]){3},1)!=FX_OK);
    assert(!llp_save(0,0) && clock_changes==before_clock);
    assert(!llp_apply(0) && clock_domain==396);
    unsigned recall_changes=clock_changes;
    assert(!llp_scene((llp_edit.scene+1)%4) && clock_changes==recall_changes);
    assert(!editor_action(ED_OVERCLOCK,(uint8_t[]){OC_OFF},1));
    assert(!llp_save(0,0) && !llp_apply(0) && clock_domain==360);
    // Flash commits the new preset even when both I2S reopen attempts fail.
    int restore_mode=active_mode;
    unsigned writes_before=mutations;
    fail_warm=1;
    fail_open=2;
    assert(llp_save(3,0)==FX_MODE && llp_active==3 && mutations>writes_before);
    assert(active_mode==-1 && !store_audio_restarted && !strcmp(audio_stop_reason,"I2S open failed"));
    clock_ticks+=1000000u*FM1_TICKS_PER_US;
    store_recover_audio();
    assert(store_audio_restarted && active_mode==restore_mode && !llp_apply(3));
    assert(!llp_apply(0));
    test_full_bank(file);
    puts("PASS LLP2 export/import, LLP1 upgrade, CRC, stale write and retry");
    puts("PASS LLP boot, duplicate instances, four bypass masks, wet tail ownership, MIDI learn/PC, panel, copy, failed activation, missing/reinstalled LLFX and torn NOR commits");
    return 0;
}
