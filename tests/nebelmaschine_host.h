// SPDX-License-Identifier: GPL-3.0-only
// Actual M8 LCD renderer, NOR preset storage, audio graph and worker dispatcher.
#define pcm24 nebel_pcm24
#include "../modules/pedal-effects/nebelmaschine/gx_engine.h"
#undef pcm24

static void nebel_panel_edits(FxInstance *inst, unsigned *settings, unsigned *visited, unsigned *now)
{
    FxMenu menu;
    unsigned total=inst->image[32];
    for (;;) {
        fx_menu_build(&menu,inst);
        unsigned field=menu.items[menu.cursor];
        assert(page==FX_VIEW && fx_field==field);
        if (field>FX_BACK) {
            panel_push();
            panel_turn(1);
            nebel_panel_edits(inst,settings,visited,now);
            panel_turn(1); // wrap to Back
            assert(fx_field==FX_BACK);
            panel_push();
            assert(fx_field==field);
        } else if (field<total) {
            unsigned before=fx_get(inst,field);
            FxControl control=fx_view_control(inst,field);
            int direction=before==control.max ? -1 : 1;
            panel_push();
            panel_turn(direction);
            frame(*now+=100,50);
            unsigned after=before+direction*(int)control.step;
            assert(page==FX_EDIT && fx_get(inst,field)==after);
            assert(!strcmp(glass[2][0].text,(const char *)fx_param(inst->image,field)));
            if (menu.cursor>=menu.setup) assert(!strcmp(glass[1][0].text,"SETUP"));
            char label[18];
            const char *choice=fx_panel_choice(inst,field,after,label);
            if (choice) assert(!strcmp(glass[3][0].text,choice));
            panel_push();
            settings[field]=after;
            *visited|=1u<<field;
        }
        fx_menu_build(&menu,inst); // enabling HOLD makes FOOT MODE visible
        if (menu.cursor+1==menu.count) return;
        panel_turn(1);
    }
}

static int test_nebelmaschine_host(char **files)
{
    wet_fft_failed=1; // Host has no FFT registers. COMPUMULATOR covers accelerated CAB.
    unsigned n = read_file(files[1],fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,n));
    memset(nor,0xff,sizeof nor);
    store_supported = require_drained = 1;
    assert(!llp_boot() && !store_mount());
    assert(!store_change(fx_u32(fx_transfer+12),fx_transfer,n,0));
    assert(!fx_install(fx_transfer,n,0,0));
    FxInstance *inst = fx_live.slot[0];
    assert(inst && !wet.owner && inst->image[32] < 32);
    unsigned total=inst->image[32];
    unsigned foot_source=fixture_control_index(inst,"FOOT SOURCE");
    unsigned foot_cc=fixture_control_index(inst,"FOOT CC");
    assert(!strcmp(slot_title(0),"NEBELMASCHINE"));
    assert(inst->category==LLFX_CAT_REV);
    MicroRecord preset_row;
    assert(!micro_row(inst,3,&preset_row) && !strcmp(preset_row.name,"AN-24"));
    assert(!micro_apply(inst,&preset_row) && fx_get(inst,1)==26 && fx_get(inst,23)==58);
    for (unsigned field=0; field<inst->image[32]; ++field)
        fx_put(inst->image,inst->value,field,fx_control(inst->image,field).initial);

    // Edit in the running DMA16 epoch, including while only a tail sounds.
    assert(!set_latency(DMA48_16,80));
    fixed_mode=-1;
    fx_put(inst->image,inst->value,0,94);
    fx_put(inst->image,inst->value,6,65);
    fx_put(inst->image,inst->value,7,300);
    fx_put(inst->image,inst->value,17,57);
    Nebel *cloud=(Nebel *)inst->state;
    for (unsigned block=0;block<256;++block) {
        int32_t pcm[32];
        for (unsigned i=0;i<32;++i) pcm[i]=1<<20;
        fx_process(inst,pcm,16);
    }
    unsigned history_index=(cloud->write-1024)&GX_MASK;
    int16_t recorded=cloud->history[history_index];
    assert(recorded && cloud->voices);
    topology_edited_at=fm1_ticks();
    const unsigned initial_opens=opens, initial_closes=closes;
    const uint8_t densities[]={30,31,32,33,34,33,32,31};
    int32_t silent[32]={0}, tail[32]={0};
    tail[31]=2048;
    for (unsigned j=0;j<sizeof densities;++j) {
        uint8_t req[15]={ED_EDIT,1,0,0,0,ED_PARAM,128,0,0,0,0,0,1,densities[j],0};
        uint32_t rev=editor_revision();
        memcpy(req+7,&rev,4);
        uint8_t reply[16];
        unsigned count=0;
        assert(!editor_exchange(req,sizeof req,reply,&count) && count==9 && reply[7]==densities[j]);
        run_periods(2);
        llp_observe_audio(silent,tail,32);
        if (j>=3) topology_edited_at=fm1_ticks()-TOPOLOGY_SETTLE_TICKS;
        adaptive_service();
        assert(cloud->history[history_index]==recorded);
        assert(opens==initial_opens && closes==initial_closes && active_mode==DMA48_16);
    }
    assert(plan_graph(&fx_live,requested_services(),-1,dsp_limit).mode==DMA48_8);
    assert(!topology_check_pending);
    assert(!chain_move(0,1) && topology_check_pending);
    uint32_t first_edit=topology_edited_at;
    run_periods(2);
    assert(!chain_move(1,0) && topology_edited_at!=first_edit);
    adaptive_service();
    assert(active_mode==DMA48_16 && topology_check_pending);
    llp_observe_audio(silent,tail,32);
    topology_edited_at=fm1_ticks()-TOPOLOGY_SETTLE_TICKS;
    adaptive_service();
    assert(!topology_check_pending && active_mode==DMA48_8);
    assert(fx_live.slot[0]==inst && cloud->history[history_index]==recorded);
    // A first-block fault during an edit gets one strike. Repeated faults
    // still recover upward even if the new key has no veto for DMA8.
    assert(!set_latency(DMA48_16,80));
    fixed_mode=-1;
    budget_changed=1;
    adaptive_observe(0,0,1);
    adaptive_service();
    assert(strikes==1 && active_mode==DMA48_16);
    adaptive_observe(0,0,1);
    adaptive_observe(0,0,1);
    adaptive_service();
    assert(modes[active_mode].frames>16 && fx_live.slot[0]==inst && cloud->history[history_index]==recorded);
    assert(!set_latency(DMA48_16,80));
    fixed_mode=-1;
    assert(!chain_move(0,1));
    uint32_t moved=topology_edited_at;
    run_periods(2);
    assert(!fx_toggle(1) && !fx_toggle(1));
    fx_put(inst->image,inst->value,1,33);
    adaptive_service();
    assert(topology_check_pending && topology_edited_at==moved);
    assert(!chain_move(1,0));
    // A veto at expiry consumes this edit. Removing the veto cannot cause
    // an unsolicited downshift, even several settle periods later.
    unsigned saved_budget=observing->budget;
    observing->budget|=1u<<DMA48_8;
    topology_edited_at=fm1_ticks()-TOPOLOGY_SETTLE_TICKS;
    adaptive_service();
    assert(active_mode==DMA48_16 && !topology_check_pending);
    observing->budget=saved_budget;
    topology_edited_at-=2*TOPOLOGY_SETTLE_TICKS;
    adaptive_service();
    assert(active_mode==DMA48_16);
    assert(!fx_toggle(0) && !fx_toggle(0) && !topology_check_pending);
    for (unsigned field=0; field<inst->image[32]; ++field)
        fx_put(inst->image,inst->value,field,fx_control(inst->image,field).initial);
    assert(!set_latency(-1,80));
    puts("PASS editor density sweep: retain DMA16 through the tail, downsize once after a move");

    panel_effect_open(0);
    unsigned settings[32]={0};
    unsigned visited=0, edit_time=400;
    nebel_panel_edits(inst,settings,&visited,&edit_time);
    assert((visited&((1u<<foot_source)-1))==((1u<<foot_source)-1));
    assert(visited & (1u<<foot_source));
    assert(visited & (1u<<foot_cc));
    // A wide parameter at a non-byte offset through the web editor, plus
    // MIDI learn on field 22 (encoded index skips the bypass control).
    assert(!editor_action(ED_PARAM,(uint8_t[]){0,7,0xd2,4},4));
    settings[7] = 1234;
    llp_learn(0,23);
    llp_midi(0x0037b00b);
    llp_midi(0x7f37b00b);
    settings[22] = 31;
    assert(fx_get(inst,22) == 31 && fx_get(inst,7) == 1234);
    assert(!llp_set_bpm(73) && !llp_save(0,1));
    assert(store_pause_audio() >= 0 && llp_boot());
    inst = fx_live.slot[0];
    for (unsigned i=0; i<total; ++i)
        if (visited & (1u<<i)) assert(fx_get(inst,i)==settings[i]);
    assert(llfx_master_bpm(inst->value)==73);

    // A claimed switch keeps the preset. Only a short Live release advances a scene.
    live_mode=1;
    unsigned scene=llp_edit.scene, preset=llp_active, start_count=opens, stop_count=closes;
    unsigned now=6000;
    fx_put(inst->image,inst->value,foot_source,0); // LOCAL
    for (unsigned foot=0; foot<1; ++foot) {
        unsigned key=foot==LLFX_FOOT_UP ? FOOT_UP : FOOT_DOWN;
        fx_put(inst->image,inst->value,12,1);
        for (unsigned mode=0; mode<2; ++mode) {
            fx_put(inst->image,inst->value,11,mode);
            uint8_t presses=llfx_foot_presses(inst->value,foot);
            for (unsigned tap=0; tap<3; ++tap) {
                live_mode=tap!=0; // exercise both preset and scene navigation
                keys_at(key,now);
                keys_at(key,now+=tap==2 ? 1200 : 30);
                assert(llfx_foot_held(inst->value,foot)==(tap!=1));
                keys_at(0,++now);
                assert(!llfx_foot_held(inst->value,foot));
                if (tap!=1) ++presses;
                assert(llfx_foot_presses(inst->value,foot)==presses);
                if (tap==1) {
                    assert(llp_edit.scene==(scene+1)%4);
                    assert(!llp_scene(scene));
                }
                assert(llp_edit.scene==scene && llp_active==(int)preset && fx_live.enabled==1);
                assert(page!=TUNER && opens==start_count && closes==stop_count);
                now+=30;
            }
        }
    }
    fx_put(inst->image,inst->value,12,0);
    // With Hold disabled the right switch navigates. A staggered chord
    // takes over from the left switch and enters the tuner only once.
    uint8_t left=llfx_foot_presses(inst->value,LLFX_FOOT_DOWN);
    keys_at(FOOT_DOWN,++now); keys_at(FEET,now+=30); keys_at(FEET,now+=750);
    assert(page==TUNER && llfx_foot_presses(inst->value,LLFX_FOOT_DOWN)==left);
    keys_at(FOOT_UP,++now); keys_at(0,++now);
    keys_at(FOOT_UP,++now); keys_at(0,now+=50);
    assert(page!=TUNER && llp_edit.scene==scene);
    live_mode=1;
    keys_at(FOOT_UP,++now); keys_at(0,now+=50);
    assert(llp_edit.scene==(scene+1)%4);
    assert(!llp_scene(scene));
    pitch_bytes = read_file(files[2],pitch_image,sizeof pitch_image);
    assert(!fx_install(pitch_image,pitch_bytes,1,0));
    static uint8_t ir[LIR_MAX], cab[16000];
    n = read_file(files[4],ir,sizeof ir);
    assert(!persist_ir(ir,n,17));
    n = read_file(files[3],cab,sizeof cab);
    assert(!fx_install(cab,n,2,0));
    schwarzloch_size = read_file(files[5],schwarzloch_file,sizeof schwarzloch_file);
    assert(!fx_install(schwarzloch_file,schwarzloch_size,3,0));
    fx_put(inst->image,inst->value,0,1000);
    fx_put(inst->image,inst->value,1,48);
    fx_put(inst->image,inst->value,10,0);
    fx_put(inst->image,inst->value,21,0);
    fx_put(pitch_image,fx_live.slot[1]->value,0,36);
    fx_put(cab,fx_live.slot[2]->value,3,1);
    split_service();
    assert(!wet.owner && fx_live.slot[3]->process==schwarzloch_process);
    assert(fx_live.enabled==15 && spl.long_on && spl.state);
    for (unsigned size=8; size<=16; size*=2) {
        assert(!set_latency(size==8 ? DMA48_8 : DMA48_16,80));
        mode_is(size);
        Master unity = {.gain=GAIN_ONE,.position=50};
        unsigned faults=dma.stats->faults, misses=wet.misses, waits=foreground_waits;
        unsigned jobs=completed;
        no_events=1;
        for (unsigned t=0; t<48000; t+=size) {
            int32_t in[32], out[32];
            for (unsigned j=0; j<2*size; ++j) in[j] = ((int)((t+j)%71)-35)*24000;
            m3_transfer(&unity,in,out,2*size);
            run_job();
        }
        assert(completed>jobs && faults==dma.stats->faults && misses==wet.misses && waits==foreground_waits);
        no_events=0;
        next_event=clock_ticks+period;
        usb_dma_trial(size,48000,LOAD_IN|LOAD_OUT,0);
        assert(spl.long_on && !spl.late_phases);
    }
    puts("PASS NEBEL: LCD and foot controls, Flash preset recall, MIDI learn, BPM and web editor");
    puts("PASS POLYPITCH, long CAB IR, NEBEL and SCHWARZLOCH in the DMA8/16 USB duplex model");
    return 0;
}
