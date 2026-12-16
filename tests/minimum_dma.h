// SPDX-License-Identifier: GPL-3.0-only
static void assert_minimum(unsigned frames,unsigned min,uint32_t id)
{
    uint8_t query[]={SPL_STATS,1,0,0,0,1,0}, reply[STORE_REPLY_BYTES];
    assert(store_dispatch(query,7,reply)==14 && !reply[7]);
    if (reply[8]!=frames || reply[9]!=min || fx_u32(reply+10)!=id)
        fprintf(stderr,"DMA actual/min/id %u/%u/%08x, expected %u/%u/%08x\n",
                reply[8],reply[9],fx_u32(reply+10),frames,min,id);
    assert(reply[8]==frames && reply[9]==min && fx_u32(reply+10)==id);
}

static int test_minimum_dma(const char *static_file,const char *conditional_file)
{
    uint8_t constant[512], conditional[512];
    unsigned a=read_file(static_file,constant,sizeof constant);
    unsigned b=read_file(conditional_file,conditional,sizeof conditional);
    assert(!fx_validate(constant,a) && !fx_validate(conditional,b));
    dma_probe_code_size=fx_u16(constant+28);
    assert(dma_probe_code_size<=sizeof dma_probe_code);
    memcpy(dma_probe_code,fx_payload(constant),dma_probe_code_size);
    // A valid CRC cannot make an invalid DMA declaration loadable.
    uint8_t *decl=(uint8_t *)fx_dma_record(conditional);
    decl[3]=0;
    ota_wr32(conditional+b-4,fx_crc32(conditional,b-4));
    assert(fx_validate(conditional,b)==FX_FORMAT);
    decl[3]=1;
    ota_wr32(conditional+b-4,fx_crc32(conditional,b-4));

    assert(!set_latency(DMA48_8,80));
    assert(fx_install(constant,a,0,0)==FX_MODE && !fx_live.slot[0]);
    assert_minimum(8,8,0);
    assert(!fx_install(conditional,b,0,0));
    FxInstance *inst=fx_live.slot[0];
    const uint8_t high[]={0,0,1,0}, low[]={0,0,0,0};
    unsigned started=opens;
    assert(editor_action(ED_PARAM,high,4)==FX_MODE && fx_get(inst,0)==0 && opens==started);
    assert(!set_latency(-1,80));
    assert(!editor_action(ED_PARAM,high,4) && fx_get(inst,0)==1);
    assert_minimum(32,32,0x444d4132);
    assert(!fx_install(constant,a,1,0));
    assert(set_latency(DMA48_16,80)==FX_MODE);
    assert(!fx_toggle(0) && sync_tails.ringing);
    assert_minimum(32,32,0x444d4132);
    assert(set_latency(DMA48_16,80)==FX_MODE);
    int32_t silence[32]={0}, out[32];
    for (unsigned f=0;f<64;f+=16) sync_tail_finish(silence,out,16,1);
    assert(!sync_tails.ringing);
    assert_minimum(32,16,0x444d4131);

    llp_active=LLP_TEMP;
    llp_edit.scene=0;
    llp_edit.enabled[1]=3;
    assert(!set_latency(DMA48_16,80));
    assert(llp_scene(1)==FX_MODE && llp_edit.scene==0 && fx_live.enabled==2);
    assert(!set_latency(-1,80));
    assert(!llp_scene(1) && fx_live.enabled==3);
    assert_minimum(32,32,0x444d4132);
    assert(!editor_action(ED_PARAM,low,4));
    adaptive_service(); // refresh the attribution key before the settle window
    run_periods(64);
    clock_ticks+=TOPOLOGY_SETTLE_TICKS;
    next_event=clock_ticks+period;
    adaptive_service();
    assert_minimum(16,16,0x444d4131);

    memset(nor,0xff,sizeof nor);
    store_supported=1;
    int previous=park_preset_audio();
    assert(previous>=0 && !store_mount());
    assert(!store_change(0x444d4131,constant,a,0));
    assert(!store_change(0x444d4132,conditional,b,0));
    assert(store_resume_audio(previous));
    LlpPreset preset=llp_edit;
    llp_capture(&preset);
    preset.latency=1; // FIXED 8, incompatible with the active static module.
    previous=park_preset_audio();
    assert(previous>=0 && llp_recall(LLP_TEMP,&preset,previous,0,0)==FX_MODE);
    assert_minimum(16,16,0x444d4131);
    assert(fx_live.slot[0]==inst && fx_get(inst,0)==0 && fixed_mode==-1);
    assert(!set_latency_override(LATENCY_SAFE));
    assert(!editor_action(ED_PARAM,high,4));
    assert_minimum(32,32,0x444d4132);
    assert(!set_latency(DMA48_8,80) && latency_index()==1);
    assert(set_latency_override(LATENCY_PRESET)==FX_MODE && latency_override==LATENCY_SAFE);
    assert_minimum(32,32,0x444d4132);
    assert(!set_latency_override(LATENCY_FIXED32) && fixed_mode==DMA48_32);
    assert(latency_index()==1);
    puts("PASS LLFX minimum DMA, FIXED rollback, adaptive params, two effects, scenes, presets and TAILS");
    return 0;
}
