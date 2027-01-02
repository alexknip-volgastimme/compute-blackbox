// SPDX-License-Identifier: GPL-3.0-only
// Register model. Drive the real planner, IRQ observer and publication path.
// Times are paired TIMER4 inputs, never host CPU measurements.
static int test_dma_walk(const char *file)
{
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    const unsigned slot[]={0,1,2,4,5,7,8};
    for (unsigned i=0;i<7;++i) assert(!fx_install(fx_transfer,n,slot[i],0));
    assert(!set_latency(-1,80));
    // Each Gray vertex has seven outgoing edges. Reverse the edit to
    // revisit it with different history. The actual register model
    // publishes the sparse route and clocks IRQs between edits.
    unsigned seen[128]={0};
    for (unsigned step=0;step<128;++step) {
        unsigned v=127^(step^(step>>1)),mask=0;
        for (unsigned j=0;j<7;++j) if (v&(1u<<j)) mask|=1u<<slot[j];
        if (step) assert(!fx_toggle(slot[__builtin_ctz(step)]));
        assert(fx_live.enabled==mask && running);
        for (unsigned j=0;j<7;++j) {
            unsigned bit=1u<<slot[j];
            run_periods(j%2 ? 40 : 3);
            assert(!fx_toggle(slot[j]) && fx_live.enabled==(mask^bit) && running);
            assert(guitar_route.count==(unsigned)__builtin_popcount(mask^bit));
            run_periods(j%2 ? 3 : 40);
            assert(!fx_toggle(slot[j]) && fx_live.enabled==mask && running);
            seen[v]|=1u<<j;
        }
    }
    for (unsigned i=0;i<128;++i) assert(seen[i]==127);
    puts("PASS 128 sparse graphs and all 896 directed bypass edges");
    return 0;
}

static int test_resident_scenes(const char *file)
{
    // Same switch patterns as the eight-slot hardware case. These are
    // inexpensive register-model instances, not measurements of those LLFX.
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    for (unsigned i=0;i<8;i++) assert(!fx_install(fx_transfer,n,i,0));
    assert(!set_latency(-1,80));
    llp_active=LLP_TEMP;
    unsigned masks[]={0x9a,0xdb,0xdc,0xfc};
    FxSetup first=fx_live;
    first.enabled=masks[0];
    assert(!fx_publish_route(&first,DMA_HOLD));
    llp_edit.scene=0;
    for (unsigned i=0;i<4;i++) llp_edit.enabled[i]=masks[i];
    run_periods(48);
    unsigned trials=dma_admission.attempts,opened=opens;
    for (unsigned i=0;i<4;i++) for (unsigned j=0;j<4;j++) if (i!=j) {
        assert(!llp_scene(i) && fx_live.enabled==masks[i]);
        run_periods(48);
        assert(!llp_scene(j) && fx_live.enabled==masks[j]);
        assert(!memcmp(first.slot,fx_live.slot,sizeof first.slot));
        assert(opens==opened && trials==dma_admission.attempts && running);
        mode_is(8);
    }
    puts("PASS 12 directed resident transitions without DMA restart, trial or eviction");
    return 0;
}

static int test_dma_scene(const char *file)
{
    assert(!cold_short_margin(15,3334,3994));
    assert(cold_short_margin(15,3306,3994));
    assert(cold_short_margin(3,3334,3994));
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    // Replay the sparse 53 -> 309 edit with independent synchronous slots.
    // Use the physical clock's paired observations, not the fixture's CPU cost.
    gate.enabled=1;
    for (unsigned bits=309;bits;bits&=bits-1)
        assert(!fx_install(fx_transfer,n,__builtin_ctz(bits),0));
    assert(!set_latency(DMA48_32,80));
    fixed_mode=-1;
    llp_active=LLP_TEMP;
    llp_edit.scene=0;
    llp_edit.enabled[1]=53;
    run_periods(48);
    GraphTiming *r=observing;
    const unsigned b32=1u<<DMA48_32,b64=1u<<DMA48_64;
    FxSetup target=fx_live;
    assert(target.enabled==309 && r->key.services==LOAD_GATE);
    for (unsigned bits=309;bits;bits&=bits-1) {
        unsigned i=__builtin_ctz(bits);
        FxInstance *s=target.slot[i];
        s->budget_frames=0;
        s->ticks8=i==8 ? 3492 : 100;
        s->ticks16=i==8 ? 7301 : 100;
        s->window_ticks[1]=i==8 ? 26804 : 1000;
        s->window_ticks[2]=i==8 ? 57608 : 1000;
    }
    GraphTiming history={.key=r->key,.used=1,.qualified=b32,.last_good=b32};
    history.clean[DMA48_32]=history.paired[DMA48_32]=SHORT_PROVEN_BLOCKS;
    history.demand[DMA48_32]=15911;
    history.window[DMA48_32]=15975;
    for (unsigned direct=0;direct<2;++direct) {
        if (direct) {
            assert(!set_latency(DMA48_32,80));
            fixed_mode=-1;
        }
        *r=history;
        unsigned trials=dma_admission.attempts, opened=opens;
        for (unsigned step=0;step<3;++step) {
            assert(!(direct ? fx_toggle(8) : llp_scene(1)) && fx_live.enabled==53);
            run_periods(48);
            worst_pair(r->demand+DMA48_32,r->window+DMA48_32,12537+34*step,15973);
            assert(plan_graph_for(&target,LOAD_GATE,-1,80,32,DMA_HOLD).mode==DMA48_32);
            assert(plan_graph_for(&target,LOAD_GATE,-1,80,32,DMA_TOGGLE).mode==DMA48_32);
            assert(plan_graph_for(&target,LOAD_GATE,-1,80,32,DMA_USER_ENABLE).mode==DMA48_32);
            assert(!(direct ? fx_toggle(8) : llp_scene(0)) && fx_live.enabled==309);
            run_periods(48);
            assert(observing==r && running && r->demand[DMA48_32]==15911);
            assert(dma_admission.attempts==trials && opens==opened);
            mode_is(32);
        }
        assert(!(direct ? fx_toggle(8) : llp_scene(1)));
        run_periods(48);
        // Replanning below the current edit floor must keep the original
        // MIDI retry guard even when the target is otherwise a live return.
        GraphTiming before_cc=*r;
        r->faults=0xf8;
        r->retry=fm1_ticks()-TOPOLOGY_SETTLE_TICKS;
        assert(fx_publish_route(&target,DMA_TOGGLE)==FX_MODE && fx_live.enabled==53);
        assert(dma_admission.attempts==trials && opens==opened);
        *r=before_cc;
        // Quarantine an actual missed re-entry even with a clean history.
        r->entry_late=b32;
        r->qualified|=b64;
        r->window[DMA48_64]=31949;
        r->demand[DMA48_64]=28167;
        assert(!(direct ? fx_toggle(8) : llp_scene(0)) && fx_live.enabled==309);
        mode_is(64);
        assert(dma_recovery.pending && dma_admission.attempts==trials);
    }
    puts("PASS 53->309 scene and toggle, 15911/15975 retained, 3 returns each, late entry uses 64");

    assert(!fx_toggle(8) && !set_latency(DMA48_32,80));
    fixed_mode=-1;
    run_periods(48);
    *r=history;
    --r->paired[DMA48_32];
    unsigned trials=dma_admission.attempts;
    assert(!fx_toggle(8) && dma_admission.attempts==trials+1);
    assert(dma_admission.warm==PROBE_SIGNAL_FRAMES && (r->provisional&b32));
    assert(r->demand[DMA48_32]==15911 && !(r->qualified&b32));
    run_periods(48);
    assert((r->qualified&b32) && !(r->provisional&b32));
    assert(!fx_toggle(8));
    run_periods(48);
    *r=history;
    --r->paired[DMA48_32];
    r->faults=b64;
    assert(!fx_toggle(8) && dma_admission.attempts==trials+2);
    assert(dma_admission.warm==PROBE_WARM_FRAMES && (r->faults&b64));
    puts("PASS incomplete return needs live confirmation, missing fallback keeps full trial");

    // Measured DMA16 return with one resident slot off. Preserve the
    // original peak, require one larger epoch, and allow later recovery.
    assert(!set_latency(DMA48_16,80));
    fixed_mode=-1;
    run_periods(48);
    GraphTiming *hot=observing;
    assert(!fx_toggle(5));
    run_periods(48);
    unsigned b16=1u<<DMA48_16;
    hot->last_good=b16;
    hot->budget=hot->faults=hot->probe_failed=hot->entry_late=hot->provisional=hot->retry=0;
    hot->clean[DMA48_16]=hot->paired[DMA48_16]=SHORT_PROVEN_BLOCKS;
    hot->window[DMA48_16]=7987;
    hot->demand[DMA48_16]=7573;
    hot->demand[DMA48_32]=hot->window[DMA48_32]=0;
    unsigned calls=dma_admission.attempts;
    assert(!fx_toggle(5));
    mode_is(32);
    assert(hot->demand[DMA48_16]==7573 && dma_recovery.pending && calls==dma_admission.attempts);
    puts("PASS narrow 7573/7987 return uses guarded DMA32 without reprobe");
    run_periods(48);
    int mode=active_mode;
    assert(dma_clean_pressure(mode));
    ++stats[mode].faults;
    assert(!dma_clean_pressure(mode));
    --stats[mode].faults;
    hard_strike=1;
    assert(!dma_clean_pressure(mode));
    hard_strike=0;
    adaptive_pending=DMA_FAULT_PENDING|DMA_BUDGET_PENDING;
    assert(!dma_clean_pressure(mode));
    adaptive_pending=DMA_BUDGET_PENDING;
    assert(dma_clean_pressure(mode));
    dma_meter.gap=0;
    assert(!dma_clean_pressure(mode));
    dma_meter.gap=1;
    dma_meter.peak=modes[mode].period_ticks;
    assert(!dma_clean_pressure(mode));
    unsigned opened=opens;
    no_events=1;
    assert(park_audio(NULL,PARK_PRESSURE)==-2 && !running && active_mode<0 && opens==opened);
    puts("PASS pressure guard rejects fault, missed deadline, zero gap and drain timeout");
    return 0;
}

static int test_dma_return(const char *file)
{
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(!fx_install(fx_transfer,n,0,0) && !fx_install(fx_transfer,n,1,0));
    assert(!set_latency(DMA48_32,80));
    fixed_mode=-1;
    run_periods(48);
    GraphTiming *r=observing;
    unsigned bit=1u<<DMA48_32;
    assert(!fx_toggle(1));
    run_periods(48);
    FxSetup target=fx_live;
    target.enabled=3;
    // Two physical activations were admitted with just 414/415 ticks
    // left. Exercise the exact same check on an unrelated slot.
    GraphTiming short_target={0}, dry=*observing;
    short_target.window[DMA48_16]=7987;
    short_target.demand[DMA48_16]=7573;
    observing->window[DMA48_16]=7988;
    observing->paired[DMA48_16]=SHORT_PROVEN_BLOCKS;
    assert(entry_pressure(&target,&short_target,DMA48_16,0));
    short_target.demand[DMA48_16]=7987-23*FM1_TICKS_PER_US;
    assert(!entry_pressure(&target,&short_target,DMA48_16,0));
    *observing=dry;
    // 0.9.8c capture after joining the radio. A clean live record on
    // this key has no synthetic qualification. Its peak was on time.
    r->clean[DMA48_32]=r->paired[DMA48_32]=SHORT_PROVEN_BLOCKS;
    r->last_good=bit;
    r->qualified=r->budget=r->faults=r->probe_failed=r->provisional=0;
    r->demand[DMA48_32]=15802;
    r->window[DMA48_32]=15974;
    target.slot[1]->ticks16=11000;
    memset(target.slot[1]->window_ticks,0,sizeof target.slot[1]->window_ticks);
    target.slot[1]->budget_frames=0;
    assert(plan_graph_for(&target,0,-1,80,32,DMA_USER_ENABLE).mode==DMA48_32);
    r->faults=bit;
    assert(plan_graph_for(&target,0,-1,80,32,DMA_USER_ENABLE).mode!=DMA48_32);
    r->faults=0;
    r->demand[DMA48_32]=15974;
    assert(plan_graph_for(&target,0,-1,80,32,DMA_USER_ENABLE).mode!=DMA48_32);
    r->demand[DMA48_32]=15802;
    --r->paired[DMA48_32];
    assert(plan_graph_for(&target,0,-1,80,32,DMA_USER_ENABLE).mode!=DMA48_32);
    ++r->paired[DMA48_32];
    // The dry epoch recovered to 8. The 16-frame estimate is still
    // above cold budget and has no real evidence, unlike the 32.
    target.slot[1]->ticks8=6000;
    target.slot[1]->ticks16=6000;
    target.slot[0]->ticks16=300;
    assert(plan_graph_for(&target,0,-1,80,8,DMA_USER_ENABLE).mode==DMA48_32);
    target.slot[1]->ticks16=11000;
    unsigned trials=dma_admission.attempts,opened=opens;
    assert(!fx_toggle(1) && fx_live.enabled==3 && running);
    assert(observing==r && trials==dma_admission.attempts && opened==opens);
    mode_is(32);
    // A real re-entry fault is charged and remembered separately from a
    // budget veto. The next identical enable gets one guarded step.
    adaptive_observe(period+1,0,1);
    assert((r->entry_late&bit) && !(r->faults&bit));
    run_periods(48);
    assert(!fx_toggle(1));
    run_periods(48);
    assert(!fx_toggle(1));
    mode_is(64);
    assert(dma_recovery.pending && trials==dma_admission.attempts);
    assert(!set_latency(DMA48_32,80));
    fixed_mode=-1;
    run_periods(48);
    // Even before the first re-entry miss, a measured dry callback plus
    // a full second of slot costs can independently predict exhaustion.
    assert(!fx_toggle(1));
    run_periods(48);
    r->entry_late=0;
    r->last_good=bit;
    r->demand[DMA48_32]=15802;
    r->window[DMA48_32]=15974;
    observing->demand[DMA48_32]=11549;
    observing->window[DMA48_32]=15974;
    target.slot[1]->budget_key=fx_budget_key(target.slot[1]);
    target.slot[1]->budget_frames=48000;
    target.slot[1]->budget_peak=2300;
    target.slot[1]->budget_block=16;
    assert(!fx_toggle(1) && trials==dma_admission.attempts);
    mode_is(64);
    assert(dma_recovery.pending);
    // Warm full routes can meet their period even when separate maxima
    // would imply a speculative 64 -> 128 restart. A real late enable
    // must still promote the next one.
    run_periods(800);
    assert(observing==r && (r->warmed&(1u<<DMA48_64)));
    assert(!fx_toggle(1));
    run_periods(48);
    r->demand[DMA48_64]=31600;
    r->window[DMA48_64]=31949;
    observing->demand[DMA48_64]=23880;
    observing->window[DMA48_64]=31949;
    target.slot[1]->budget_peak=2300;
    r->warmed&=~(1u<<DMA48_64);
    assert(entry_pressure(&target,r,DMA48_64,0));
    r->warmed|=1u<<DMA48_64;
    assert(!entry_pressure(&target,r,DMA48_64,0));
    opened=opens;
    assert(!fx_toggle(1) && opened==opens);
    mode_is(64);
    adaptive_observe(period+1,0,1);
    assert(r->entry_late&(1u<<DMA48_64));
    run_periods(48);
    assert(!fx_toggle(1));
    run_periods(48);
    assert(!fx_toggle(1));
    mode_is(128);
    assert(!set_latency(DMA48_32,80));
    run_periods(48);
    r->last_good=bit;
    r->clean[DMA48_32]=SHORT_PROVEN_BLOCKS;
    // The short sizes have no admissible measurement. Restore the cold
    // cost from the original case after the one-slot pricing exercise.
    target.slot[1]->budget_frames=target.slot[1]->budget_peak=0;
    assert(!set_latency(-1,80) && trials==dma_admission.attempts);
    mode_is(32);
    run_periods(48);
    assert(park_preset_audio()==DMA48_32);
    FxSetup recall=fx_live;
    assert(!llp_publish(&recall));
    mode_is(32);
    assert(trials==dma_admission.attempts);
    // The parked source can be a different bypass combination. Loading
    // the same stored target must consult the TARGET record, not just
    // observing. No synthetic qualification followed the service change.
    run_periods(48);
    assert(!fx_toggle(1));
    run_periods(48);
    assert(observing!=r && park_preset_audio()==DMA48_32);
    r->qualified=0;
    r->demand[DMA48_32]=15695;
    r->window[DMA48_32]=15974;
    recall_probing=1;
    r->probe_failed=r->faults=bit;
    assert(plan_graph(&recall,0,-1,80).mode!=DMA48_32);
    r->probe_failed=r->faults=0;
    recall_probing=0;
    assert(!llp_publish(&recall) && running && observing==r);
    mode_is(32);
    assert(trials==dma_admission.attempts);
    // A recall parks DMA128 after bypass edits. The last fully played
    // target was on DMA32. There is no live floor once the old route is
    // parked, even when the target has no synthetic qualification.
    run_periods(48);
    assert(!fx_toggle(1) && !set_latency(DMA48_128,80));
    fixed_mode=-1;
    run_periods(48);
    assert(park_preset_audio()==DMA48_128);
    r->qualified=0;
    r->last_good=bit;
    r->demand[DMA48_32]=15486;
    r->window[DMA48_32]=15974;
    assert(!llp_publish(&recall) && running && observing==r);
    assert(dma_admission.attempts==trials);
    mode_is(32);
    // Warm a larger dry epoch. The edit floor must not leave the exact
    // smaller return stranded if the forecast cannot admit DMA128.
    run_periods(48);
    assert(!fx_toggle(1));
    assert(!set_latency(DMA48_128,80));
    fixed_mode=-1;
    run_periods(48);
    assert(!fx_toggle(1));
    assert(dma_admission.attempts==trials+1 && dma_admission.selected==32);
    assert(!dma_admission.per_mode[DMA48_128] && running);
    mode_is(32);
    // Independent structural edit. The measured route exceeds the cold
    // 90% forecast but fits the live margin. Require a full sample and
    // real bank startup, never provisional short acceptance.
    assert(!fx_toggle(1));
    assert(!set_latency(DMA48_128,80));
    fixed_mode=-1;
    run_periods(48);
    *r=(GraphTiming){.key=r->key,.used=1};
    simulated_ticks=3580;
    assert(!fx_publish_route(&target,DMA_TOPOLOGY));
    simulated_ticks=0;
    printf("Full measured structural edit %u/%u at %u frames\n",dma_admission.peak,
           dma_admission.interval,dma_admission.selected);
    assert(dma_admission.warm==PROBE_WARM_FRAMES && dma_admission.interval &&
           dma_admission.peak>dma_admission.interval*MINIMAL_DSP_LIMIT/100 &&
           dma_admission.peak<=dma_admission.interval*SHORT_RUNNING_PERCENT/100);
    assert(!observing->provisional && running && fx_live.enabled==3);
    // A fresh input trial observed 15299/15974 at the live period.
    // Avoid a second 378 ms muted pass, but don't treat the 34 measured
    // blocks as live qualification. A larger clean size is available.
    assert(!fx_toggle(1) && fx_live.enabled==1);
    assert(!set_latency(DMA48_32,80));
    fixed_mode=-1;
    run_periods(48);
    *r=(GraphTiming){.key=r->key,.used=1};
    input_sensitive=fx_live.slot[0]->state;
    irq_input_level=200000;
    assert(!fx_toggle(1) && fx_live.enabled==3 && running);
    assert(input_calls && dma_admission.selected==32 && dma_admission.interval);
    assert(dma_admission.peak>dma_admission.interval*MINIMAL_DSP_LIMIT/100 &&
           dma_admission.peak<=dma_admission.interval*SHORT_RUNNING_PERCENT/100);
    assert(dma_admission.warm==PROBE_SIGNAL_FRAMES && (r->provisional&bit) && !(r->qualified&bit));
    run_periods(48);
    assert(!(r->provisional&bit) && (r->qualified&bit));
    // First input window just outside the live margin. On hardware
    // repeating 32 and 64 cost two extra 378 ms muted passes. Try the
    // next available period, retaining a full retry if all others fail.
    for (input_pressure=1;input_pressure<=3;++input_pressure) {
        assert(!fx_toggle(1) && !set_latency(DMA48_32,80));
        fixed_mode=-1;
        run_periods(48);
        *r=(GraphTiming){.key=r->key,.used=1};
        assert(!fx_toggle(1) && running);
        if (input_pressure==1) {
            assert(dma_admission.selected==64 && dma_admission.warm==PROBE_SIGNAL_FRAMES);
            assert((r->provisional&(1u<<DMA48_64)) && (r->probe_failed&bit));
        } else if (input_pressure==3) {
            assert(dma_admission.selected==64 && dma_recovery.pending);
            assert((r->budget&bit) && !(r->probe_failed&bit));
        } else {
            assert(dma_admission.selected==32 && dma_admission.warm==PROBE_WARM_FRAMES);
            assert((r->qualified&bit) && !(r->probe_failed&bit));
        }
    }
    input_pressure=0;
    // When the adjacent period has faulted, keep the full measurement.
    assert(!fx_toggle(1) && !set_latency(DMA48_32,80));
    fixed_mode=-1;
    run_periods(48);
    *r=(GraphTiming){.key=r->key,.used=1,.faults=1u<<DMA48_64};
    assert(!fx_toggle(1) && running && dma_admission.selected==32);
    assert(dma_admission.warm==PROBE_WARM_FRAMES && !(r->provisional&bit));
    assert(r->faults&(1u<<DMA48_64));
    input_calls=0;
    input_sensitive=NULL;
    // A live synchronous addition failed on the artificial stimulus at
    // every size but ran at the current period on the instrument input.
    assert(!fx_toggle(1) && fx_live.enabled==1);
    assert(!set_latency(DMA48_128,80));
    fixed_mode=-1;
    run_periods(48);
    *r=(GraphTiming){.key=r->key,.used=1,.faults=0xf8,.probe_failed=0xf8};
    trials=dma_admission.attempts;
    input_sensitive=fx_live.slot[0]->state;
    irq_input_level=200000;
    assert(!fx_toggle(1) && fx_live.enabled==3 && running);
    assert(input_calls && dma_admission.attempts==trials+1);
    assert(dma_admission.selected==128 && dma_admission.warm==PROBE_WARM_FRAMES);
    assert((r->probe_failed & 0xf8)==(0xf8 & ~(1u<<DMA48_128)));
    assert(dma_admission.interval && dma_admission.peak>dma_admission.interval*90/100);
    run_periods(48);
    assert(!fx_toggle(1) && fx_live.enabled==1);
    run_periods(48);
    *r=(GraphTiming){.key=r->key,.used=1,.faults=0xf8,.probe_failed=0xf8};
    irq_input_level=300000;
    input_calls=0;
    assert(fx_toggle(1)==FX_MODE && input_calls && running && fx_live.enabled==1);
    assert(!dma_admission.selected && r->probe_failed==0xf8);
    // Recalling the same resident slots after a history eviction or a
    // failed sweep must include the incoming signal on a full recheck.
    irq_input_level=200000;
    run_periods(48);
    clock_ticks+=1100000u*FM1_TICKS_PER_US;
    next_event=clock_ticks+period;
    assert(park_preset_audio()==DMA48_128);
    input_calls=0;
    assert(!llp_publish(&recall) && running && input_calls && fx_live.enabled==3);
    assert(dma_admission.warm==PROBE_WARM_FRAMES && dma_admission.selected==32);
    assert((r->probe_failed&0xf8)==(0xf8 & ~bit));
    assert(!fx_toggle(1) && !set_latency(DMA48_128,80));
    fixed_mode=-1;
    *r=(GraphTiming){.key=r->key,.used=1,.faults=0xf8,.probe_failed=0xf8};
    // A real over-period pair must still get the full stress stimulus
    // even if the cost of the current input has fallen.
    irq_input_level=200000;
    run_periods(48);
    clock_ticks+=1100000u*FM1_TICKS_PER_US;
    next_event=clock_ticks+period;
    for (int i=DMA48_64;i<=DMA48_128;++i) {
        r->window[i]=modes[i].period_ticks;
        r->demand[i]=r->window[i]+1;
    }
    input_calls=0;
    assert(fx_toggle(1)==FX_MODE && input_calls && running && fx_live.enabled==1);
    assert(!dma_admission.selected && r->probe_failed==0xf8);
    input_sensitive=NULL;
    *r=(GraphTiming){.key=r->key,.used=1};
    assert(!set_latency(DMA48_32,80) && !fx_toggle(1));
    fixed_mode=-1;
    run_periods(48);
    puts("PASS muted input-dependent recheck, actual overload and rollback");
    // Finish a detached wet tail on the same boundary as a successful
    // worker return. Once released, fx_reserved permits reusing its image.
    // dma_min_worker must not read the previous port through that image.
    FxInstance *tail=fx_instances+2;
    *tail=*fx_live.slot[0];
    memset(&wet,0,sizeof wet);
    wet.owner=tail;
    wet.frames=128;
    wet.quiet=48u*fx_u16(tail->image+62)+2*wet.frames;
    wet.work=2;
    wet.inflight=1;
    wet_banks[2].instance=tail;
    wet_banks[2].done=1;
    assert(fx_reserved(&fx_live,2*FX_SLOTS+1)==tail);
    wet_boundary();
    assert(!wet.owner && !wet.inflight && !wet.playable);
    assert(!fx_reserved(&fx_live,2*FX_SLOTS) && !fx_reserved(&fx_live,2*FX_SLOTS+1));
    DmaMinimum idle={0};
    dma_min_worker(&idle);
    assert(!idle.frames && !idle.owner);
    puts("PASS retired wet bank released before image reuse and DMA minimum scan");
    puts("PASS exact on-time return, negative history, parked recall and temporary floor");
    // A parked MINIMAL recall while a detached synchronous tail rings.
    // Reproduce the 9490/8000 forecast, inside the speculative 120% band.
    // Two callbacks together exceed the actual period at every size.
    assert(!fx_toggle(0) && !fx_toggle(1) && !fx_live.enabled);
    int previous=park_preset_audio();
    assert(previous>=0);
    // Use the last bank to catch partial snapshots of the quiet counters.
    unsigned bank=FX_BANKS-1;
    fx_instances[bank]=*fx_live.slot[0];
    fx_live.slot[0]=fx_instances+bank;
    sync_quiet[bank].frames=37;
    sync_quiet[bank].level=(TailLevel){{8192,16384}};
    FxSetup incoming=fx_live;
    incoming.enabled=2;
    FxInstance *spill=incoming.slot[0], *lead=incoming.slot[1];
    unsigned ringing=1u<<(spill-fx_instances);
    sync_tails.ringing=ringing;
    spill->ticks8=lead->ticks8=3200;
    spill->ticks16=3900;
    lead->ticks16=3910;
    lead->budget_frames=0;
    memset(lead->window_ticks,0,sizeof lead->window_ticks);
    DmaDecision forecast=plan_graph(&incoming,0,-1,80);
    assert(forecast.mode==DMA48_16 && forecast.over_period);
    trials=dma_admission.attempts;
    simulated_ticks=4400;
    unsigned rejected=llp_publish(&incoming);
    simulated_ticks=0;
    assert(rejected==FX_MODE && dma_admission.attempts==trials+1);
    assert(!running && !fx_live.enabled && sync_tails.ringing==ringing);
    assert(sync_quiet[bank].frames==37 && sync_quiet[bank].level.q[0]==8192 &&
           sync_quiet[bank].level.q[1]==16384);
    assert(!dma_admission.selected && (dma_admission.result==PROBE_FAULT ||
           dma_admission.result==PROBE_OVER_BUDGET));
    // Let the same tail finish naturally on the original route. The
    // negative trial belongs only to the more expensive overlapping key.
    assert(store_resume_audio(previous) && running);
    run_periods(3);
    assert(!sync_tails.ringing);
    assert(park_preset_audio()>=0);
    assert(!llp_publish(&incoming) && running && fx_live.enabled==2);
    puts("PASS overloaded synchronous spill rejected before publication and recall after retirement");
    return 0;
}

// A parked preset with a pessimistic cold profile. Model callbacks use
// TIMER4 ticks, independently of the isolated LLFX forecasts.
static int test_dma_convergence(const char *file)
{
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(!fx_install(fx_transfer,n,0,0) && !fx_install(fx_transfer,n,1,0));
    assert(!set_latency(-1,80));
    assert(park_preset_audio()>=0);
    FxSetup incoming=fx_live;
    memset(timings,0,sizeof timings);
    observing=NULL;
    for (unsigned i=0;i<2;++i) {
        incoming.slot[i]->ticks8=2900;
        incoming.slot[i]->ticks16=2500;
        incoming.slot[i]->budget_frames=0;
    }
    assert(!llp_publish(&incoming));
    mode_is(16);
    unsigned attempts=dma_admission.attempts;
    simulated_ticks=2400;
    run_periods(48);
    simulated_ticks=0;
    adaptive_service();
    mode_is(16);
    GraphTiming *r=observing;
    unsigned b8=1u<<DMA48_8;
    printf("settle pending=%u pairs=%u peak=%u\n",dma_recovery.pending,
           r->paired[DMA48_16],dma_recovery.peak);
    fflush(stdout);
    assert(dma_recovery.pending && !r->window[DMA48_8] && dma_recovery.peak>4000);
    // An actual failure or too little headroom must outrank the estimate.
    r->probe_failed=r->budget=b8;
    assert(plan_graph_for(&fx_live,0,-1,80,0,DMA_RECOVER).mode!=DMA48_8);
    r->probe_failed=r->budget=0;
    unsigned peak=dma_recovery.peak;
    dma_recovery.peak=6700;
    assert(plan_graph_for(&fx_live,0,-1,80,0,DMA_RECOVER).mode!=DMA48_8);
    dma_recovery.peak=peak;
    // A previous 8-frame live window on this key exceeded the cold
    // margin but stayed within the clean running margin.
    r->demand[DMA48_8]=2640;
    r->window[DMA48_8]=2875;
    r->paired[DMA48_8]=r->clean[DMA48_8]=SHORT_PROVEN_BLOCKS;
    assert(plan_graph_for(&fx_live,0,-1,80,0,DMA_RECOVER).mode==DMA48_8);
    r->demand[DMA48_8]=3000;
    assert(plan_graph_for(&fx_live,0,-1,80,0,DMA_RECOVER).mode!=DMA48_8);
    r->demand[DMA48_8]=r->window[DMA48_8]=0;
    r->paired[DMA48_8]=r->clean[DMA48_8]=0;
    latency_override=LATENCY_SAFE;
    assert(plan_graph_for(&fx_live,0,-1,80,0,DMA_RECOVER).mode!=DMA48_8);
    latency_override=LATENCY_PRESET;
    r->retry=fm1_ticks(); // expired probe cooldown is not a permanent ban
    amp_state=AMP_READY;
    master.target=GAIN_ONE;
    adaptive_service();
    int32_t sound[32]={0}, quiet[32]={0};
    llp_quiet_frames=480;
    sound[30]=1024;
    llp_observe_audio(sound,quiet,32);
    assert(!llp_quiet_frames && dma_quiet_frames==16);
    llp_quiet_frames=-1;
    sound[30]=100000;
    llp_observe_audio(quiet,sound,32);
    assert(!dma_quiet_frames);
    clock_ticks+=TOPOLOGY_SETTLE_TICKS;
    next_event=clock_ticks+period;
    adaptive_service();
    mode_is(16);
    for (unsigned j=0;j<DMA_QUIET_FRAMES/16;++j) llp_observe_audio(quiet,quiet,32);
    assert(llp_quiet_frames==-1 && dma_quiet_frames>=DMA_QUIET_FRAMES);
    adaptive_service();
    mode_is(8);
    assert(!dma_recovery.pending && dma_admission.attempts==attempts);
    assert(!r->window[DMA48_8] && !(r->qualified&b8));
    simulated_ticks=1300;
    run_periods(48);
    simulated_ticks=0;
    assert(r->clean[DMA48_8]==SHORT_PROVEN_BLOCKS);
    assert(park_preset_audio()>=0 && !llp_publish(&incoming));
    mode_is(8);
    assert(!dma_recovery.pending && dma_admission.attempts==attempts);
    assert(park_preset_audio()>=0);
    memset(timings,0,sizeof timings);
    observing=NULL;
    for (unsigned i=0;i<2;++i) {
        // A forecast inside the trial band must take the same settled
        // path as one above it when a direct 16 is available.
        incoming.slot[i]->ticks8=1750;
        incoming.slot[i]->ticks16=2400;
        incoming.slot[i]->budget_frames=0;
    }
    assert(!llp_publish(&incoming));
    mode_is(16);
    assert(dma_recovery.pending && dma_admission.attempts==attempts);
    assert(park_preset_audio()>=0);
    memset(timings,0,sizeof timings);
    observing=NULL;
    // Match a measured cold forecast without encoding any slot identity.
    recall_probing=1;
    for (unsigned i=0;i<2;++i) {
        incoming.slot[i]->ticks8=2900;
        incoming.slot[i]->ticks16=2500;
    }
    DmaDecision cold=plan_graph(&incoming,0,-1,80);
    assert(cold.mode==DMA48_16);
    incoming.slot[0]->ticks16+=cold.headroom*80-40;
    cold=plan_graph(&incoming,0,-1,80);
    assert(cold.mode==DMA48_32 && cold.deferred);
    GraphTiming *history=timing_for(&cold.key);
    // Two live slices in one bank and an already parked DMA16. Leave
    // measured failures and the high-pressure 098h case on the proven 32.
    unsigned b32=1u<<DMA48_32, b16=1u<<DMA48_16;
    history->warmed=history->last_good=b32;
    history->paired[DMA48_32]=history->clean[DMA48_32]=SHORT_PROVEN_BLOCKS;
    history->window[DMA48_32]=15974;
    history->demand[DMA48_32]=14883;
    assert(parked_mode==DMA48_16 && plan_graph(&incoming,0,-1,80).mode==DMA48_16);
    assert(!history->window[DMA48_16] && !(history->qualified&b16));
    history->probe_failed=b16;
    assert(plan_graph(&incoming,0,-1,80).mode==DMA48_32);
    history->probe_failed=0;
    history->faults=b16;
    assert(plan_graph(&incoming,0,-1,80).mode==DMA48_32);
    history->faults=0;
    history->demand[DMA48_32]=15746;
    assert(plan_graph(&incoming,0,-1,80).mode==DMA48_32);
    *history=(GraphTiming){.key=cold.key,.used=1};
    history->window[DMA48_16]=8000;
    history->demand[DMA48_16]=6000;
    assert(plan_graph(&incoming,0,-1,80).mode==DMA48_16);
    memset(timings,0,sizeof timings);
    recall_probing=0;
    incoming.slot[0]->ticks8=incoming.slot[1]->ticks8=1750;
    // Without a direct 16, normal muted qualification remains binding.
    incoming.slot[0]->ticks16=incoming.slot[1]->ticks16=3500;
    assert(!llp_publish(&incoming));
    mode_is(8);
    assert(dma_admission.attempts==attempts+1 && dma_admission.selected==8);
    // A real short-block failure keeps the admitted 16 and its veto.
    assert(park_preset_audio()>=0);
    memset(timings,0,sizeof timings);
    observing=NULL;
    simulated_ticks=2100;
    assert(!llp_publish(&incoming));
    simulated_ticks=0;
    mode_is(16);
    assert((observing->probe_failed&b8) && !dma_recovery.pending);
    attempts=dma_admission.attempts;
    run_periods(48);
    clock_ticks+=TOPOLOGY_SETTLE_TICKS;
    next_event=clock_ticks+period;
    adaptive_service();
    mode_is(16);
    assert(dma_admission.attempts==attempts);
    // A pressure promotion from 16 produced a clean live 32 without
    // a synthetic qualification. Recalling it from 8 must not sweep
    // the rejected sizes again. A real fault still blocks the return.
    r=observing;
    r->budget=1u<<DMA48_16;
    r->probe_failed=r->faults=r->qualified=r->provisional=0;
    r->window[DMA48_8]=r->demand[DMA48_8]=0;
    r->clean[DMA48_8]=r->paired[DMA48_8]=0;
    for (unsigned i=0;i<2;++i) {
        incoming.slot[i]->ticks8=2750;
        incoming.slot[i]->ticks16=3950;
        incoming.slot[i]->budget_frames=0;
    }
    unsigned good=1u<<DMA48_32;
    assert(!commit_latency(&fx_live,&guitar_route,-1,80,DMA_PRESSURE));
    mode_is(32);
    assert(observing==r && !(r->qualified&good) && (r->provisional&good));
    run_periods(48);
    assert((r->qualified&good) && !(r->provisional&good));
    assert(park_preset_audio()>=0);
    parked_mode=DMA48_8;
    r->demand[DMA48_32]=14906;
    r->window[DMA48_32]=15974;
    recall_probing=1;
    assert(plan_graph(&incoming,0,-1,80).mode==DMA48_32);
    // 0.9.8g D46. A peak above 98% but inside the window led to
    // another full qualification, despite a second of clean playback.
    r->demand[DMA48_32]=15746;
    assert(plan_graph(&incoming,0,-1,80).mode!=DMA48_32);
    r->warmed=good;
    assert(plan_graph(&incoming,0,-1,80).mode==DMA48_32);
    GraphTiming prior=*r;
    r->budget=0;
    r->demand[DMA48_16]=r->window[DMA48_16]=0;
    incoming.slot[0]->ticks16=incoming.slot[1]->ticks16=2500;
    DmaDecision low=plan_graph(&incoming,0,-1,80);
    assert(low.mode==DMA48_16);
    incoming.slot[0]->ticks16+=low.headroom*80-40;
    assert(plan_graph(&incoming,0,-1,80).mode==DMA48_32);
    incoming.slot[0]->ticks16=incoming.slot[1]->ticks16=3950;
    *r=prior;
    r->probe_failed|=good;
    assert(plan_graph(&incoming,0,-1,80).mode!=DMA48_32);
    r->probe_failed&=~good;
    r->faults=good;
    assert(plan_graph(&incoming,0,-1,80).mode!=DMA48_32);
    r->faults=0;
    --r->clean[DMA48_32];
    assert(plan_graph(&incoming,0,-1,80).mode!=DMA48_32);
    recall_probing=0;
    // At 30 ms PA9 could be warm while the analog path is still gated.
    // Exercise the final guard with the host's 40-tick timer across wrap.
    assert(!master.gain && !master.remaining);
    amp_state=AMP_WARMING;
    iis_started_at=UINT32_MAX-25u*AMP_TICKS_MS;
    amp_enabled_at=iis_started_at+10u*AMP_TICKS_MS;
    clock_ticks=iis_started_at+44u*AMP_TICKS_MS-80;
    assert(!restore_output_time(clock_ticks,iis_started_at,75,AMP_TICKS_MS));
    assert(!master.remaining && amp_state==AMP_WARMING);
    assert(restore_output_time(clock_ticks,iis_started_at,75,AMP_TICKS_MS));
    assert(master.remaining==RAMP_FRAMES && amp_state==AMP_READY);
    puts("PASS parked trial, sustained note, quiet recovery, direct replay and short veto");
    return 0;
}

static void check_downshift_pauses(void)
{
    latency_override=LATENCY_PRESET;
    assert(!set_latency(DMA48_128,80));
    FxSetup empty={0};
    assert(!fx_publish(&empty));
    int32_t quiet[32]={0}, note[32]={0};
    note[31]=200000;
    for (unsigned safe=0;safe<=1;++safe) for (unsigned edit=0;edit<=1;++edit) {
        latency_override=LATENCY_PRESET;
        assert(!set_latency(DMA48_128,80));
        fixed_mode=-1;
        latency_override=safe ? LATENCY_SAFE : LATENCY_PRESET;
        for (unsigned j=5;j>1+safe;--j) {
            int before=latency_modes[j], after=latency_modes[j-1];
            assert(active_mode==before);
            amp_state=AMP_READY;
            master.target=GAIN_ONE;
            dma_recovery.pending=!edit;
            topology_check_pending=edit;
            dma_recovery.backoff=dma_recovery.retry_from=0;
            if (j==5) {
                // A new control key must not inherit the previous pause.
                GraphTiming *previous=observing;
                dma_quiet_frames=DMA_QUIET_FRAMES;
                auto_tap.mode^=AUTO_LISTEN;
                budget_changed=1;
                adaptive_service();
                assert(observing!=previous && dma_quiet_frames==0);
                assert(edit ? topology_check_pending : dma_recovery.pending);
            }
            *observing=(GraphTiming){.key=observing->key,.used=1};
            // Model a veto at each size below the next admissible one.
            for (unsigned k=1;k+1<j;++k) observing->budget|=1u<<latency_modes[k];
            observing->probe_failed=observing->budget;
            dma_recovery.peak=period/4;
            topology_edited_at=dma_recovery.since=fm1_ticks()-TOPOLOGY_SETTLE_TICKS;
            unsigned opened=opens;
            adaptive_service();
            assert(dma_quiet_frames==0 && active_mode==before);
            for (unsigned side=0;side<2;++side) {
                for (unsigned i=0;i<DMA_QUIET_FRAMES/16;++i) llp_observe_audio(quiet,quiet,32);
                llp_observe_audio(side ? quiet : note,side ? note : quiet,32);
                adaptive_service();
                // Also enter the last, IRQ-excluded check directly.
                assert(!commit_latency(&fx_live,&guitar_route,-1,dsp_limit,edit ? DMA_RECHECK : DMA_RECOVER));
                assert(!dma_quiet_frames && opens==opened);
                assert((edit ? topology_check_pending : dma_recovery.pending) && !dma_recovery.backoff);
            }
            // A gap before a synchronous or worker return is not a pause.
            dma_quiet_frames=DMA_QUIET_FRAMES;
            sync_tails.ringing=1;
            adaptive_service();
            sync_tails.ringing=0;
            assert(dma_quiet_frames<0 && opens==opened);
            wet.owner=fx_instances;
            wet.cut=wet.active=0;
            adaptive_service();
            wet.owner=NULL;
            assert(dma_quiet_frames<0 && opens==opened);
            adaptive_service();
            assert(dma_quiet_frames==0);
            if (before==DMA48_16 && !edit) {
                // Legacy measured 15–21k PCM24 at rest with a closed AUTO
                // gate, zero mix and an envelope floor near 9k.
                SmartGate old=gate;
                unsigned load=processed_load;
                int saved=llp_quiet_frames;
                int32_t raw[32]={18551}, gated[32];
                raw[31]=-21109;
                gate=(SmartGate){.enabled=1,.floor=9200.f};
                processed_load=LOAD_GATE;
                llp_quiet_frames=512;
                for (unsigned i=0;i<DMA_QUIET_FRAMES/16;++i) {
                    gate_process(&gate,raw,raw,gated,16);
                    llp_observe_audio(raw,gated,32);
                }
                assert(!gate.open && !llp_quiet_frames && dma_quiet_frames==DMA_QUIET_FRAMES);
                // A fresh attack inside the raw cap vetoes a restart
                // before the gate has risen or its mix has arrived.
                gate.floor=9200.f;
                raw[31]=-30000;
                gate_process(&gate,raw,raw,gated,16);
                llp_observe_audio(raw,quiet,32);
                assert(gate.open && gate.hold && gate.gain<.1f && !dma_quiet_frames);
                gate=(SmartGate){.enabled=1,.floor=9200.f};
                raw[31]=-32769;
                llp_observe_audio(raw,quiet,32);
                assert(!dma_quiet_frames);
                raw[31]=-21109;
                // A ringing mix vetoes a restart with the gate closed.
                llp_observe_audio(raw,note,32);
                assert(!dma_quiet_frames);
                gate.threshold=1;
                llp_observe_audio(raw,quiet,32);
                assert(!dma_quiet_frames);
                gate.threshold=0;
                gate.gain=.5f;
                llp_observe_audio(raw,quiet,32);
                assert(!dma_quiet_frames);
                gate.gain=0.f;
                processed_load=0;
                llp_observe_audio(raw,quiet,32);
                assert(!dma_quiet_frames);
                processed_load=LOAD_GATE;
                gate.gain=.1f;
                for (unsigned i=0;i<DMA_QUIET_FRAMES/16;++i) llp_observe_audio(raw,quiet,32);
                assert(!llp_quiet_frames && dma_quiet_frames==DMA_QUIET_FRAMES);
                processed_load=load;
                llp_quiet_frames=saved;
                gate=old;
            } else {
                for (unsigned i=0;i<DMA_QUIET_FRAMES/16-1;++i) llp_observe_audio(quiet,quiet,32);
                adaptive_service();
                assert(active_mode==before && opens==opened);
                llp_observe_audio(quiet,quiet,32);
            }
            adaptive_service();
            assert(active_mode==after && opens==opened+1 && dma_quiet_frames<0);
        }
        assert(active_mode==minimal_floor_mode());
    }
    puts("PASS MINIMAL and AUTO SAFE wait for input, output and tails before recovery and topology downshifts");
}

static void check_warm_timing_eviction(void)
{
    const unsigned capacity=sizeof timings/sizeof *timings;
    GraphKey warm={.enabled=3,.mhz=360}, browse={.enabled=1,.mhz=360};
    for (unsigned scenario=0;scenario<8;++scenario) {
        memset(timings,0,sizeof timings);
        observing=NULL;
        observing=timing_for(&browse);
        GraphTiming *r=timing_for(&warm);
        int mode=scenario==0 ? DMA48_16 : scenario==2 ? DMA48_8 : DMA48_32;
        unsigned bit=1u<<mode;
        r->last_good=r->warmed=bit;
        r->demand[mode]=modes[mode].period_ticks*95/100;
        r->window[mode]=modes[mode].period_ticks;
        r->paired[mode]=r->clean[mode]=SHORT_PROVEN_BLOCKS;
        if (scenario==1) r->budget=1u<<DMA48_16; // independent of the good 32
        if (scenario==3) r->warmed=0;
        if (scenario==4) r->budget=bit;
        if (scenario==5) r->faults=bit;
        if (scenario==6) r->probe_failed=bit;
        if (scenario==7) --r->clean[mode];
        GraphKey other=browse;
        for (unsigned n=1;n<=4*capacity;++n) {
            other.parameters=n;
            GraphTiming *fresh=timing_for(&other);
            assert(fresh!=observing && !fresh->warmed && !fresh->faults && !fresh->budget);
            if (n==capacity) assert(!!find_timing(&warm)==(scenario<2));
            if (n==29 && scenario<2) assert(find_timing(&warm)==r);
        }
        assert(!find_timing(&warm) && find_timing(&browse)==observing);
    }
    // A fully warmed table must still yield a new entry in one scan.
    for (unsigned i=0;i<capacity;++i) {
        GraphTiming *r=timings+i;
        if (r==observing) continue;
        r->last_good=r->warmed=1u<<DMA48_64;
        r->demand[DMA48_64]=30000;
        r->window[DMA48_64]=32000;
        r->clean[DMA48_64]=r->paired[DMA48_64]=SHORT_PROVEN_BLOCKS;
    }
    GraphTiming *fresh=timing_for(&warm);
    assert(fresh!=observing && !fresh->warmed && find_timing(&browse)==observing);
    for (unsigned i=0;i<capacity;++i) assert(timings[i].used<=2);
    puts("PASS warm DMA16/32 survives browsing, cold/vetoed entries rotate, all ages expire");
}

static int test_dma_reentry(const char *file)
{
    unsigned n=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(!fx_install(fx_transfer,n,0,0) && !fx_install(fx_transfer,n,1,0));
    assert(!set_latency(DMA48_32,80));
    fixed_mode=-1;
    GraphTiming *r=observing;
    unsigned b8=1u<<DMA48_8,b16=1u<<DMA48_16,b32=1u<<DMA48_32;
    r->qualified=b32;
    r->probe_failed=r->budget=b16;
    static const unsigned samples[][3]={
        {DMA48_32,14429,15974},{DMA48_64,28776,31949},{DMA48_128,58205,63897}
    };
    for (unsigned j=0;j<3;++j) {
        int mode=samples[j][0];
        // Replay each incoming epoch even when the previous one would hold.
        if (mode!=active_mode) {
            assert(!set_latency(mode,80));
            fixed_mode=-1;
        }
        run_periods(40);
        dma_meter.previous_service=samples[j][1];
        dma_meter.block_window=samples[j][2];
        for (int i=0;i<3;++i) adaptive_observe(samples[j][1],1,0);
        printf("DMA%u pressure=%u veto=%x misses=%u\n",modes[mode].frames,
               adaptive_pending,r->budget,runtime_deadline_misses);
        assert(!adaptive_pending && !(r->budget&(1u<<mode)) && !runtime_deadline_misses);
    }
    // On-time peaks during a 32-frame epoch. Mild load following
    // three near-deadlines must not cause another cold restart.
    assert(!set_latency(DMA48_32,80));
    run_periods(1600);
    assert(!(observing->warmed&b32)); // FIXED must never pin MINIMAL
    fixed_mode=-1;
    run_periods(1600);
    assert(observing->warmed&b32);
    GraphTiming saved_pressure=*observing;
    DmaMeter saved_meter=dma_meter;
    for (unsigned scenario=0;scenario<6;scenario++) {
        dma_meter=saved_meter;
        if (scenario==5) dma_meter.live_frames=34000;
        *observing=saved_pressure;
        strikes=clean_blocks=adaptive_pending=0;
        dma_meter.block_window=15974;
        dma_meter.previous_service=15746;
        for (int i=0;i<3;i++) adaptive_observe(15746,1,scenario==2 && i==0);
        if (scenario==5) {
            assert(!dma_meter.confirm && (adaptive_pending&DMA_BUDGET_PENDING));
            continue;
        }
        if (scenario==2) {
            assert(!dma_meter.confirm && (adaptive_pending&DMA_FAULT_PENDING));
            continue;
        }
        assert(!adaptive_pending && dma_meter.confirm==32);
        if (scenario==3) {
            adaptive_observe(16001,0,1);
            assert(!dma_meter.confirm && (adaptive_pending&DMA_FAULT_PENDING));
            continue;
        }
        dma_meter.previous_service=scenario==1 ? 15670 : scenario==4 ? 15970 : 14906;
        for (int i=0;i<32;i++) adaptive_observe(dma_meter.previous_service,1,0);
        assert(!dma_meter.confirm && !!adaptive_pending==(scenario==1));
        assert(!!(observing->budget&b32)==(scenario==1));
    }
    strikes=clean_blocks=adaptive_pending=0;
    dma_meter=saved_meter;
    *observing=saved_pressure;
    assert(!set_latency(DMA48_128,80));
    fixed_mode=-1;
    run_periods(40);
    // Seed the old pressure history independently of the observer fix.
    r->budget=0xf8 & ~b8;
    assert(!dma_recovery.pending);
    assert(!fx_toggle(1) && fx_live.enabled==1);
    mode_is(128);
    assert(dma_recovery.pending);
    run_periods(48);
    clock_ticks+=TOPOLOGY_SETTLE_TICKS;
    next_event=clock_ticks+period;
    adaptive_service();
    mode_is(8);
    run_periods(48);
    FxSetup target=fx_live;
    target.enabled=3;
    target.slot[0]->ticks8=200;
    observing->paired[DMA48_8]=dma_meter.consecutive=0; // no old callback bound
    target.slot[1]->ticks8=2940;
    DmaDecision provisional=plan_graph_for(&target,0,-1,80,8,DMA_USER_ENABLE);
    assert(provisional.estimate==4100 && provisional.over_period && (provisional.probe_modes&b32));
    target.slot[1]->ticks8=4398;
    DmaDecision d=plan_graph_for(&target,0,-1,80,8,DMA_USER_ENABLE);
    printf("partial veto estimate=%u candidates=%x\n",d.estimate,d.probe_modes);
    assert(d.mode<0 && d.estimate==5558 && (d.probe_modes&b32));
    unsigned attempts=dma_admission.attempts;
    // The short start would lose TX. A proven return must avoid it.
    lose_cold_tx=1;
    assert(!fx_toggle(1) && fx_live.enabled==3);
    lose_cold_tx=0;
    assert(!cold_tx_losses);
    printf("return to DMA%u via trial %u\n",dma.mode->frames,dma_admission.selected);
    mode_is(32);
    assert(dma_admission.attempts==attempts+1 && dma_admission.selected==32);
    assert(!dma_admission.per_mode[DMA48_8] && !dma_admission.per_mode[DMA48_16]);
    assert(!(r->budget&b32) && (r->qualified&b32) && (r->probe_failed&b16));
    // The failed startup of a different size supplied no cost pair.
    for (int j=0;j<3;++j) {
        assert(!fx_toggle(1));
        r->faults=b8;
        r->probe_failed=b16|b8;
        r->budget=0xf8 & ~b8;
        r->retry=fm1_ticks();
        attempts=dma_admission.attempts;
        assert(fx_toggle(1)==FX_MODE && fx_live.enabled==1);
        assert(dma_admission.attempts==attempts && running);
        clock_ticks+=FM1_TICKS_PER_US*1100000u;
        next_event=clock_ticks+period;
        assert(!fx_toggle(1) && fx_live.enabled==3 && observing==r);
        assert(dma_admission.attempts==attempts+1 && dma_admission.selected==32);
        assert((r->faults&b8) && !r->window[DMA48_8]);
    }
    // A real, injected post-write TX loss before the timed window must
    // neither fabricate a pair nor prevent a different size from passing.
    assert(!fx_toggle(1));
    run_periods(48);
    clock_ticks+=TOPOLOGY_SETTLE_TICKS;
    next_event=clock_ticks+period;
    adaptive_service();
    mode_is(8);
    r->budget=r->probe_failed=0xf8;
    r->faults=r->qualified=0;
    // Driver open failure is not measured overload. Restore the old
    // running graph, honour the cooldown and leave its key intact.
    GraphTiming *prior=observing;
    fail_open=1;
    assert(fx_toggle(1)==FX_MODE && fx_live.enabled==1 && observing==prior);
    assert(running && dma_admission.result==PROBE_START && !dma_admission.interval);
    assert(!r->faults && !r->window[DMA48_8]);
    attempts=dma_admission.attempts;
    assert(fx_toggle(1)==FX_MODE && dma_admission.attempts==attempts);
    clock_ticks+=FM1_TICKS_PER_US*1100000u;
    next_event=clock_ticks+period;
    lose_cold_tx=1;
    unsigned losses=cold_tx_losses;
    assert(!fx_toggle(1));
    lose_cold_tx=0;
    assert(cold_tx_losses>losses && dma_admission.per_mode[DMA48_8]==PROBE_FAULT);
    assert(!r->window[DMA48_8] && (r->faults&b8));
    mode_is(16);
    assert(!set_latency(DMA48_32,80));
    fixed_mode=-1;
    latency_override=LATENCY_SAFE;
    dma_meter.previous_service=14429;
    dma_meter.block_window=15974;
    for (int i=0;i<3;++i) adaptive_observe(14429,1,0);
    assert(adaptive_pending&DMA_BUDGET_PENDING);
    check_downshift_pauses();
    check_warm_timing_eviction();
    puts("PASS MINIMAL on-time pressure, partial and full history, cooldown, re-entry and SAFE");
    return 0;
}
