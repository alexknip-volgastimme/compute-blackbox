// SPDX-License-Identifier: GPL-3.0-only
static int test_quadramaschine_storage(const char *file)
{
    static uint8_t bytes[65534];
    unsigned n=read_file(file,bytes,sizeof bytes);
    assert(!fx_validate(bytes,n) && bytes[32]==40 && fx_snapshot_bytes(bytes)==32);
    assert(fx_param(bytes,37)[20]+fx_param(bytes,37)[21]==209);
    assert(fx_param(bytes,38)[20]==209 && fx_param(bytes,38)[21]==7);
    assert(fx_param(bytes,39)[20]==216 && fx_param(bytes,39)[21]==7);
    unsigned table=fx_u16(fx_param(bytes,6)+22);
    uint8_t *alias=bytes+68+24*14+22;
    assert(table && fx_u16(alias)==table);
    // An interior pointer or a differently sized table is never a valid alias.
    const unsigned invalid[]={table+1,fx_u16(fx_param(bytes,0)+22),65535};
    for (unsigned i=0;i<sizeof invalid/sizeof *invalid;++i) {
        alias[0]=invalid[i]; alias[1]=invalid[i]>>8;
        ota_wr32(bytes+n-4,fx_crc32(bytes,n-4));
        assert(fx_validate(bytes,n)==FX_FORMAT);
    }
    alias[0]=table; alias[1]=table>>8;
    ota_wr32(bytes+n-4,fx_crc32(bytes,n-4));
    assert(fx_raw_input_requested(bytes));
    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
    assert(!llp_boot() && !store_mount());
    assert(!store_edit(fx_u32(bytes+12),bytes,n,0));
    assert(!fx_install(bytes,n,0,0));
    FxInstance *inst=fx_live.slot[0];
    assert(fx_get(inst,0)==0 && fx_get(inst,1)==0 && fx_get(inst,6)==54 && fx_get(inst,7)==31);
    assert(fx_get(inst,4)==61 && fx_get(inst,39)==61);
    assert(fx_meta_order(inst,4)==6 && fx_meta_order(inst,36)==38 &&
        fx_meta_order(inst,37)==4 && fx_meta_order(inst,38)==39 && fx_meta_order(inst,39)==5);
    uint8_t old_snapshot[32];
    memset(old_snapshot,0xff,sizeof old_snapshot);
    assert(fx_metadata_control(bytes,38)[0]==12);
    for (unsigned schema=1;schema<=5;++schema)
        assert(!fx_snapshot_value(inst,old_snapshot,38,1,NULL,schema));
    assert(fx_snapshot_value(inst,old_snapshot,38,1,NULL,6)==100);
    assert(!fx_get(inst,38) && fx_metadata_control(bytes,39)[0]==28);
    for (unsigned schema=1;schema<=6;++schema)
        assert(fx_snapshot_value(inst,old_snapshot,39,1,NULL,schema)==61);
    assert(fx_snapshot_value(inst,old_snapshot,39,1,NULL,7)==73);
    assert(fx_get(inst,14)==0 && fx_get(inst,15)==24);
    // A cold probe can exceed every size while the warmed current setting
    // fits DMA8. A changed parameter must invalidate that measured allowance.
    assert(!set_latency(DMA48_64,80));
    FxSetup measured_graph={.slot={inst},.enabled=1};
    assert(!fx_publish(&measured_graph));
    unsigned saved8=inst->ticks8, saved16=inst->ticks16;
    inst->ticks8=inst->ticks16=400*FM1_TICKS_PER_US;
    memset(inst->window_ticks,0,sizeof inst->window_ticks);
    inst->budget_frames=0;
    memset(timings,0,sizeof timings);
    observing=0;
    assert(plan_graph(&measured_graph,0,-1,90).mode<0);
    uint32_t key=fx_budget_key(inst);
    for (unsigned frame=0;frame<48000;frame+=8)
        fx_budget_observe(inst,8,40*FM1_TICKS_PER_US,key);
    assert(plan_graph(&measured_graph,0,-1,90).mode==DMA48_8);
    GraphKey before_key=graph_key(&measured_graph,0);
    unsigned value=fx_get(inst,0);
    fx_put(inst->image,inst->value,0,value==0 ? 1 : 0);
    GraphKey after_key=graph_key(&measured_graph,0);
    assert(memcmp(&before_key,&after_key,sizeof before_key));
    assert(plan_graph(&measured_graph,0,-1,90).mode<0);
    fx_put(inst->image,inst->value,0,value);
    fixed_mode=-1;
    clock_ticks+=2100000u*FM1_TICKS_PER_US;
    next_event=clock_ticks+period;
    adaptive_pending=0;
    adaptive_service();
    mode_is(64);
    assert(!set_latency(-1,80));
    mode_is(8);
    puts("PASS measured LLFX admission, parameter invalidation and explicit MINIMAL recalculation");
    // A prior veto cannot hide all compatible trial sizes. Force rollback
    // scratch exhaustion with one live byte at the end of the QM history.
    inst->budget_frames=0;
    GraphTiming *veto=timing_for(&before_key);
    veto->budget=veto->faults=(1u<<MODE_COUNT)-1;
    unsigned last=fx_state_bytes(inst->image)-1;
    inst->state[last]=91;
    assert(fx_publish(&measured_graph)==FX_MODE && dma_admission.result==PROBE_NO_SCRATCH);
    assert(fx_live.enabled==1 && inst->state[last]==91 && active_mode==DMA48_8);
    unsigned attempts=dma_admission.attempts;
    assert(fx_publish(&measured_graph)==FX_MODE && dma_admission.attempts==attempts);
    // Panel and editor topology changes must go through the same cooldown.
    assert(fx_publish_route(&measured_graph,DMA_TOPOLOGY)==FX_MODE);
    assert(!strcmp(adaptive_reason,"DMA trial: retry shortly") && dma_admission.attempts==attempts);
    inst->state[last]=0;
    // The short cooldown expires and the same running graph can be qualified
    // again with the zero history suffix omitted from the scratch copy.
    clock_ticks+=1100000u*FM1_TICKS_PER_US;
    next_event=clock_ticks+period;
    assert(!fx_publish_route(&measured_graph,DMA_TOPOLOGY) && fx_live.slot[0]==inst && fx_live.enabled==1);
    assert(dma_admission.attempts==attempts+1 && dma_admission.selected==8);
    assert(!(veto->faults&(1u<<DMA48_8)) && !(veto->budget&(1u<<DMA48_8)));
    inst->ticks8=saved8; inst->ticks16=saved16;
    // Keep the established USB DMA and its measured interval. A cold stream,
    // a faulted epoch or a replacement above that interval still refuses.
    const unsigned duplex=LOAD_IN|LOAD_OUT;
    GraphTiming *previous=observing;
    GraphTiming streamed={.key=graph_key(&fx_live,duplex)};
    FxInstance candidate=*inst;
    candidate.crc^=1;
    candidate.budget_frames=0;
    candidate.ticks8=110*FM1_TICKS_PER_US;
    FxSetup replacement={.slot={&candidate},.enabled=1};
    observing=&streamed;
    streamed.demand[active_mode]=25*FM1_TICKS_PER_US;
    streamed.window[active_mode]=modes[active_mode].period_ticks;
    assert(plan_graph(&replacement,duplex,-1,90).mode<0);
    streamed.paired[active_mode]=SHORT_PROVEN_BLOCKS;
    assert(plan_graph(&replacement,duplex,-1,90).mode==active_mode);
    streamed.faults=1u<<active_mode;
    assert(plan_graph(&replacement,duplex,-1,90).mode<0);
    streamed.faults=0;
    candidate.ticks8=modes[active_mode].period_ticks;
    assert(plan_graph(&replacement,duplex,-1,90).mode<0);
    observing=previous;
    unsigned values[40];
    for (unsigned i=0;i<40;++i) {
        FxControl c=fx_control(bytes,i);
        values[i]=i>=38 || i%2 || (i>=6 && (i-6)%8==0) ? c.max : c.min;
        fx_put(inst->image,inst->value,i,values[i]);
    }
    MicroRecord row;
    micro_capture(inst,&row);
    assert(!micro_write(0,&row) && row.reserved[1]);
    assert(!llp_save(0,1));
    int mode=store_pause_audio();
    assert(mode!=-2 && !llp_mount() && !llp_cache(0));
    assert(store_resume_audio(mode) && !llp_apply(0));
    inst=fx_live.slot[0];
    for (unsigned i=0;i<40;++i) assert(fx_get(inst,i)==values[i]);
    for (unsigned i=0;i<40;++i) fx_put(inst->image,inst->value,i,fx_control(bytes,i).initial);
    assert(!micro_row(inst,MICRO_USER,&row) && !micro_apply(inst,&row));
    for (unsigned i=0;i<40;++i) assert(fx_get(inst,i)==values[i]);
    fx_put(inst->image,inst->value,0,1);
    fx_put(inst->image,inst->value,1,0);
    for (int mode=0;mode<2;++mode) {
        fx_put(inst->image,inst->value,1,mode);
        assert(fx_meta_visible(inst,0) && fx_meta_visible(inst,1));
        assert(fx_meta_visible(inst,2)==mode && fx_meta_visible(inst,3)==mode);
        for (unsigned i=6;i<38;i+=8) {
            assert(fx_meta_visible(inst,i+1)!=mode && fx_meta_visible(inst,i+2)==mode);
            assert(!memcmp(fx_param(bytes,i+1),fx_param(bytes,i+2),12));
        }
    }
    tempo_tap(1000);
    tempo_tap(1750);
    assert(llfx_master_bpm(inst->value)==80);
    assert(!llp_set_midi_bpm(1));
    for (unsigned clock=0;clock<=24;++clock)
        tempo_clock_tick(2000+clock*20,2000+clock*20);
    assert(llfx_master_bpm(inst->value)==125);
    puts("PASS QUADRAMASCHINE 40-field LLP and Micro Preset recall, Tap Tempo and MIDI Clock");
    return 0;
}
