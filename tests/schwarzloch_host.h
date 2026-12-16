// SPDX-License-Identifier: GPL-3.0-only
// This M8 register model predates the FFT service. Exercise CAB's built-in
// software path for the duplex test. Only the local fixture is changed.
static void schwarzloch_software_cab(uint8_t *cab, unsigned size)
{
    assert(fx_crc_ok(cab,size));
    if (!FX_HARDWARE_FFT && fx_split_fft256(cab)) {
        assert(fx_validate(cab,size)==FX_ABI);
        cab[fx_metadata(cab)-cab+9] &= ~META_REAL_FFT2048;
        uint32_t crc=fx_crc32(cab,size-4);
        memcpy(cab+size-4,&crc,4);
    }
}

static void schwarzloch_panel(FxInstance *rev, uint8_t *settings, unsigned *visited)
{
    for (;;) {
        FxMenu menu;
        fx_menu_build(&menu,rev);
        unsigned i=menu.items[menu.cursor];
        assert(page==FX_VIEW && fx_field==i);
        if (i>FX_BACK) {
            panel_push();
            panel_turn(1);
            schwarzloch_panel(rev,settings,visited);
            panel_turn(1);
            assert(fx_field==FX_BACK);
            panel_push();
        } else if (i<rev->image[32]) {
            unsigned before=fx_get(rev,i);
            panel_push();
            panel_turn(i==9 ? -1 : 1);
            assert(fx_get(rev,i)==(i==9 ? 0 : before+1));
            if (i==9) {
                assert(before==1 && !strcmp(fx_choice(rev->image,i,0),"Off"));
                panel_turn(1);
            }
            settings[i]=fx_get(rev,i);
            *visited|=1u<<i;
            panel_push();
        }
        fx_menu_build(&menu,rev);
        if (menu.cursor+1==menu.count) return;
        panel_turn(1);
    }
}

static int test_schwarzloch_host(char **paths)
{
    schwarzloch_size = read_file(paths[1], schwarzloch_file, sizeof schwarzloch_file);
    memset(nor, 0xff, sizeof nor);
    store_supported = require_drained = 1;
    assert(!llp_boot() && !store_mount());
    assert(!store_change(fx_u32(schwarzloch_file+12), schwarzloch_file, schwarzloch_size, 0));
    assert(!fx_install(schwarzloch_file, schwarzloch_size, 3, 0));
    FxInstance *rev = fx_live.slot[3];
    assert(rev && !wet.owner && rev->process == schwarzloch_process);
    assert(!strcmp(fx_choice(rev->image,0,2), "BLACKHOLE"));
    panel_effect_open(3);
    uint8_t settings[11]={0};
    unsigned visited=0, bit=1u<<(rev-fx_instances);
    schwarzloch_panel(rev,settings,&visited);
    assert((visited&0x3ff)==0x3ff);
    // Restore unity dry after exercising every panel control.
    fx_put(rev->image,rev->value,8,LLFX_LEVEL_UNITY);
    settings[8]=LLFX_LEVEL_UNITY;
    assert(!llp_save(0,1) && !llp_save(1,1));
    assert(!llp_scene(1) && !fx_toggle(3));
    assert(!llp_scene(0) && !sync_tails.ringing);
    // Fill the tank, then recall a scene and a saved preset with no new input.
    assert(!set_latency(DMA48_8,80));
    Master unity = {.gain=GAIN_ONE, .position=50};
    no_events=1;
    int32_t in[16], out[16];
    for (unsigned t=0; t<320; ++t) {
        for (unsigned i=0; i<16; ++i) in[i] = ((int)((i+5*t)%37)-18)*30000;
        m3_transfer(&unity,in,out,16);
        if (!t) assert(!memcmp(in,out,sizeof in));
        run_job();
    }
    memset(in,0,sizeof in);
    assert(!llp_scene(1) && sync_tails.ringing==bit && !wet.owner);
    for (unsigned pass=0; pass<3; ++pass) {
        unsigned audible=0;
        for (unsigned t=0; t<12000; ++t) {
            m3_transfer(&unity,in,out,16);
            if (t>=11500) for (unsigned i=0; i<16; ++i) audible |= abs(out[i]) > 8;
            run_job();
        }
        assert(audible);
        if (pass<2) {
            no_events=0;
            next_event=clock_ticks+period;
            // Keep the input silent through the preset recall fade.
            irq_input_level=0;

            if (!pass) {
                assert(!llp_load(2,1) && !fx_live.slot[3] && sync_tails.ringing==bit);
            } else {
                assert(!llp_load(0,0) && fx_live.slot[3]==rev && !sync_tails.ringing);
                for (unsigned i=0; i<10; ++i) assert(fx_get(rev,i) == settings[i]);
            }
            assert(!wet.owner && !pending);
            no_events=1;
        }
    }
    no_events=0;
    next_event=clock_ticks+period;
    // Time the CPU0 slice with the worker idle.
    // Wall time on the host includes scheduling noise; it is not AC791N timing.
    for (unsigned frames=8; frames<=16; frames*=2) {
        assert(!set_latency(frames==8 ? DMA48_8 : DMA48_16,80));
        no_events=1;
        for (unsigned mode=0; mode<3; ++mode) {
            fx_put(rev->image,rev->value,0,mode);
            int32_t source[32], mix[32];
            uint64_t peak=0;
            for (unsigned t=0; t<4096; ++t) {
                for (unsigned i=0; i<2*frames; ++i)
                    source[i]=((int)((i+5*t)%37)-18)*30000;
                uint64_t start=elapsed_ns();
                m3_transfer(&unity,source,mix,2*frames);
                uint64_t elapsed=elapsed_ns()-start;
                if (elapsed>peak) peak=elapsed;
                run_job();
            }
            printf("host CPU0 slice wall peak, DMA%u mode %u: %llu ns\n",
                   frames,mode,(unsigned long long)peak);
        }
        no_events=0;
        next_event=clock_ticks+period;
    }
    // TAILS off must cut immediately. The next activation is clean.
    assert(!set_latency(DMA48_8,80));
    fx_put(rev->image,rev->value,9,0);
    assert(!fx_toggle(3) && !(sync_tails.ringing&bit));
    assert(!fx_toggle(3));
    no_events=1;
    memset(in,0,sizeof in);
    // The host de-click ramp can still contain the last scene sample.
    // Probe the effect directly from the first silent slice after reset.
    for (unsigned i=0;i<1200;++i) {
        memset(out,0,sizeof out);
        fx_process(rev,out,8);
        assert(!memcmp(in,out,sizeof in));
    }
    no_events=0;
    next_event=clock_ticks+period;
    fx_put(rev->image,rev->value,9,1);
    unsigned n = read_file(paths[2],fx_transfer,sizeof fx_transfer);
    assert(!fx_install(fx_transfer,n,0,0));
    amp_size = read_file(paths[3],amp_file,sizeof amp_file);
    assert(!fx_install(amp_file,amp_size,1,0) && fx_live.slot[1]->process == ritmik_process);
    fx_put(amp_file,fx_live.slot[1]->value,0,3);
    static uint8_t ir[LIR_MAX], cab[16000];
    n = read_file(paths[5],ir,sizeof ir);
    assert(!persist_ir(ir,n,11));
    n = read_file(paths[4],cab,sizeof cab);
    schwarzloch_software_cab(cab,n);
    assert(!fx_install(cab,n,2,0));
    fx_put(cab,fx_live.slot[2]->value,3,1);
    split_service();
    assert(spl.long_on && fx_live.enabled == 15);
    // Let CPU1 complete DSP during the real ALNK startup callbacks too.
    run_worker_between_irqs=1;
    unsigned calls=calls8+calls16;
    for (unsigned dma_frames=8; dma_frames<=16; dma_frames*=2) {
        usb_dma_trial(dma_frames,44100,LOAD_IN|LOAD_OUT,0);
        usb_dma_trial(dma_frames,48000,LOAD_IN|LOAD_OUT,0);
        assert(spl.long_on && !spl.late_phases && calls8+calls16>calls);
        calls=calls8+calls16;
    }
    run_worker_between_irqs=0;
    puts("PASS SCHWARZLOCH: panel, Flash recall, sync spillover beyond 600 ms, hard cut and clean restart");
    puts("PASS KENTAUR + RITMIK LEAD + long CAB IR + SCHWARZLOCH at DMA8/16 with duplex USB");
    return 0;
}
