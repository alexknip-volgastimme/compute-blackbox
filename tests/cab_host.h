// SPDX-License-Identifier: GPL-3.0-only
// Production NOR upload, loader, IRQ route and shared CPU1 dispatcher. Only
// the hardware registers, worker completion time and native bindings are modeled.
static unsigned persist_ir(uint8_t *file,unsigned n,unsigned token)
{
    uint8_t msg[7+256]={FX_BEGIN,token,0,0,0,n,n>>8,0,0};
    assert(!fx_request(msg,9));
    for (unsigned off=0;off<n;) {
        unsigned len=n-off<256?n-off:256;
        msg[0]=FX_WRITE; msg[5]=off; msg[6]=off>>8;
        memcpy(msg+7,file+off,len);
        assert(!fx_request(msg,len+7));
        off+=len;
    }
    msg[0]=IR_PERSIST; msg[5]=n; msg[6]=n>>8;
    unsigned rc=fx_request(msg,7);
    if (!rc) {
        unsigned before=mutations;
        assert(!fx_request(msg,7) && before==mutations);
        msg[0]=FX_PERSIST;
        assert(fx_request(msg,7)==FX_ORDER);
    }
    return rc;
}
static void test_lead_cab_dma(const uint8_t *cab, unsigned n, char **argv)
{
    unsigned k=read_file(argv[5],fx_transfer,sizeof fx_transfer);
    amp_size=read_file(argv[6],amp_file,sizeof amp_file);
    gate.enabled=1;
    assert(!set_latency(DMA48_32,80));
    assert(!fx_install(fx_transfer,k,0,0));
    assert(!fx_install(amp_file,amp_size,1,0));
    FxInstance *amp=fx_live.slot[1];
    assert(amp->process==ritmik_process);
    fx_put(amp->image,amp->value,0,3);
    assert(!fx_install(cab,n,2,0));
    assert(fx_live.slot[2]->head && fx_live.slot[2]->tail);
    fx_put(fx_live.slot[2]->image,fx_live.slot[2]->value,3,1);
    split_service();
    assert(spl.bound && spl.long_on);

    // Model cold probes whose sum is 305 us at DMA16 (deadline 333 us)
    // and 590 us at DMA32 (deadline 667 us). Execute the real chain.
    amp->ticks8=190*FM1_TICKS_PER_US;
    fx_live.slot[0]->ticks16=70*FM1_TICKS_PER_US;
    amp->ticks16=110*FM1_TICKS_PER_US;
    assert(!set_latency(-1,80));
    printf("MINIMAL selected %u frames for KENTAUR / RITMIK LEAD / CAB\n",dma.mode->frames);
    mode_is(16);
    unsigned faults=dma.stats->faults, opens_before=opens;
    for (unsigned i=0;i<128;++i) { run_periods(1); run_job(); }
    assert(dma.stats->faults==faults);
    dma_meter.block_window=period;
    dma_meter.previous_service=period-1;
    adaptive_observe(period-1,1,0);
    adaptive_service();
    assert(!set_latency(-1,80) && opens==opens_before);
    mode_is(16);
    for (unsigned i=0;i<3;++i) adaptive_observe(period-1,1,0);
    adaptive_service();
    mode_is(32);
    assert(!set_latency(-1,80));
    mode_is(32);
    // Manual clean playback can qualify an earlier rejected size.
    assert(!set_latency(DMA48_16,80));
    amp->ticks16=400*FM1_TICKS_PER_US;
    for (unsigned i=0;i<64;++i) { run_periods(1); run_job(); }
    assert(!set_latency(-1,80));
    mode_is(16);
    puts("PASS isolated spike holds DMA16, repeated pressure selects DMA32, clean FIXED16 qualifies MINIMAL");
}

static int test_cab_host(int argc,char **argv)
{
    // Native Linux has no AC79 FFT MMIO. Exercise the software fallback
    // here and the accelerated long-CAB path in strict COMPUMULATOR.
    wet_fft_failed=1;
    static uint8_t cab[16000], ir[LIR_MAX+1];
    unsigned n=read_file(argv[1],cab,sizeof cab);
    delay_size=read_file(argv[2],delay_file,sizeof delay_file);
    unsigned len=read_file(argv[3],ir,sizeof ir);
    unsigned order=atoi(argv[4]);
    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
    assert(!store_mount() && !persist_ir(ir,len,1));
    if (argc==7) { test_lead_cab_dma(cab,n,argv); return 0; }
    assert(!llp_boot_chain() && store_ready && !fx_live.slot[0]);
    ir[len-1]^=1;
    assert(persist_ir(ir,len,2)==FX_CRC);
    ir[len-1]^=1;
    assert(!fx_install(cab,n,order,0));
    FxInstance *cab_inst=fx_live.slot[order];
    // Missing slot selects the lowest available valid IR and updates the
    // control, including when a previously saved choice is unavailable.
    fx_put(cab_inst->image,cab_inst->value,0,7);
    // Micro presets validate the selected resource independently.
    fx_put(cab_inst->image,cab_inst->value,0,0);
    MicroRecord bound;
    micro_capture(cab_inst,&bound);
    assert(!micro_resource(cab_inst,&bound) && bound.resource_kind==1);
    assert(!micro_check(cab_inst,&bound));
    bound.resource^=1;
    assert(micro_apply(cab_inst,&bound)==FX_NOT_INSTALLED);
    fx_put(cab_inst->image,cab_inst->value,0,7);
    if (argc==6) {
        assert(!strcmp(argv[5],"duplex"));
        // With no wet owner, an idle mailbox between CAB phases still belongs to DSP.
        FxInstance *cab_only=fx_live.slot[order];
        fx_put(cab_only->image,cab_only->value,3,1);
        split_service();
        assert(spl.bound && spl.ir_slot==0 && fx_get(cab_inst,0)==0);
        assert(spl.long_on && !wet.owner);
        for (unsigned frames=8;frames<=16;frames*=2)
            for (unsigned rate=44100;rate<=48000;rate+=3900)
                usb_dma_trial(frames,rate,LOAD_IN|LOAD_OUT,0);
        return 0;
    }
    assert(!fx_install(delay_file,delay_size,1-order,0));
    FxInstance *c=fx_live.slot[order];
    assert(c->head && c->tail && c->state && wet.owner==fx_live.slot[1-order]);
    mode_is(8);
    fx_put(c->image,c->value,3,1);
    require_drained=0; // A stalled driver can only be closed while muted.
    no_events=1; // Stall the drain before the first IR read.
    split_service();
    assert(!spl.bound && !running && !store_audio_restarted);
    require_drained=1;
    no_events=0;
    clock_ticks+=1000000u*FM1_TICKS_PER_US;
    store_recover_audio();
    split_service(); // Same owner, slot and library revision.
    assert(spl.bound && spl.ir_slot==0 && fx_get(c,0)==0);
    assert(spl.long_on && spl.state_size==31484);
    // The oversized delay fixture leaves room for the workspace but not
    // for the tail in the state pool. Both arenas must protect live data.
    SplitBuffers *buffers=spl.buffers;
    uint8_t *tail=spl.state;
    assert((uintptr_t)buffers>=(uintptr_t)fx_state_pool &&
           (uintptr_t)(buffers+1)<=(uintptr_t)fx_state_pool+sizeof fx_state_pool);
    assert((uintptr_t)tail>=(uintptr_t)_llfx_banks &&
           (uintptr_t)tail+spl.state_size<=(uintptr_t)_llfx_banks+FX_POOL_BYTES);
    assert(((uintptr_t)spl.state%16)==0);
    mode_is(8);
    // Delay defaults to 363 ms, long after the last CAB reference sample.
    Master unity={.gain=GAIN_ONE,.position=50};
    unsigned faults=dma.stats->faults, before_wait=foreground_waits, wet_before=wet.misses;
    no_events=1; // Drive each eight-frame period explicitly below.
    // The modeled driver fed nonzero samples during its startup check.
    // Begin the impulse experiment at a fresh stream boundary.
    split_epoch();
    for (unsigned t=0;t<8256;t+=8) {
        int32_t in[16]={0},out[16];
        if (!t) { in[0]=65536; in[1]=-32768; }
        m3_transfer(&unity,in,out,16);
        run_job();
        for (unsigned i=0;i<8;++i) {
            unsigned at=t+i;
            // Custom IR at Volume 100% has unity output gain after mono summing.
            int y=at==0 ? 16384 : at==511 ? 4096 : at==512 ? 8192 : at==8191 ? 2048 : 0;
            if (abs(out[2*i]-y)>16 || abs(out[2*i+1]-y)>16) {
                fprintf(stderr,"order %u sample %u got %d/%d expected %d faults %u misses %u/%u drops %u\n",
                        order,at,out[2*i],out[2*i+1],y,dma.stats->faults,wet.misses,spl.misses,spl.drops);
                abort();
            }
        }
    }
    assert(!spl.misses && !spl.drops && wet.misses==wet_before && faults==dma.stats->faults && before_wait==foreground_waits);
    // Head and CPU1 tail must both reach the right channel while the left
    // remains the unscaled input. Reuse the same impulse reference above.
    split_epoch();
    fx_put(c->image,c->value,4,1);
    for (unsigned t=0;t<8256;t+=8) {
        int32_t in[16]={0}, out[16];
        if (!t) { in[0]=65536; in[1]=-32768; }
        m3_transfer(&unity,in,out,16);
        run_job();
        for (unsigned i=0;i<8;++i) {
            unsigned at=t+i;
            int y=at==0 ? 16384 : at==511 ? 4096 : at==512 ? 8192 : at==8191 ? 2048 : 0;
            assert(abs(out[2*i]-(at==0 ? 65536 : 0))<=1);
            assert(abs(out[2*i+1]-y)<=16);
        }
    }
    fx_put(c->image,c->value,4,2);
    split_epoch();
    for (unsigned t=0;t<512;t+=8) {
        int32_t in[16]={0}, out[16];
        if (!t) { in[0]=65536; in[1]=-32768; }
        m3_transfer(&unity,in,out,16);
        run_job();
        for (unsigned i=0;i<8;++i) {
            unsigned at=t+i;
            int y=at==0 ? 16384 : at==511 ? 4096 : at==512 ? 8192 : at==8191 ? 2048 : 0;
            assert(abs(out[2*i]-(at==0 ? 65536 : 0))<=1);
            assert(abs(out[2*i+1]-y)<=16);
        }
    }
    // Closed gate silences the CAB input while Recording still exposes RX.
    split_epoch();
    gate=(SmartGate){.enabled=1,.threshold=GATE_THRESHOLDS-1};
    adaptive_services|=LOAD_GATE;
    for (unsigned block=0;block<32;++block) {
        int32_t in[16], out[16];
        for (unsigned i=0;i<8;++i) {in[2*i]=65536; in[2*i+1]=-32768;}
        m3_transfer(&unity,in,out,16);
        run_job();
        for (unsigned i=0;i<8;++i) {
            assert(abs(out[2*i]-65536)<=1);
            assert(abs(out[2*i+1])<=16);
        }
    }
    adaptive_services&=~LOAD_GATE;
    gate.enabled=0;
    fx_put(c->image,c->value,4,0);
    split_epoch();
    // Hold the combined job across several return windows.
    int32_t zero[16]={0},out[16];
    unsigned limit=100;
    while (!spl.running && limit--) { run_job(); m3_transfer(&unity,zero,out,16); }
    assert(spl.running);
    for (unsigned i=0;i<140;++i) m3_transfer(&unity,zero,out,16);
    assert(spl.drops && spl.misses);
    unsigned epoch=spl.epoch;
    split_service();
    assert(!spl.long_on && spl.state && !fx_get(c,3) && spl.epoch!=epoch);
    run_job();
    split_service();
    assert(!spl.state && !spl.pending && !spl.work);
    fx_put(c->image,c->value,3,1);
    split_service();
    assert(spl.long_on);
    limit=150;
    while (!spl.running && limit--) { run_job(); m3_transfer(&unity,zero,out,16); }
    assert(spl.running);
    ir[20]='R'; // replace the same stable slot while CPU1 holds the old resource
    uint32_t crc=~0u;
    for(unsigned j=0;j<len-4;++j) {
        crc^=ir[j];
        for(unsigned b=0;b<8;++b) crc=(crc>>1)^((0u-(crc&1))&0xedb88320u);
    }
    crc=~crc;
    for(unsigned j=0;j<4;++j) ir[len-4+j]=crc>>(8*j);
    unsigned gen=spl.ir_generation;
    no_events=0; next_event=clock_ticks+period;
    assert(!persist_ir(ir,len,3));
    fail_read_after=2; // The first NOR sector contains the changed IR name.
    split_service();
    assert(!fail_read_after && spl.bound && spl.ir_generation==gen && spl.buffers->ir[20]!='R');
    unsigned reads_wait=foreground_waits;
    split_service();
    assert(foreground_waits==reads_wait && spl.ir_generation==gen);
    run_periods((250000u*FM1_TICKS_PER_US)/period+2);
    split_service();
    assert(spl.bound && spl.ir_generation!=gen && spl.buffers->ir[20]=='R');
    unsigned pauses=foreground_waits;
    assert(!fx_toggle(order));
    split_service();
    assert(!spl.owner && !spl.long_on);
    assert(!fx_toggle(order));
    split_service();
    assert(spl.bound && pauses==foreground_waits);
    unsigned generation=spl.ir_generation;
    assert(store_edit_ir(0,NULL,0,gen)==FX_ORDER); // replaced since enumeration
    assert(spl.bound && store_edit_ir(32,NULL,0,generation)==FX_BOUNDS);
    unsigned occupied=0;
    for (unsigned i=2;i<STORE_SECTORS;++i) occupied += !!library.owner[i];
    assert(!store_edit_ir(0,NULL,0,generation));
    int32_t probe[]={197,-301,0,42};
    split_process(c,probe,2);
    assert(probe[0]==197 && probe[1]==-301 && probe[2]==0 && probe[3]==42);
    unsigned remaining=0;
    for (unsigned i=2;i<STORE_SECTORS;++i) remaining += !!library.owner[i];
    assert(occupied-remaining==(len+STORE_PAYLOAD-1)/STORE_PAYLOAD);
    split_service();
    assert(!spl.bound && !spl.long_on && !spl.state && fx_live.slot[order]==c);
    unsigned writes=mutations;
    assert(!store_edit_ir(0,NULL,0,generation) && mutations==writes);
    int parked=store_pause_audio();
    assert(parked!=-2 && !store_mount());
    for (unsigned i=0;i<STORE_SLOTS;++i)
        assert(library.entries[i].kind!=STORE_IR || library.entries[i].id!=1);
    store_resume_audio(parked);
    assert(!persist_ir(ir,len,4));
    split_service();
    assert(spl.bound && spl.long_on);
    // Remove CAB while the worker still has its raw buffer pointers.
    no_events=1;
    limit=150;
    while (!spl.running && limit--) { run_job(); m3_transfer(&unity,zero,out,16); }
    assert(spl.running);
    FxSetup next=fx_live;
    next.slot[order]=NULL;
    next.enabled &= ~(1u<<order);
    assert(!fx_publish_route(&next,DMA_HOLD));
    split_service();
    assert(!spl.owner && spl.running && spl.job_owner==c && spl.buffers==buffers && spl.state==tail && spl.work);
    assert(fx_find_room(&next,sizeof *buffers,1,1)!=(uint8_t *)buffers);
    assert(fx_find_room(&next,spl.state_size,0,1)!=tail);
    run_job();
    split_service();
    assert(!spl.running && !spl.job_owner && !spl.buffers && !spl.state && !spl.work);
    assert(fx_find_room(&next,sizeof *buffers,1,1)==(uint8_t *)buffers);
    assert(fx_find_room(&next,31484,0,1)==tail);
    printf("PASS DMA8 %s: samples 0/511/512/8191, phase sharing, stalls, fallback, IR replacement/removal, Flash reclamation and CRC\n",
           order ? "Delay -> CAB" : "CAB -> Delay");
    return 0;
}
