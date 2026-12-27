// SPDX-License-Identifier: GPL-3.0-only
// Register/NOR model. Run the same ED_REPLACE command as the USB/BLE editor.
static unsigned replace_command(unsigned entry,unsigned slot)
{
    static unsigned token=50;
    uint8_t cmd[20]={ED_EDIT},reply[STORE_REPLY_BYTES];
    ota_wr32(cmd+1,++token);
    cmd[5]=ED_REPLACE;
    ota_wr32(cmd+7,editor_revision());
    ota_wr32(cmd+11,library.entries[entry].id);
    ota_wr32(cmd+15,library.entries[entry].generation);
    cmd[19]=slot;
    assert(store_result(cmd,sizeof cmd,reply)>=8);
    return reply[7];
}

static void library_revision(unsigned n,unsigned version)
{
    ota_wr32(fx_transfer+16,version);
    ota_wr32(fx_transfer+n-4,fx_crc32(fx_transfer,n-4));
}

static int test_preset_reclaim(const char *drive)
{
    store_supported=require_drained=model_dsp_preemption=1;
    memset(nor,0xff,sizeof nor);
    assert(!llp_boot() && !store_mount() && !llp_new());
    LlpPreset presets[5];
    int mode=park_preset_audio();
    assert(mode>=0);
    for (unsigned i=0;i<4;++i) {
        unsigned n=read_file(drive,fx_transfer,sizeof fx_transfer);
        unsigned id=0x78900000+i;
        if (i<2) {
            unsigned text=fx_u16(fx_transfer+28), extra=45000;
            unsigned end=fx_payload(fx_transfer)-fx_transfer+text;
            memmove(fx_transfer+end+extra,fx_transfer+end,n-end);
            memset(fx_transfer+end,0,extra);
            n+=extra;
            ota_wr32(fx_transfer+8,n);
            fx_transfer[28]=text+extra;
            fx_transfer[29]=(text+extra)>>8;
        } else {
            unsigned state=FX_STATE*3/5;
            fx_transfer[26]=state;
            fx_transfer[27]=state>>8;
            fx_transfer[38]=state>>16;
        }
        ota_wr32(fx_transfer+12,id);
        library_revision(n,1);
        assert(!fx_validate(fx_transfer,n) && !store_change(id,fx_transfer,n,0));
        llp_empty_defaults(&presets[i]);
        presets[i].slot[0].id=id;
        presets[i].enabled[0]=1;
        assert(!llp_write(i,0,&presets[i]));
    }
    presets[4]=presets[0];
    presets[4].slot[1].id=presets[1].slot[0].id;
    assert(!llp_write(4,0,&presets[4]) && store_resume_audio(mode));

    assert(!llp_load(0,0));
    for (unsigned repeat=0;repeat<3;++repeat) {
        assert(!llp_load(1,0) && llp_active==1 && recall_diagnostic.status==FX_CODE_RAM);
        assert(!llp_load(0,0) && llp_active==0 && recall_diagnostic.recovery==2);
    }
    stop_audio();
    assert(!llp_load(1,0) && llp_active==1 && running);
    assert(!llp_load(0,0));
    assert(!fx_toggle(0) && sound_changed());
    FxInstance *original=fx_live.slot[0];
    assert(llp_load(4,0)==FX_CODE_RAM && llp_active==0 && llp_selected==0);
    assert(fx_live.slot[0]==original && !fx_live.enabled && sound_changed());
    cut_at=mutations+1;
    assert(llp_load(1,0)==FX_IO);
    cut_at=0;
    assert(recall_diagnostic.recovery==3 && llp_active==0 && llp_selected==0);
    assert(fx_live.slot[0] && fx_live.slot[0]->crc==library.entries[0].file_crc);
    assert(!fx_live.enabled && sound_changed() && running);
    assert(!llp_load(2,0) && !llp_load(3,0) && llp_active==3);
    assert(recall_diagnostic.status==FX_STATE_RAM && recall_diagnostic.recovery==2);

    assert(!llp_load(0,0));
    original=fx_live.slot[0];
    mode=park_preset_audio();
    assert(mode>=0 && !store_file(0,fx_transfer,0));
    unsigned n=library.entries[0].size;
    library_revision(n,2);
    assert(!store_change(presets[0].slot[0].id,fx_transfer,n,0) && store_resume_audio(mode));
    assert(llp_load(1,0)==FX_CODE_RAM && recall_diagnostic.recovery==3);
    assert(fx_live.slot[0]==original && fx_u32(original->image+16)==1);
    assert(llp_active==0 && llp_selected==0 && fx_live.enabled==1 && running);

    // Both graphs need all sixteen slots. A detached ringing instance pins
    // the remaining bank even though code and state have spare capacity.
    assert(!llp_new());
    mode=park_preset_audio();
    assert(mode>=0);
    for (unsigned side=0;side<2;++side) {
        unsigned size=read_file(drive,fx_transfer,sizeof fx_transfer);
        unsigned id=0x78900010+side;
        ota_wr32(fx_transfer+12,id);
        library_revision(size,1);
        assert(!store_change(id,fx_transfer,size,0));
        llp_empty_defaults(&presets[side]);
        for (unsigned i=0;i<FX_SLOTS;++i) presets[side].slot[i].id=id;
        presets[side].enabled[0]=1;
        assert(!llp_write(side,0,&presets[side]));
    }
    assert(store_resume_audio(mode) && !llp_load(0,0));
    mode=park_preset_audio();
    FxSetup tail={.enabled=0};
    assert(mode>=0 && !store_file(0,fx_transfer,0));
    assert(!fx_stage(&tail,fx_transfer,library.entries[0].size,0,0));
    sync_tails.ringing=1u<<(tail.slot[0]-fx_instances);
    assert(!llp_recall(1,&presets[1],mode,1,0) && llp_active==1);
    assert(recall_diagnostic.status==FX_INSTANCES && recall_diagnostic.recovery==2);
    assert(!sync_tails.ringing && running);
    puts("PASS preset recall: code/state/instance reclaim, oversized refusal, cursor failure, deferred image and offline recovery");
    return 0;
}

static int test_library_update(const char *drive)
{
    store_supported=require_drained=model_dsp_preemption=1;
    memset(nor,0xff,sizeof nor);
    assert(!llp_boot() && !store_mount());
    for (unsigned test=0;test<3;++test) {
        unsigned n=read_file(drive,fx_transfer,sizeof fx_transfer);
        unsigned id=fx_u32(fx_transfer+12);
        if (test==1) {
            unsigned text=fx_u16(fx_transfer+28), extra=45000;
            unsigned end=fx_payload(fx_transfer)-fx_transfer+text;
            memmove(fx_transfer+end+extra,fx_transfer+end,n-end);
            memset(fx_transfer+end,0,extra);
            n+=extra;
            ota_wr32(fx_transfer+8,n);
            fx_transfer[28]=text+extra;
            fx_transfer[29]=(text+extra)>>8;
        }
        unsigned state=test==2 ? FX_STATE/4 : fx_state_bytes(fx_transfer);
        fx_transfer[26]=state;
        fx_transfer[27]=state>>8;
        fx_transfer[38]=state>>16;
        library_revision(n,10+test*2);
        assert(!store_edit(id,fx_transfer,n,0));
        assert(!chain_add(0,0) && !chain_add(0,1) && !llp_save(0,0));
        if (test) assert(!fx_toggle(1) && sound_changed());
        FxSetup old=fx_live;
        LlpPreset preset=llp_edit;
        library_revision(n,11+test*2);
        if (test==2) {
            state=FX_STATE/3;
            fx_transfer[26]=state;
            fx_transfer[27]=state>>8;
            fx_transfer[38]=state>>16;
            library_revision(n,15);
        }
        FxSetup next=old;
        unsigned affected=0;
        assert(llp_stage_update(&next,fx_transfer,n,&affected)==
               (test==1 ? FX_CODE_RAM : test==2 ? FX_STATE_RAM : FX_OK));
        if (test==2) assert(affected==1); // The first instance fits, the second does not.

        uint8_t cmd[7]={FX_PERSIST};
        ota_wr32(cmd+1,100+test);
        cmd[5]=n;
        cmd[6]=n>>8;
        fx_upload.id=100+test;
        fx_upload.size=fx_upload.received=n;
        fx_upload.committed=0;
        fx_transfer[n-1]^=1;
        unsigned writes=mutations;
        assert(fx_request(cmd,sizeof cmd)==FX_CRC && mutations==writes);
        fx_transfer[n-1]^=1;
        if (test) {
            cut_at=mutations+1;
            assert(fx_request(cmd,sizeof cmd)==FX_IO);
            assert(fx_live.slot[0]==old.slot[0] && fx_live.slot[1]==old.slot[1]);
            assert(!fx_upload.committed && running);
            cut_at=0;
        }
        unsigned expected=test ? FX_UPDATE_PENDING : FX_OK;
        assert(fx_request(cmd,sizeof cmd)==expected);
        assert(library.entries[0].version==11+test*2 && running);
        writes=mutations;
        assert(fx_request(cmd,sizeof cmd)==expected && mutations==writes);
        if (test) {
            assert(fx_live.slot[0]==old.slot[0] && fx_live.slot[1]==old.slot[1]);
            assert(fx_live.enabled==old.enabled && !memcmp(&preset,&llp_edit,sizeof preset) && sound_changed());
            run_periods(8);
            assert(running);
        } else {
            assert(fx_live.slot[0]!=old.slot[0] && fx_live.slot[1]!=old.slot[1]);
        }
        assert(!llp_new() && !llp_load(0,0));
        for (unsigned i=0;i<2;++i)
            assert(fx_u32(fx_live.slot[i]->image+16)==11+test*2);
        assert(!llp_new());
    }
    puts("PASS LLFX library update: hot, code/state RAM, atomic graph, recall, CRC, Flash failure and commit retry");
    return 0;
}

static int test_replace_module(const char *drive,const char *delay)
{
    store_supported=require_drained=model_dsp_preemption=1;
    memset(nor,0xff,sizeof nor);
    assert(!llp_boot() && !store_mount());
    unsigned n=read_file(drive,fx_transfer,sizeof fx_transfer);
    assert(!store_change(fx_u32(fx_transfer+12),fx_transfer,n,0));
    // Two distinct images each occupy over half the code and state pools.
    // Append padding to the executable section before the package trailer.
    unsigned padded=fx_u16(fx_transfer+28)+45000;
    unsigned off=fx_payload(fx_transfer)-fx_transfer+fx_u16(fx_transfer+28);
    memmove(fx_transfer+off+45000,fx_transfer+off,n-off);
    memset(fx_transfer+off,0,45000);
    n+=45000;
    ota_wr32(fx_transfer+8,n);
    fx_transfer[28]=padded; fx_transfer[29]=padded>>8;
    // Reuse the last field as a host option in the packed drive fixture.
    assert(fx_transfer[6]==4);
    fx_transfer[62]=200;
    uint8_t *tails=(uint8_t *)fx_param(fx_transfer,fx_transfer[32]-1);
    memset(tails,0,20); memcpy(tails,"TAILS",5);
    tails[14]=tails[16]=tails[18]=1; tails[19]=LLFX_UNIT_TAILS;
    uint8_t *ui=(uint8_t *)fx_ui(fx_transfer);
    ui[ui_header(ui)+2*(fx_transfer[32]-1)]=UI_SETUP;
    unsigned heavy=FX_STATE-((fx_state_bytes(fx_transfer)+15u)&~15u);
    fx_transfer[26]=heavy; fx_transfer[27]=heavy>>8;
    fx_transfer[38]=heavy>>16;
    for (unsigned id=1;id<=2;++id) {
        ota_wr32(fx_transfer+12,id);
        ota_wr32(fx_transfer+n-4,fx_crc32(fx_transfer,n-4));
        assert(!fx_validate(fx_transfer,n) && !store_change(id,fx_transfer,n,0));
    }
    fx_transfer[26]=FX_STATE-heavy; fx_transfer[27]=(FX_STATE-heavy)>>8; fx_transfer[38]=0;
    ota_wr32(fx_transfer+12,3);
    ota_wr32(fx_transfer+n-4,fx_crc32(fx_transfer,n-4));
    assert(!fx_validate(fx_transfer,n) && !store_change(3,fx_transfer,n,0));
    delay_size=read_file(delay,delay_file,sizeof delay_file);
    assert(!store_change(fx_u32(delay_file+12),delay_file,delay_size,0));
    unsigned alt=read_file(drive,fx_transfer,sizeof fx_transfer);
    ota_wr32(fx_transfer+12,0x76543210);
    library_revision(alt,2);
    assert(!store_change(0x76543210,fx_transfer,alt,0));
    for (unsigned i=0;i<100;++i) {
        assert(!llp_new() && !fx_live.enabled);
        assert(!chain_add(0,0) && fx_live.enabled==1);
        assert(!chain_remove(0) && !fx_live.enabled && running);
    }
    assert(!chain_add(0,0) && !chain_add(0,1));
    assert(!fx_toggle(1) && !(fx_live.enabled&2));
    llp_edit.enabled[1] &= ~2u;
    assert(!chain_replace(0,1,1));
    assert((fx_live.enabled&2) && (llp_edit.enabled[llp_edit.scene]&2));
    assert(!(llp_edit.enabled[1]&2));
    FxInstance *survivor=fx_live.slot[0];
    const uint8_t *shared=survivor->image;
    assert(shared==fx_live.slot[1]->image);
    // Keep the old image on cooldown, then requalify the replacement.
    FxSetup target=fx_live;
    assert(!store_read_module(5) && !fx_stage(&target,fx_transfer,alt,1,0));
    GraphKey key=graph_key(&target,requested_services());
    GraphTiming *history=timing_for(&key);
    FxInstance *original=fx_live.slot[1];
    unsigned attempts=dma_admission.attempts;
    history->faults=history->probe_failed=0xf8;
    history->retry=fm1_ticks();
    assert(replace_command(5,1)==FX_MODE && dma_admission.attempts==attempts);
    assert(fx_live.slot[1]==original && fx_live.enabled==3 && llp_edit.slot[1].id && running);
    history->retry-=2*1000000u*FM1_TICKS_PER_US;
    assert(!replace_command(5,1) && dma_admission.attempts==attempts+1);
    assert(fx_live.slot[1]!=original && fx_live.slot[0]==survivor && running);
    assert(history->faults==0xb8 && history->probe_failed==0xb8);
    history->faults=history->probe_failed=0;
    assert(!replace_command(0,1) && fx_live.slot[1]->image==shared);
    for (unsigned mode=0;mode<2;++mode) {
        assert(!set_latency(mode ? DMA48_16 : -1,80));
        for (unsigned rep=0;rep<4;++rep) {
            assert(!replace_command(1,1));
            assert(!fx_room(&fx_live,n,0) && !fx_room(&fx_live,fx_state_bytes(fx_live.slot[1]->image),1));
            unsigned old_bank=fx_live.slot[1]-fx_instances;
            assert(!fx_toggle(1) && (sync_tails.ringing & (1u<<old_bank)));
            assert(!replace_command(2,1) && fx_u32(fx_live.slot[1]->image+12)==2);
            assert(!(fx_live.enabled&2) && !(sync_tails.ringing & (1u<<old_bank)));
            assert(!fx_toggle(1));
            assert(!replace_command(0,1) && fx_live.slot[1]->image==shared);
        }
        online=0;
        assert(replace_command(4,1)==FX_MODE && !fx_live.slot[1] && !llp_edit.slot[1].id);
        assert(!strcmp(module_result(FX_MODE),"CPU1 offline"));
        online=1;
        assert(!chain_add(0,1));
        // A live wet tail must give up its state and CPU1 bank on removal.
        assert(!replace_command(4,1) && wet.active);
        for (unsigned block=0;block<32 && !wet.inflight;++block) run_periods(1);
        assert(wet.inflight);
        assert(!fx_toggle(1) && wet.owner);
        assert(!replace_command(1,1) && !wet.owner && !(fx_live.enabled&2));
        // Heavy allocation remains in slot 1. Removing slot 0 cannot make
        // another large image fit. The surviving graph continues running.
        fail_read=1;
        assert(replace_command(2,0)==FX_IO && fx_live.slot[0]==survivor);
        fail_read=0;
        assert(replace_command(2,0)==FX_STATE_RAM && !fx_live.slot[0] && !llp_edit.slot[0].id);
        assert(!chain_add(0,0));
        assert(replace_command(3,0)==FX_CODE_RAM && !fx_live.slot[0]);
        assert(!chain_add(0,0) && !fx_toggle(1));
        assert(!replace_command(0,1));
        survivor=fx_live.slot[0]; shared=survivor->image;
        assert(running && fx_live.slot[1]->image==shared);
    }
    puts("PASS destructive replace: shared code, contiguous code/state reuse, wet tail, post-release failure, MINIMAL/FIXED");
    return 0;
}
