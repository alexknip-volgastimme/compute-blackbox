// SPDX-License-Identifier: GPL-3.0-only
static int test_pitch_chain(char **argv)
{
    const unsigned knob[]={0,1,25,49,50,51,75,100};
    const char *labels[]={"-24 ST","-23.52 ST","-12 ST","-0.48 ST","0 ST","+0.48 ST","+12 ST","+24 ST"};
    for (unsigned i=0;i<sizeof knob/sizeof knob[0];++i) {
        char text[12];
        panel_control_text(text,knob[i],LLFX_UNIT_PITCH_ST);
        assert(!strcmp(text,labels[i]));
    }
    unsigned k = read_file(argv[1], fx_transfer, sizeof fx_transfer);
    amp_size = read_file(argv[2], amp_file, sizeof amp_file);
    cab_bytes = read_file(argv[3], cab_image, sizeof cab_image);
    pitch_bytes = read_file(argv[4], pitch_image, sizeof pitch_image);
    assert(!set_latency(DMA48_8, 80));
    assert(!fx_install(fx_transfer, k, 0, 0));
    assert(!fx_install(amp_file, amp_size, 1, 0));
    assert(!editor_action(ED_PARAM, (uint8_t[]){1,0,3,0}, 4));
    assert(!fx_install(cab_image, cab_bytes, 2, 0));
    assert(fx_live.slot[2]->process == cab_open_process);

    FxSetup next = fx_live;
    probe_on = 1;
    assert(!fx_stage(&next, pitch_image, pitch_bytes, 3, 0));
    FxInstance *pitch = next.slot[3];
    // ABI 1.4 POLYPITCH takes the generic cold windows, then reuses
    // only their cost while allocating fresh DSP state for a live edit.
    assert(pitch->process == timed_pitch && !pitch->hint_hit && probe_frames == 2*8192);
    assert(fx_signed_control(pitch,0) && fx_get(pitch,0)==24);
    assert(fx_control(pitch_image,0).max==48);
    assert(pitch->ticks16 >= 600 && pitch->ticks8 >= 600);
    assert(!pitch->window_ticks[2]);
    for (unsigned i = 0; i < fx_state_bytes(pitch_image); ++i) assert(!pitch->state[i]);
    assert(!fx_stage(&next, pitch_image, pitch_bytes, 4, 0));
    FxInstance *second = next.slot[4];
    assert(second->hint_hit && probe_frames == 2*8192);
    assert(second->ticks8 == pitch->ticks8 && second->ticks16 == pitch->ticks16);
    assert(second->state != pitch->state && second->process == timed_pitch);
    for (unsigned i = 0; i < fx_state_bytes(pitch_image); ++i) assert(!second->state[i]);
    next.slot[4] = 0;
    next.enabled &= ~(1u << 4);
    probe_on = 0;
    assert(!fx_publish(&next));
    assert(shortcut_slot(0)==0 && shortcut_slot(3)==FX_SLOTS);
    assert(!fx_toggle(0));
    panel_lights(100);
    // Active-low group LED: POLYPITCH still lights the shared button
    // on HOME. Browsing the bypassed KENTAUR shows just that instance.
    assert(fx_live.enabled==14 && !(leds_byte&2) && (leds_byte&16));
    panel_home(); panel_shortcut(0);
    assert(page==FX_VIEW && fx_selected==0);
    panel_lights(150);
    assert(leds_byte&2);
    shortcut_tap(0);
    assert(page==FX_VIEW && fx_selected==3);
    shortcut_hold(0,shortcut_slot(0));
    panel_lights(200);
    assert(leds_byte&2);
    shortcut_hold(0,shortcut_slot(0));
    assert(!fx_toggle(0));
    panel_home();
    for (unsigned j = 1; j <= 5; ++j) {
        assert(!set_latency(latency_modes[j], 80));
        unsigned before = dma.stats->transfers, faults = dma.stats->faults;
        for (unsigned shift = 0; shift <= 48; shift += 2) {
            assert(!editor_action(ED_PARAM, (uint8_t[]){3,0,shift,0}, 4));
            assert(!editor_action(ED_PARAM, (uint8_t[]){3,2,100-shift*100/48,0}, 4));
            run_periods(64);
            adaptive_service();
        }
        if (!running || dma.stats->transfers <= before || dma.stats->faults != faults)
            fprintf(stderr, "DMA%u running=%u transfers=%u/%u faults=%u/%u expired=%u reclaimed=%u active=%u\n",
                    dma.mode->frames, running, before, dma.stats->transfers, faults, dma.stats->faults,
                    dma.stats->expired, dma.stats->reclaimed, dma.stats->active_reject);
        assert(running && dma.stats->transfers > before && dma.stats->faults == faults);
    }
    harmony_bytes=read_file(argv[5],harmony_image,sizeof harmony_image);
    assert(!set_latency(DMA48_8,80));
    // POLYHARM still uses the dedicated sliding-window profile and cache.
    harmony_probe=1;
    assert(!fx_install(harmony_image,harmony_bytes,3,0));
    FxInstance *h=fx_live.slot[3];
    assert(h->process==timed_harmony && shortcut_slot(3)==FX_SLOTS);
    assert(harmony_probe==1+2*12288 && h->ticks16>=600 && h->ticks8>=600);
    assert(h->window_ticks[2]>=h->ticks16 && h->window_ticks[2]<8*h->ticks16);
    next=fx_live;
    assert(!fx_stage(&next,harmony_image,harmony_bytes,4,0) && harmony_probe==1+2*12288);
    harmony_probe=0;
    assert(!strcmp(fx_choice(h->image,0,fx_get(h,0)),"+5TH"));
    assert(!strcmp(fx_choice(h->image,4,22),"+2OCT"));
    assert(!strcmp(fx_choice(h->image,2,8),"LOCRIAN"));
    assert(!strcmp(fx_choice(h->image,3,10),"A#"));
    for (unsigned i=0;i<2;++i) {
        assert(!set_latency(i ? DMA48_16 : DMA48_8,80));
        assert(!editor_action(ED_PARAM,(uint8_t[]){3,2,1,0},4));
        assert(!editor_action(ED_PARAM,(uint8_t[]){3,4,22,0},4));
        assert(!editor_action(ED_PARAM,(uint8_t[]){3,6,i,0},4));
        unsigned before=dma.stats->faults;
        for (unsigned block=0;block<16;++block) {
            run_periods(64);
            adaptive_service();
        }
        assert(running && dma.stats->faults==before);
    }
    puts("PASS POLYHARM install, pedal controls, dual-voice AMP/CAB chain at DMA8/16");
    assert(!fx_install(pitch_image,pitch_bytes,3,0));
    assert(!set_latency(-1, 80));
    mode_is(8);
    // Exhaust all isolated estimates, then inject repeated full-route pressure.
    // Each larger size must actually pass startup. At DMA128 keep the epoch.
    fx_live.slot[0]->ticks8 = fx_live.slot[0]->ticks16 = 500 * FM1_TICKS_PER_US;
    for (unsigned j = 1; j <= 5; ++j) {
        mode_is(8u << (j-1));
        dma_meter.block_window = dma_meter.previous_service = period;
        for (unsigned i = 0; i < 3; ++i) adaptive_observe(period, 1, 0);
        assert(adaptive_pending);
        adaptive_service();
    }
    mode_is(128);
    unsigned before = dma.stats->transfers, starts = opens;
    assert(running && adaptive_warning && !adaptive_pending);
    assert(!strcmp(adaptive_reason,"No larger DMA"));
    assert(!editor_action(ED_PARAM, (uint8_t[]){3,0,24,0}, 4));
    run_periods(40);
    adaptive_service();
    assert(dma.stats->transfers > before && running && starts == opens && !audio_stop_reason);
    puts("PASS live SHIFT/GLIDE, warmed peaks and sliding windows, MINIMAL pressure through DMA128");
    return 0;
}
