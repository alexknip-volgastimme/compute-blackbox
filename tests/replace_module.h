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
    assert(!chain_add(0,0) && !chain_add(0,1));
    assert(!fx_toggle(1) && !(fx_live.enabled&2));
    llp_edit.enabled[1] &= ~2u;
    assert(!chain_replace(0,1,1));
    assert((fx_live.enabled&2) && (llp_edit.enabled[llp_edit.scene]&2));
    assert(!(llp_edit.enabled[1]&2));
    FxInstance *survivor=fx_live.slot[0];
    const uint8_t *shared=survivor->image;
    assert(shared==fx_live.slot[1]->image);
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
