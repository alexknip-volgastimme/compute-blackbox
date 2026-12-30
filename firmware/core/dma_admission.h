// SPDX-License-Identifier: GPL-3.0-only
// Foreground transaction. Backups occupy free LLFX pool space only while the
// edit runs. RNG, delay lines and envelopes resume from real audio history.
static int split_probe_ir(unsigned slot,unsigned *generation);

static __attribute__((noinline,minsize)) unsigned measure_route(unsigned mode,unsigned limit,unsigned reserve,
                                                            int test_nam,int bind_ir)
{
    enum { TIMEOUT_US=500000 };
    unsigned invalid=invalid_banks(&stats[mode]), jobs=nam_lane.jobs;
    unsigned misses=wet.misses, nam_misses=nam_lane.misses, faults=stats[mode].faults;
#if FX_HARDWARE_FFT
    unsigned fft_failed=wet_fft_failed;
#endif
    dma_admission.limit=limit;
    dma_admission.reserve=reserve;
    dma_admission.excursions=0;
    dma_admission.frames=modes[mode].frames;
    dma_admission.blocks=dma_admission.peak=dma_admission.interval=0;
    dma_admission.result=PROBE_START;
    scene_arm=scene_left=0;
    // Foreground-only scratch. The mirrored suffix also covers wet slices
    // straddling a waveform boundary. No oscillator work in the timed IRQ.
    int32_t signal[2*(PROBE_SIGNAL_FRAMES+EFFECT_FRAMES)];
    for (unsigned i=0;i<PROBE_SIGNAL_FRAMES+EFFECT_FRAMES;++i) {
        unsigned t=i&(PROBE_SIGNAL_FRAMES-1);
        int a=(int)((t*3)&255)-128, b=(int)((t*7)&255)-128;
        int env=128-(t>>1);
        signal[2*i]=(2*a+b)*env*96;
        signal[2*i+1]=(2*a-b)*env*96;
    }
    admission_signal=test_nam ? NULL : signal;
    admission_frame=1;
    if (start_banks(mode,OPEN_TRIAL,&faults)) {
        if (test_nam) {
            // Validate both muted DMA banks before first enabling a new IR.
            // The entire warmup and sampled window include the full graph.
            fm1_irq_off();
            if (bind_ir) spl.bound=1;
            admission_signal=signal;
            admission_frame=1;
            fm1_irq_on();
        }
        uint32_t start=fm1_ticks();
        dma_admission.result=PROBE_TIMEOUT;
        while (fm1_ticks()-start<TIMEOUT_US*FM1_TICKS_PER_US) {
            if (faults!=stats[mode].faults || misses!=wet.misses || nam_misses!=nam_lane.misses) break;
            if (admission_frame<PROBE_WARM_FRAMES+PROBE_TEST_FRAMES+1) continue;
            dma_admission.result=PROBE_OVER_BUDGET;
            break;
        }
        fm1_irq_off();
        unsigned frames=admission_frame-1;
        if (frames>=PROBE_WARM_FRAMES)
            dma_admission.blocks=(frames-PROBE_WARM_FRAMES)/modes[mode].frames;
        // Freeze the exact measured window before the next edge.
        dma_admission.limit=0;
        fm1_irq_on();
        if (dma_admission.result==PROBE_OVER_BUDGET && dma_admission.interval && !dma_admission.excursions &&
            dma_admission.peak+reserve<=
            dma_admission.interval*limit/100)
            dma_admission.result=PROBE_ACCEPTED;
        stop_audio();
    }
    unsigned failed=worker_busy() && fm1_cpu1_wait();
#if FX_HARDWARE_FFT
    wet_fft_drain();
    failed |= wet_fft_failed!=fft_failed;
#endif
    admission_frame=0;
    admission_signal=NULL;
    dma_admission.faults=stats[mode].faults-faults;
    if (failed || (test_nam && !worker_online()) || wet.misses!=misses)
        dma_admission.result=PROBE_RESOURCES;
    else if (invalid_banks(&stats[mode])!=invalid) dma_admission.result=PROBE_START;
    else if (dma_admission.faults) dma_admission.result=PROBE_FAULT;
    else if (nam_lane.misses!=nam_misses) dma_admission.result=PROBE_OVER_BUDGET;
    else if (test_nam && nam_lane.jobs==jobs) dma_admission.result=PROBE_START;
#ifdef FX_PROFILE_FEED
    FX_PROFILE_FEED();
#endif
#if DMA_EVIDENCE
    if (dma_admission.result==PROBE_RESOURCES) return EV_WORKER_MISS;
    if (dma_admission.result==PROBE_START && test_nam && nam_lane.jobs==jobs &&
        invalid_banks(&stats[mode])==invalid) return EV_NO_JOB;
    if (dma_admission.result==PROBE_OVER_BUDGET) {
        if (nam_lane.misses!=nam_misses) return EV_NAM_MISS;
        if (!dma_admission.interval) return EV_NO_WINDOW;
    }
#endif
    return dma_admission.result;
}

enum { PROBE_COPY_BYTES=sizeof fx_instances+sizeof wet_banks };
_Static_assert(PROBE_COPY_BYTES<=MICRO_START,"recall backup overlaps micro cache");
static int recall_probing;

static unsigned __attribute__((noinline,minsize))
probe_with_storage(const FxSetup *next,const EffectRoute *route,DmaDecision *decision,
            GraphTiming *history,unsigned limit,FxInstance *cab,unsigned resident,int ascending,
            uint8_t *saved)
{
    unsigned mode, services=decision->key.services;
    int previous=active_mode;
    if (history->retry && fm1_ticks()-history->retry<1000000u*FM1_TICKS_PER_US) {
#if DMA_EVIDENCE
        decision->event.trial=EV_COOLDOWN;
#endif
        adaptive_notice("DMA trial: retry shortly");
        return FX_MODE;
    }
    history->retry=0;
    dma_admission.attempts++;
#if COMPUTE_PROBE
    probe_attempt=dma_admission.attempts;
    probe_real=(PhaseRow){0};
    memset(probe_phase+1,0,5*sizeof *probe_phase);
#endif
#if DMA_EVIDENCE
    decision->event.trial=PROBE_RESOURCES;
#endif
    memset(dma_admission.per_mode,0,sizeof dma_admission.per_mode);
    dma_admission.compatible=decision->probe_modes;
    dma_admission.frames=dma_admission.selected=0;
    dma_admission.estimate=decision->estimate;
    dma_admission.peak=dma_admission.interval=dma_admission.faults=dma_admission.blocks=0;
    dma_admission.result=PROBE_RESOURCES;
    FxInstance *nam=nam_requested(next);
    int test_nam=nam!=NULL;
    unsigned ir_slot=0, ir_generation=0;
    const char *blocked="DMA trial: NAM active";
    if ((nam || nam_lane.owner) && !test_nam) goto resources;
    blocked="DMA trial: CAB worker";
    if (spl.long_on || spl.running) goto resources;
    blocked="DMA trial: CAB IR unbound";
    if (cab) {
        ir_slot=fx_get(cab,split_desc(cab)[12]);
        if ((spl.bound && spl.ir_slot!=ir_slot) ||
            (!test_nam && (cab!=spl.owner || !spl.bound)))
            goto resources;
    }
    blocked="DMA trial: worker busy";

    uint32_t old=0, touched=sync_tail_plan(next);
    for (unsigned i=0;i<FX_SLOTS;++i) {
        if (fx_live.slot[i]) old|=1u<<(fx_live.slot[i]-fx_instances);
        if (next->enabled&(1u<<i)) touched|=1u<<(next->slot[i]-fx_instances);
    }
    old|=sync_tails.ringing;
    FxInstance *tail=wet_retained(next);
    if (tail) {
        old|=1u<<(tail-fx_instances);
        if (!wet_requested(next)) touched|=1u<<(tail-fx_instances);
    }
    EffectRoute previous_route=guitar_route;
    unsigned previous_services=adaptive_services;
    fm1_irq_off();
    if (services!=requested_services()) {
        fm1_irq_on();
        adaptive_notice("USB routing changed");
        return FX_MODE;
    }
    staged_graph=next;
    adaptive_busy=1; // reject new USB Audio alternates for the whole transaction
    fm1_irq_on();
    if (!drain_and_stop()) {
        dma_admission.result=PROBE_START;
        goto resume;
    }
    if (services!=requested_services()) goto resume;
    if (worker_busy() && fm1_cpu1_wait()) goto resume;
#if FX_HARDWARE_FFT
    wet_fft_drain();
#endif

    // Existing histories are opaque. Preserve only touched instances and
    // elide their trailing zero bytes (notably newly loaded bypassed LLFX).
    unsigned lengths[FX_BANKS],bytes=0;
    for (uint32_t mask=old&touched;mask;mask&=mask-1) {
        unsigned i=__builtin_ctz(mask);
        FxInstance *inst=fx_instances+i;
        unsigned n=fx_state_bytes(inst->image);
        unsigned skip=0;
#if FX_HARDWARE_FFT
        skip=wet_fft_reserved_prefix(inst->state);
#endif
        while (n>skip && !inst->state[n-1]) --n;
        lengths[i]=n;
        bytes+=n;
    }
    uint8_t *backup=bytes ? fx_find_room(next,bytes,1,1) : NULL;
    if (bytes && !backup) backup=fx_find_room(next,bytes,0,1);
    if (bytes && !backup) {
        dma_admission.result=PROBE_NO_SCRATCH;
        goto resume;
    }
    if (cab && !split_probe_ir(ir_slot,&ir_generation)) {
        blocked="DMA trial: CAB IR unavailable";
        goto resume;
    }
    memcpy(saved,fx_instances,sizeof fx_instances);
    __typeof__(nam_lane) saved_nam=nam_lane;
    __typeof__(sync_tails) saved_tails=sync_tails;
    int32_t alignment[16];
    if (route->align8) memcpy(alignment,route->align8,sizeof alignment);
    unsigned saved_quiet[FX_BANKS];
    memcpy(saved_quiet,sync_quiet,sizeof saved_quiet);
    SplitLane saved_split=spl;
    __typeof__(wet) saved_wet=wet;
    uint8_t *saved_wet_banks=saved+sizeof fx_instances;
    int test_wet=wet.owner || wet_requested(next);
    if (test_wet) memcpy(saved_wet_banks,wet_banks,sizeof wet_banks);
    SmartGate saved_gate=gate;
    __typeof__(attack_detector) saved_attack=attack_detector;
    __typeof__(auto_tap) saved_tap=auto_tap;
    uint32_t saved_frame=clock_frame, saved_phase=clock_phase;
    int saved_scene_arm=scene_arm, saved_scene_left=scene_left, saved_quiet_frames=llp_quiet_frames;
    int32_t saved_scene_last[2], saved_scene_delta[2], saved_tuner_last[2];
    memcpy(saved_scene_last,scene_last,sizeof saved_scene_last);
    memcpy(saved_scene_delta,scene_delta,sizeof saved_scene_delta);
    memcpy(saved_tuner_last,tuner_output_last,sizeof saved_tuner_last);
    unsigned saved_onset=input_onset, saved_level=tuner_level;
    uint8_t *buffer=backup;
    for (uint32_t mask=old&touched;mask;mask&=mask-1) {
        FxInstance *inst=fx_instances+__builtin_ctz(mask);
        unsigned size=lengths[__builtin_ctz(mask)];
        unsigned skip=0;
#if FX_HARDWARE_FFT
        skip=wet_fft_reserved_prefix(inst->state);
#endif
        if (size>skip) memcpy(buffer+skip,inst->state+skip,size-skip);
        if (size) buffer+=size;
    }

    unsigned passed=0;
    unsigned last=sizeof latency_modes/sizeof *latency_modes-1;
    ascending |= test_nam;
    unsigned j=ascending ? 1 : last;
    int probing=1;
    int confirm=previous<0 && ascending && !test_nam && !test_wet && !cab && limit==100;
    // Restore after stopping ALNK. The trial signal never enters a real DSP
    // history, including on success. A fresh instance starts at zero as usual.
restore:
    if (route->align8) memcpy(route->align8,alignment,sizeof alignment);
    memcpy(fx_instances,saved,sizeof fx_instances);
    nam_lane=saved_nam;
    sync_tails=saved_tails;
    spl=saved_split;
    wet=saved_wet;
    if (test_wet) memcpy(wet_banks,saved_wet_banks,sizeof wet_banks);
    memcpy(sync_quiet,saved_quiet,sizeof saved_quiet);
    gate=saved_gate;
    attack_detector=saved_attack;
    auto_tap=saved_tap;
    clock_frame=saved_frame; clock_phase=saved_phase;
    scene_arm=saved_scene_arm; scene_left=saved_scene_left;
    llp_quiet_frames=saved_quiet_frames;
    memcpy(scene_last,saved_scene_last,sizeof saved_scene_last);
    memcpy(scene_delta,saved_scene_delta,sizeof saved_scene_delta);
    memcpy(tuner_output_last,saved_tuner_last,sizeof saved_tuner_last);
    input_onset=saved_onset; tuner_level=saved_level;
    buffer=backup;
    for (uint32_t mask=touched;mask;mask&=mask-1) {
        unsigned i=__builtin_ctz(mask);
        FxInstance *inst=fx_instances+i;
        unsigned size=fx_state_bytes(inst->image);
        if (!size) continue;
        unsigned n=(old&(1u<<i)) ? lengths[i] : 0;
        unsigned skip=0;
#if FX_HARDWARE_FFT
        skip=wet_fft_reserved_prefix(inst->state);
#endif
        if (n>skip) memcpy(inst->state+skip,buffer+skip,n-skip);
        if (n) buffer+=n;
        if (skip>n) n=skip;
        memset(inst->state+n,0,size-n);
    }
    if (probing) {
        // NAM and edits extending a trial below the live period can
        // stop at the first full pass. Still validate the real banks.
        while (j && j<=last && !(decision->probe_modes&(1u<<latency_modes[j])))
            j=ascending ? j+1 : j-1;
        if (j && j<=last) {
#if DMA_EVIDENCE
            DmaCandidate *ev=decision->event.row+j-1;
#endif
            mode=latency_modes[j];
            j=ascending ? j+1 : j-1;
            fm1_irq_off();
            sync_prepare(next);
            guitar_route=*route;
            fx_alignment(&guitar_route);
            adaptive_services=services;
            sync_tail_commit(next);
            wet_commit(next);
            if (test_nam) nam_detach();
            if (cab) {
                split_commit(cab,resident,1);
                spl.ir_slot=ir_slot;
                spl.ir_generation=ir_generation;
                spl.bound=!test_nam;
            }
            fm1_irq_on();
            unsigned reserve=decision->key.eq_reserved ? master_eq_budget(modes[mode].frames) : 0;
            // Only short unpinned MINIMAL trials use the short-block
            // allowance. FIXED keeps its existing separate warning limit.
            int short_trial=test_nam && (limit<100 || trial_size(mode));
            unsigned budget=short_trial ? SHORT_RUNNING_PERCENT : MINIMAL_DSP_LIMIT;
#if COMPUTE_HARDLAB
            unsigned begin=0;
            if (hl_state==HL_ARM || hl_state==HL_RUN) {
                hl_event(HL_TRY,modes[mode].frames,budget,0);
                begin=fm1_ticks();
            }
#endif
#if COMPUTE_PROBE
            unsigned before_trial=probe_phase[0].epoch;
#endif
            unsigned detail=measure_route(mode,budget,reserve,test_nam,cab!=NULL);
#if COMPUTE_PROBE
            PhaseRow *row=probe_phase+mode-DMA48_64+1;
            *row=probe_phase[0].epoch==before_trial ?
                (PhaseRow){.frames=modes[mode].frames,.gap=INT32_MIN} : probe_phase[0];
            row->result=dma_admission.result;
            row->peak=dma_admission.peak;
            row->window=dma_admission.interval;
#endif
#if COMPUTE_HARDLAB
            if (begin) {
                unsigned duration=fm1_ticks()-begin;
                for (unsigned j=1;j<=5;++j)
                    if (mode==latency_modes[j]) {
                        fm1_irq_off();
                        if (hl_state!=HL_DONE) hl.trial_ticks[j-1]=duration;
                        fm1_irq_on();
                    }
                hl_event(HL_RESULT,detail,duration,detail!=PROBE_ACCEPTED);
            }
#endif
#if DMA_EVIDENCE
            ev->reason=detail;
            ev->flags|=EV_TESTED|(dma_admission.interval ? EV_VALID : 0);
            ev->limit=budget;
            ev->peak=dma_admission.peak>65535 ? 65535 : dma_admission.peak;
            ev->window=dma_admission.interval;
            ev->faults=dma_admission.faults>255 ? 255 : dma_admission.faults;
#else
            (void)detail;
#endif
            unsigned bit=1u<<mode;
            dma_admission.per_mode[mode]=dma_admission.result;
            history->qualified &= ~bit;
            history->rechecked &= ~bit;
            if (dma_admission.result==PROBE_FAULT || dma_admission.result==PROBE_OVER_BUDGET)
                history->probe_failed|=bit;
            if (dma_admission.result==PROBE_ACCEPTED) {
                passed|=bit;
                if (ascending) probing=0;
                // A synthetic passage may be cheaper than the active graph.
                // Keep the worst complete observation and its own interval.
                worst_pair(&history->demand[mode],&history->window[mode],
                           dma_admission.peak+reserve,dma_admission.interval);
            } else if (dma_admission.result==PROBE_FAULT) history->faults|=bit;
            else if (dma_admission.result==PROBE_OVER_BUDGET) {
                history->budget|=bit;
                // One isolated excursion in an already muted synchronous
                // recall can get one full confirmation. Never retry a bank
                // fault, a worker, a live transition or a sustained excess.
                if (confirm && dma_admission.excursions==1 && dma_admission.interval) {
                    confirm=0;
                    --j;
#if DMA_EVIDENCE
                    dma_record(&decision->event,&decision->key,DMA_EDIT,parked_mode,
                               dma_frames(mode),-1,0,decision->probe_modes,PROBE_OVER_BUDGET,0,dma_source());
#endif
                }
            } else {
                // A failed worker/driver is not evidence about another size.
                j=passed=0;
            }
            goto restore;
        }
        probing=0;
    }
    if (passed && (!test_wet || worker_online())) {
        unsigned selected_index=1;
        for (;selected_index<sizeof latency_modes/sizeof *latency_modes;++selected_index) {
            mode=latency_modes[selected_index];
            if (passed&(1u<<mode)) break;
        }
        passed &= ~(1u<<mode);
        unsigned faults, invalid=invalid_banks(&stats[mode]);
        fm1_irq_off();
        sync_prepare(next);
        guitar_route=*route;
        fx_alignment(&guitar_route);
        adaptive_services=services;
        if (test_nam) nam_detach();
        if (cab) {
            split_commit(cab,resident,1);
            spl.ir_slot=ir_slot;
            spl.ir_generation=ir_generation;
            spl.bound=!test_nam;
        }
        // These commits are owned by commit_latency after successful startup.
        fm1_irq_on();
#if COMPUTE_PROBE
        unsigned before_real=probe_phase[0].epoch;
#endif
        int started=start_banks(mode,OPEN_TRIAL,&faults);
        fm1_irq_off();
#if COMPUTE_PROBE
        probe_real=probe_phase[0].epoch==before_real ?
            (PhaseRow){.frames=modes[mode].frames,.gap=INT32_MIN} : probe_phase[0];
        probe_real.result=PROBE_START;
        probe_real.peak=dma_meter.peak;
        probe_real.window=dma_meter.have_gap ? dma_meter.gap : ~0u;
#endif
        if (started && stats[mode].faults==faults &&
            (!test_nam || (worker_online() && !nam_lane.failed && nam_lane.jobs!=saved_nam.jobs))) {
            if (cab) spl.bound=1;
            unsigned demand=history->demand[mode];
            unsigned headroom=demand>=history->window[mode] ? 0 : 100-100*demand/history->window[mode];
            // A successful synthetic window alone cannot erase a veto.
            // Only the chosen size also passed real bank startup.
            unsigned bit=1u<<mode;
            history->probe_failed &= ~bit;
            history->faults &= ~bit;
            history->budget &= ~bit;
            if (demand>=history->window[mode]) history->rechecked|=bit;
            history->qualified|=bit|(passed & ~(history->faults|history->budget));
            decision->mode=mode;
            decision->headroom=headroom;
            decision->warning=demand>history->window[mode]*limit/100;
            decision->reason=decision->warning ? "DSP LIMIT exceeded" : "DMA trial passed";
#if COMPUTE_PROBE
            probe_real.result=PROBE_ACCEPTED;
#endif
            dma_admission.selected=modes[mode].frames;
            return FX_OK;
        }
        fm1_irq_on();
        if (started) stop_audio();
        int failed=worker_busy() && fm1_cpu1_wait();
#if FX_HARDWARE_FFT
        wet_fft_drain();
#endif
        dma_admission.faults=stats[mode].faults-faults;
        dma_admission.result=dma_admission.faults ? PROBE_FAULT : PROBE_START;
        dma_admission.per_mode[mode]=dma_admission.result;
        if (dma_admission.faults) {
            history->faults |= 1u<<mode;
            history->probe_failed |= 1u<<mode;
        }
        if (failed || invalid_banks(&stats[mode])!=invalid || (test_nam && !worker_online()) ||
            !dma_admission.faults) {
            passed=0;
            dma_admission.result=dma_admission.per_mode[mode]=PROBE_START;
        } else {
            if (ascending) probing=1;
        }
#if DMA_EVIDENCE
        DmaCandidate *bank=decision->event.row+selected_index-1;
        bank->flags|=EV_BANK;
        bank->reason=dma_admission.result;
        bank->faults=dma_admission.faults>255 ? 255 : dma_admission.faults;
#endif
        goto restore;
    }

resume:
#if DMA_EVIDENCE
    decision->event.trial=dma_admission.result;
#endif
    history->retry=fm1_ticks();
    history->retry_ram=dma_admission.result==PROBE_NO_SCRATCH;
    guitar_route=previous_route;
    fx_alignment(&guitar_route);
    adaptive_services=previous_services;
    staged_graph=NULL;
    int resumed=store_resume_audio(previous);
    adaptive_busy=0;
    adaptive_notice(!resumed ? audio_stop_reason : dma_admission.result==PROBE_NO_SCRATCH ?
        "DMA trial: no rollback RAM" : dma_admission.result==PROBE_FAULT ?
        "DMA trial fault" : dma_admission.result==PROBE_OVER_BUDGET ? "DMA trial over budget" :
        dma_admission.result==PROBE_TIMEOUT ? "DMA trial timeout" :
        dma_admission.result==PROBE_START ? "DMA trial start failed" : blocked);
    return FX_MODE;

resources:
    adaptive_notice(blocked);
    return FX_MODE;
}

static unsigned __attribute__((noinline,minsize))
probe_private(const FxSetup *next,const EffectRoute *route,DmaDecision *decision,
            GraphTiming *history,unsigned limit,FxInstance *cab,unsigned resident,int ascending)
{
    uint8_t saved[PROBE_COPY_BYTES];
    return probe_with_storage(next,route,decision,history,limit,cab,resident,ascending,saved);
}

static unsigned __attribute__((noinline,minsize))
probe_route(const FxSetup *next,const EffectRoute *route,DmaDecision *decision,
            GraphTiming *history,unsigned limit,FxInstance *cab,unsigned resident,int ascending)
{
    if (recall_probing)
        return probe_with_storage(next,route,decision,history,limit,cab,resident,ascending,fx_transfer);
    return probe_private(next,route,decision,history,limit,cab,resident,ascending);
}
