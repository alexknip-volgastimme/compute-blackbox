// SPDX-License-Identifier: GPL-3.0-only
// Drive the released TIMER5, EP4, ASRC and ALNK transfer paths on separate
// clocks. Complete worker jobs between IRQs, as on the two-core target.
static void host_rate(unsigned ep, unsigned rate)
{
    const uint8_t setup[8] = {0x22,1,0,1,ep,0,3,0};
    memcpy(ep0buf,setup,8);
    endpoint_regs[0][1] = 1;
    ep0_service();
    assert(endpoint_regs[0][1] == 0x40);
    ep0buf[0] = rate;
    ep0buf[1] = rate >> 8;
    ep0buf[2] = rate >> 16;
    endpoint_regs[0][6] = 3;
    endpoint_regs[0][1] = 1;
    ep0_service();
    assert(endpoint_regs[0][1] == 0x48);
}

static void usb_dma_trial(unsigned frames, unsigned rate, unsigned directions, int with_wet)
{
    enum { MS = 2400 };
    unsigned capture = directions & LOAD_IN, playback = directions & LOAD_OUT;
    usb.up = usb.config = 1;
    uac_defaults();
    host_rate(0x84,rate);
    host_rate(4,rate);
    assert(!set_latency(frames == 128 ? DMA48_128 : frames == 16 ? DMA48_16 : -1,80));
    mode_is(frames);
    unsigned opened = opens;
    if (capture) assert(set_interface(UAC_AS_IF,1) == 0x48);
    if (playback) assert(set_interface(UAC_ASO_IF,1) == 0x48);
    adaptive_service();
    // Changing to MINIMAL during a DMA16 stream must keep the stream at 16.
    assert(!set_latency(-1,80));
    mode_is(frames);
    assert((adaptive_services & (LOAD_IN|LOAD_OUT)) == directions);
    Master unity = {.gain = GAIN_ONE};
    int32_t raw[2*MAX_FRAMES], out[2*MAX_FRAMES];
    for (unsigned i = 0; i < frames; ++i) {
        raw[2*i] = 786432;
        raw[2*i+1] = -786432;
    }
    uint32_t pc_sample = 0x2100f100u;
    unsigned in_frames = 0, cpu1_batches = 0, calls_before = calls8+calls16, passes = 0;
    unsigned missed = wet.misses, waits = foreground_waits;
    int cpu1_reserved = with_wet;
#if COMPUTE_M7
    int long_ir = spl.long_on;
    unsigned split_misses = spl.misses, drops = spl.drops, overruns = spl.overruns;
    cpu1_reserved |= long_ir;
#endif
    unsigned under = usb_audio.capture.underruns + usb_audio.playback.underruns;
    unsigned over = usb_audio.capture.overruns + usb_audio.playback.overruns;
    unsigned midi = mi_w;
    uint64_t phase = 0;
    no_events = 1;
    for (unsigned t = 0; t < MS*2; ++t) {
        unsigned ms = t / 2, sof = ms+1;
        if (playback && (t == MS || t == MS+600)) {
            reamp = t == MS;
            adaptive_service();
        }
        common_regs[S_FRAME1] = sof & 255;
        common_regs[S_FRAME2] = (sof >> 8) & 7;
        if (!(t & 1)) {
            endpoint_regs[4][1] = 0;
            if (playback) {
                unsigned n = rate/1000 + (rate == 44100 && ms % 10 == 9);
                for (unsigned i=0; i<n; ++i) ep4rx[i] = pc_sample;
                endpoint_regs[4][S_RXCSR1-16] = 1;
                endpoint_regs[4][6] = 4*n;
            }
            if (!(ms % 20)) {
                memcpy(ep1rx,(uint8_t[]){11,0xb0,16,ms & 127},4);
                endpoint_regs[1][S_RXCSR1-16] = 1;
                endpoint_regs[1][6] = 4;
                common_regs[S_INTRRX1] = 2;
            }
        }
        usb_poll();
        if (pending == usb_render_batch) ++cpu1_batches;
        run_job();
        mi_r = mi_w;
        if (capture && !(t & 1)) {
            in_frames += in_bytes/4;
            if (ms > 24)
                for (unsigned i=0; i<in_bytes/4; ++i) assert(ep4tx[i] == 0xf4000c00u);
        }
        phase += 24000ull * (rate == 44100 ? 1000750 : 999350);
        while (phase >= frames*1000000000ull) {
            phase -= frames*1000000000ull;
            ++dma.stats->events[RX];
            run_job();
            m3_transfer(&unity,raw,out,frames*2);
            if (reamp) {
                for (unsigned i=0;i<frames;++i) {
                    assert(out[2*i] == (int16_t)pc_sample*256);
                    assert(out[2*i+1] == (int16_t)(pc_sample >> 16)*256);
                }
                ++passes;
            }
        }
    }
    assert(!playback || passes);
    assert(cpu1_reserved ? !cpu1_batches : cpu1_batches > 0);
#if COMPUTE_M7
    if (long_ir) {
        assert(spl.long_on && spl.sequence > 0);
        assert(spl.misses == split_misses && spl.drops == drops && spl.overruns == overruns);
    }
    if (!long_ir || with_wet)
#endif
        assert(calls8+calls16 > calls_before);
    assert(wet.misses == missed && foreground_waits == waits && opens == opened);
    assert(in_frames == (capture ? rate*MS/1000 : 0));
    assert(usb_audio.capture.underruns + usb_audio.playback.underruns == under);
    assert(usb_audio.capture.overruns + usb_audio.playback.overruns == over);
    assert(mi_w-midi == MS/20 && usb_audio.clock.observed_ms >= 512);
    assert(set_interface(UAC_AS_IF,0) == 0x48 && set_interface(UAC_ASO_IF,0) == 0x48);
    run_job();
    no_events = 0;
    next_event = clock_ticks+period;
    adaptive_service();
    printf("PASS DMA%u, USB %u Hz, %s%s, wet %d, USB worker batches %u, no XRUN or restart\n",
           frames,rate,capture ? "IN" : "",playback ? "OUT" : "",with_wet,cpu1_batches);
}

// Cold module peaks exceed DMA8. Admission needs 32 measured paired IRQs,
// preserves a real peak even before a new simplex route is warmed up, and
// must reject a second direction without disturbing the accepted first one.
static void usb_admission_test(void)
{
    usb.up = usb.config = 1;
    uac_defaults();
    assert(!set_latency(-1,80));
    mode_is(8);
    unsigned opened = opens, mode = active_mode;
    FxInstance *inst = fx_live.slot[0];
    unsigned cold = inst->ticks8;
    inst->ticks8 = period;
    run_periods(SHORT_PROVEN_BLOCKS + 2);
    GraphTiming *dry = observing;
    unsigned paired = dry->paired[mode];
    assert(paired == SHORT_PROVEN_BLOCKS);
    dry->paired[mode] = paired - 1;
    assert(set_interface(UAC_AS_IF,1) == 0x60);
    assert(!uac.alt && !adaptive_usb_request && !usb_audio.capture.enabled);
    dry->paired[mode] = paired;
    assert(set_interface(UAC_AS_IF,1) == 0x48);
    adaptive_service();
    assert(adaptive_services == LOAD_IN && observing != dry);

    unsigned peak = observing->demand[mode];
    unsigned window = dry->window[mode];
    assert(window && !observing->paired[mode]);
    // The IRQ fits alone, but adding playback would exceed the 90% budget.
    adaptive_observe(window * MINIMAL_DSP_LIMIT / 100, 1, 0);
    assert(set_interface(UAC_ASO_IF,1) == 0x60);
    assert(!strcmp(adaptive_reason, "USB DMA: no budget"));
    assert(!uo.alt && !usb_audio.playback.enabled && adaptive_usb_request == LOAD_IN);
    assert(uac.alt && usb_audio.capture.enabled && adaptive_services == LOAD_IN);

    GraphTiming *capture = observing;
    capture->demand[mode] = peak;
    assert(set_interface(UAC_ASO_IF,1) == 0x48);
    // New pressure after ACK must not leave the host streaming into an
    // unapplied service mask. Keep rendering and report the live pressure.
    adaptive_observe(window * MINIMAL_DSP_LIMIT / 100, 1, 0);
    adaptive_service();
    assert(adaptive_services == (LOAD_IN | LOAD_OUT) && adaptive_warning);
    adaptive_service();
    assert(adaptive_warning && !strcmp(adaptive_reason, "Peak exceeds limit"));
    capture->demand[mode] = peak;
    run_periods(SHORT_PROVEN_BLOCKS + 2);
    assert(set_interface(UAC_AS_IF,0) == 0x48);
    adaptive_service();
    assert(adaptive_services == LOAD_OUT && !adaptive_warning);
    inst->ticks8 = cold;
    assert(set_interface(UAC_ASO_IF,0) == 0x48);
    adaptive_service();
    assert(!adaptive_services && opens == opened);
    // NEW parks ALNK while TIMER5 keeps running. A real bus suspend can
    // arrive after both endpoint pumps have already stopped.
    for (unsigned dir=LOAD_IN;dir<=LOAD_OUT;dir*=2) {
        unsigned iface=dir==LOAD_IN ? UAC_AS_IF : UAC_ASO_IF;
        assert(set_interface(iface,1)==0x48);
        adaptive_service();
        uac_service();
        active_mode=-1;
        uac_service();
        assert(adaptive_usb_request==dir);
        assert(!usb_audio.capture.enabled && !usb_audio.playback.enabled);
        usb.suspended=1;
        uac_service();
        assert(!adaptive_usb_request && !(requested_services()&(LOAD_IN|LOAD_OUT)));
        assert(uac.alt || uo.alt);
        active_mode=mode;
        adaptive_service();
        assert(!adaptive_services);
        usb.suspended=0;
        uac_service();
        assert(adaptive_usb_request==dir && (m3_load()&dir));
        assert(set_interface(iface,0)==0x48);
        adaptive_service();
        assert(!adaptive_services && !adaptive_usb_request && !uac.alt && !uo.alt);
    }
    // A previous dry peak (just enough room to open capture) is not
    // a second USB reservation after 32 actual capture callbacks.
    run_periods(SHORT_PROVEN_BLOCKS+2);
    dry=observing;
    GraphKey duplex=graph_key(&fx_live,LOAD_IN|LOAD_OUT);
    timing_for(&duplex)->paired[mode]=0;
    unsigned old_peak=dry->demand[mode];
    dry->demand[mode]=dry->window[mode]*MINIMAL_DSP_LIMIT/100-3*FM1_TICKS_PER_US;
    assert(set_interface(UAC_AS_IF,1)==0x48);
    adaptive_service();
    assert(set_interface(UAC_ASO_IF,1)==0x60);
    run_periods(SHORT_PROVEN_BLOCKS+2);
    assert(observing->paired[mode]==SHORT_PROVEN_BLOCKS && usb_baseline==dry);
    assert(set_interface(UAC_ASO_IF,1)==0x48);
    dry->demand[mode]=old_peak;
    assert(set_interface(UAC_ASO_IF,0)==0x48 && set_interface(UAC_AS_IF,0)==0x48);
    adaptive_service();
#if COMPUTE_M7
    // Empty -> re-add the exact graph previously timed dry. The isolated
    // cold cost can exceed a whole period. Neither partial history nor
    // a known fault on the target authorizes an edit on the pinned DMA.
    run_periods(SHORT_PROVEN_BLOCKS+2);
    FxSetup saved=fx_live, empty={0};
    dry=observing;
    assert(!fx_publish(&empty));
    assert(set_interface(UAC_AS_IF,1)==0x48);
    adaptive_service();
    inst->ticks8=period;
    GraphKey key=graph_key(&saved,LOAD_IN);
    GraphTiming *target=timing_for(&key);
    target->paired[mode]=0;
    dry->paired[mode]=SHORT_PROVEN_BLOCKS-1;
    assert(plan_graph_for(&saved,LOAD_IN,-1,80,8,DMA_TOPOLOGY).mode<0);
    dry->paired[mode]=SHORT_PROVEN_BLOCKS;
    target->faults|=1u<<mode;
    assert(plan_graph_for(&saved,LOAD_IN,-1,80,8,DMA_TOPOLOGY).mode<0 && !fx_live.enabled);
    target->faults&=~(1u<<mode);
    assert(!fx_publish_edit(&saved) && fx_live.enabled==1 && active_mode==(int)mode);
    inst->ticks8=cold;
    assert(set_interface(UAC_AS_IF,0)==0x48);
    adaptive_service();
#endif
    puts("PASS MINIMAL measured USB admission, budget STALL, duplex and simplex without DMA restart");
}

static void usb_epoch_test(void)
{
    // A rate change may interrupt an in-flight capture batch. The new endpoint
    // can immediately start again without waiting for, or replaying, the old job.
    usb.up = usb.config = 1;
    uac_defaults();
    assert(!set_latency(-1,80));
    assert(set_interface(UAC_AS_IF,1) == 0x48);
    adaptive_service();
    run_periods(42);
    assert(observing->paired[active_mode] == 32);
    usb_pump_asrc();
    assert(pending == usb_render_batch && usb_batch.capture.count);
    host_rate(0x84,48000);
    assert(usb_audio.capture.epoch != usb_batch.capture.epoch);
    run_job();
    usb_pump_asrc();
    assert(!pending && !usb_audio.capture.produced && !usb_audio.capture.primed);
    assert(set_interface(UAC_AS_IF,0) == 0x48);
    adaptive_service();
    unsigned before = completed;
    for (unsigned i=0;i<16;++i) { usb_poll(); run_job(); }
    assert(completed == before);
}

static void usb_filter_test(void)
{
    // Both execution paths must preserve stereo FIR output and fractional
    // phase over a wrap of the input ring.
    uint32_t input[192], expected[USB_MAX_FRAMES];
    for (unsigned i=0;i<192;++i) input[i] = i*2654435761u;
    for (unsigned offload=0;offload<2;++offload) {
        UsbStream synchronous = {0}, staged = {0};
        UsbAsrcBlock block = {0};
        usb_stream_set(&synchronous,44100,1);
        usb_stream_set(&staged,44100,1);
        synchronous.write = synchronous.read = staged.write = staged.read = USB_RING-8;
        usb_push(&synchronous,input,192);
        usb_push(&staged,input,192);
        for (unsigned j=0;j<3;++j) {
            float ratio = 48000.f/44100;
            usb_prepare(&staged,&block,ratio,offload,8);
            assert(block.count == USB_MAX_FRAMES);
            if (offload) usb_filter_block(&block);
            usb_convert(&synchronous,expected,block.count,ratio);
            assert(!memcmp(block.output,expected,block.count*sizeof *expected));
            assert(staged.phase == synchronous.phase && staged.read == synchronous.read);
        }
    }
}
