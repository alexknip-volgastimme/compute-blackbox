// SPDX-License-Identifier: GPL-3.0-only
// A deterministic asynchronous worker. Only the test clock may complete a job.
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <assert.h>
static void (*pending)(uint32_t);
static unsigned argument, online = 1, completed;
static void worker_sync(void) { __asm__ volatile("" ::: "memory"); }
static int worker_online(void) { return online; }
static const char *worker_unavailable_reason(void) { return "CPU1 offline"; }
static int worker_busy(void) { return pending != 0; }
static int worker_submit(void (*fn)(uint32_t), unsigned arg)
{
    if (pending || !online) return 0;
    pending = fn;
    argument = arg;
    return 1;
}
static void run_job(void)
{
    if (!pending) return;
    pending(argument);
    pending = 0;
    ++completed;
}
// This entry is legal only after store_pause_audio has stopped the IRQ.
static unsigned foreground_waits;
static int fm1_cpu1_wait(void) { ++foreground_waits; run_job(); return 0; }
#ifdef TEST_SCHWARZLOCH
static unsigned run_worker_between_irqs;
#define MODEL_AFTER_AUDIO_IRQ() do { if (run_worker_between_irqs) run_job(); } while (0)
#endif
#define main adaptive_suite
#include "adaptive.c"
#undef main

extern LlfxProcess sync_delay;
static uint32_t reference_state[192128/4];

static void generic_job(uint32_t value) { assert(value == 42); }

#include "usb_dma.h"
#include "wet_levels.h"
#ifdef TEST_REVERSE_TAILS
#include "reverse_tails.h"
#endif
#if COMPUTE_M7
#include "m7.h"
#include "midi_commands.h"
#include "m8_display.h"
#ifdef TEST_LIVE_FOOT
#include "live_foot.h"
#endif
#include "split_merge.h"
#include "storage_model.h"
#include "library_transfer.h"
#include "effect_menu.h"
#include "replace_module.h"
#include "llfx_metadata.h"
#include "raw_input.h"
#include "aux_resources.h"
#include "snapshot32.h"
#include "quadramaschine_storage.h"
#include "midi_router.h"
#include "poly_midi.h"
#endif

#if defined(TEST_NEBEL) || defined(TEST_SCHWARZLOCH) || defined(COMPUTE_GLITSCH_TEST)
static unsigned fixture_control_index(FxInstance *inst, const char *name)
{
    for (unsigned i=0; i<inst->image[32]; ++i)
        if (!strncmp((const char *)fx_param(inst->image,i),name,12)) return i;
    fprintf(stderr,"Missing fixture control %s\n",name);
    abort();
}
#endif

#ifdef COMPUTE_CAB_TEST
#include "cab_host.h"
#endif
#ifdef COMPUTE_ABI14_TEST
#include "abi14.h"
#endif
#ifdef TEST_PITSCH
#include "pitschmaschine_host.h"
#endif
#ifdef COMPUTE_GLITSCH_TEST
#include "glitschmaschine_host.h"
#endif
#ifdef TEST_POLYHARM
#include "pitch_host.h"
#endif
#ifdef TEST_SCHWARZLOCH
#include "schwarzloch_host.h"
#endif
#ifdef TEST_NEBEL
#include "nebelmaschine_host.h"
#endif
#if COMPUTE_M7
static void nam_test_process(void *state,const uint8_t *params,int32_t *pcm,unsigned frames)
{
    (void)state; (void)params; (void)pcm;
    assert(frames==8);
}

static void test_nam_lane(const char *file)
{
    unsigned size=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,size));
    FxInstance *inst=&fx_instances[0];
    inst->image=fx_transfer;
    inst->process=nam_test_process;
    inst->crc=fx_u32(fx_transfer+size-4);
    for (unsigned i=0;i<inst->image[32];++i) fx_put(inst->image,inst->value,i,fx_control(inst->image,i).initial);
    MicroRecord capture;
    micro_capture(inst,&capture);
    assert(!micro_resource(inst,&capture) && capture.resource==inst->crc && !micro_check(inst,&capture));
    capture.resource^=1;
    assert(micro_apply(inst,&capture)==FX_NOT_INSTALLED);
    FxSetup g={.slot={inst},.enabled=1};
    assert(plan_graph(&g,0,-1,90).mode>=0);
    // A held CC must not keep remuting a graph after a real failed
    // probe. Explicit edits and a retry after scratch exhaustion may probe.
    GraphKey key=graph_key(&g,0);
    GraphTiming *history=timing_for(&key);
    history->faults=history->probe_failed=1u<<DMA48_8;
    history->retry=fm1_ticks();
    active_mode=DMA48_8;
    DmaDecision held=plan_graph_for(&g,0,DMA48_8,90,0,DMA_TOGGLE);
    assert(held.mode<0 && !dma_can_probe(&held,0));
    // The test clock starts just before TIMER4 wrap. Exercise both sides
    // of the longer held-command delay with a genuine failure timestamp.
    clock_ticks+=2*TOPOLOGY_SETTLE_TICKS;
    held=plan_graph_for(&g,0,DMA48_8,90,0,DMA_TOGGLE);
    assert(held.mode<0 && dma_can_probe(&held,0));
    assert(plan_graph(&g,0,DMA48_8,90).probe_modes==(1u<<DMA48_8));
    history->retry_ram=1;
    assert(plan_graph_for(&g,0,DMA48_8,90,0,DMA_HOLD).probe_modes==(1u<<DMA48_8));
    memset(history,0,sizeof *history);
    active_mode=-1;
    online=0;
    DmaDecision denied=plan_graph(&g,0,-1,90);
    assert(denied.mode<0 && denied.hard_refusal && !strcmp(denied.reason,"CPU1 offline"));
    online=1;
    denied=plan_graph(&g,LOAD_IN,-1,90);
    assert(denied.mode<0 && denied.hard_refusal && !strcmp(denied.reason,"CPU1: USB audio"));
    assert(plan_graph(&g,LOAD_OUT,DMA48_16,90).mode<0);
    // Even an acknowledged stream cannot override a hard resource conflict.
    active_mode=DMA48_16;
    adaptive_usb_request=LOAD_IN;
    usb_audio.capture.enabled=1;
    assert(commit_latency(&g,&guitar_route,-1,90,DMA_SERVICES)==FX_MODE);
    assert(!fx_live.enabled && !strcmp(adaptive_reason,"CPU1: USB audio"));
    usb_audio.capture.enabled=adaptive_usb_request=0;
    active_mode=-1;
    wet.owner=inst;
    assert(!strcmp(plan_graph(&g,0,-1,90).reason,"CPU1: wet tail"));
    wet.owner=0;
    spl.long_on=1;
    assert(!strcmp(plan_graph(&g,0,-1,90).reason,"CPU1: Long CAB"));
    spl.long_on=0;
    g.slot[1]=inst;
    g.enabled=3;
    assert(!strcmp(plan_graph(&g,0,-1,90).reason,"Second NAM active"));
    g.enabled=1;
    int32_t pcm[16]={0};
    nam_process(inst,pcm,8);
    assert(worker_busy() && nam_lane.jobs==1);
    // Keep CPU1 busy past its deadline. IRQ must return without recycling
    // the suffix's packet, including if the user removes the module now.
    nam_process(inst,pcm,8);
    assert(nam_lane.failed && nam_lane.misses==1 && nam_lane.jobs==1);
    assert(!strcmp(plan_graph(&g,0,-1,90).reason,"NAM suffix timeout"));
    nam_detach();
    assert(fx_reserved(&g,2*FX_SLOTS+3)==inst);
    run_job();
    assert(!fx_reserved(&g,2*FX_SLOTS+3));
    nam_process(inst,pcm,8);
    assert(!nam_lane.failed && nam_lane.jobs==2);
    // Inject asymmetric measured work at the existing balance interval.
    run_job();
    nam_lane.balance=15; nam_lane.prefix_ticks=3000; nam_lane.tail_ticks=1000;
    nam_process(inst,pcm,8);
    assert(nam_lane.split==11 && nam_lane.params[4]==11);
    run_job();
    nam_lane.balance=15; nam_lane.prefix_ticks=1000; nam_lane.tail_ticks=3000;
    nam_process(inst,pcm,8);
    assert(nam_lane.split==12 && nam_lane.params[4]==12);
    run_job();
    nam_detach();
    assert(worker_submit(generic_job,42));
    nam_process(inst,pcm,8);
    assert(!strcmp(nam_lane.failed,"NAM mailbox busy") && !nam_lane.job);
    run_job();
    puts("PASS NAM admission reasons, nonblocking IRQ, worker pin, recovery and layer balance");
}
#endif
#if COMPUTE_M7
static int test_retained_bypass_state(const char *path)
{
    unsigned size=read_file(path,fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,size));
    assert(fx_retained_state_bytes(fx_transfer)==LLFX_RETAINED_STATE_BYTES);
    FxInstance *inst=fx_instances;
    unsigned bytes=fx_state_bytes(fx_transfer);
    assert(bytes>LLFX_RETAINED_STATE_BYTES);
    *inst=(FxInstance){.image=fx_transfer,.state=fx_state_pool};
    FxSetup on={.slot={inst},.enabled=1}, off={.slot={inst},.enabled=0};
    uint8_t *meta=(uint8_t *)fx_metadata(fx_transfer);
    for (unsigned keep=0;keep<=1;++keep) {
        if (keep) meta[9]|=META_RETAIN_BYPASS;
        else meta[9]&=~META_RETAIN_BYPASS;
        memset(inst->state,0x5a,bytes);
        fx_live=on;
        sync_tail_commit(&off);
        fx_live=off;
        assert(!sync_tails.ringing && inst->value[LLFX_RESET]==SYNC_SCRUB);
        assert(probe_saved_bytes(inst,0)==(keep ? LLFX_RETAINED_STATE_BYTES : 0));
        assert(probe_saved_bytes(inst,1)==bytes); // audible tail or old route
        assert(inst->state[bytes-1]==0x5a); // sizing is read-only
        fm1_irq_off();
        sync_prepare(&on);
        fm1_irq_on();
        assert(inst->value[LLFX_RESET]==SYNC_RESET);
        for (unsigned i=0;i<bytes;++i)
            assert(inst->state[i]==(keep && i<LLFX_RETAINED_STATE_BYTES ? 0x5a : 0));
    }
    puts("PASS synchronous bypass preserves only opted-in control prefix; legacy state is fully scrubbed");
    return 0;
}

#endif

#ifdef COMPUTE_SPL2_TEST
#include "spl2.h"
#include "minimum_dma.h"
#endif

#if COMPUTE_M7
static int test_latency_override(const char *file)
{
    memset(nor,0xff,sizeof nor);
    store_supported=1;
    prefs_load();
    assert(!llp_boot());
    assert(!store_mount());
    assert(!set_latency(DMA48_8,80));
    assert(!llp_save(0,1));
    mode_is(8);

    // Every Override has its own effective policy. The preset still saves FIXED 8.
    const unsigned frames[]={8,16,32,64,128};
    for (unsigned setting=LATENCY_SAFE;setting<LATENCY_OVERRIDE_COUNT;++setting) {
        assert(!set_latency_override(setting));
        mode_is(frames[setting]);
        assert(fixed_mode==(setting==LATENCY_SAFE ? -1 : latency_modes[setting+1]));
        assert(latency_index()==1 && !llp_scene(1) && !llp_save(0,0));
        assert(!llp_apply(0) && latency_index()==1);
        mode_is(frames[setting]);

        assert(store_pause_audio()>=0);
        latency_override=LATENCY_PRESET;
        prefs_load();
        assert(latency_override==setting && llp_boot());
        mode_is(frames[setting]);
    }

    assert(!set_latency_override(LATENCY_SAFE));
    assert(!set_latency(DMA48_64,82) && latency_index()==4 && fixed_mode<0);
    mode_is(16);
    assert(!set_latency_override(LATENCY_PRESET));
    assert(fixed_mode==DMA48_64 && dsp_limit==82);
    mode_is(64);

    assert(!set_latency(DMA48_8,80));
    usb.up=usb.config=1; uac_defaults();
    assert(set_interface(UAC_AS_IF,1)==0x48);
    adaptive_service();
    assert(set_latency_override(LATENCY_SAFE)==FX_MODE && latency_override==LATENCY_PRESET);
    mode_is(8);
    assert(set_interface(UAC_AS_IF,0)==0x48);
    adaptive_service();
    assert(!set_latency_override(LATENCY_SAFE));
    assert(set_interface(UAC_AS_IF,1)==0x48);
    adaptive_service();
    cut_at=mutations+2; fraction=3;
    assert(set_latency_override(LATENCY_PRESET)==FX_IO);
    cut_at=0;
    assert(latency_override==LATENCY_SAFE && fixed_mode<0 && last_stream_mode==DMA48_16);
    mode_is(16);
    assert(set_interface(UAC_AS_IF,0)==0x48);
    adaptive_service();

    delay_size=read_file(file,delay_file,sizeof delay_file);
    assert(!fx_install(delay_file,delay_size,0,0));
    unsigned writes=mutations;
    assert(set_latency_override(LATENCY_FIXED128)==FX_MODE && latency_override==LATENCY_SAFE);
    assert(mutations==writes);
    mode_is(16);

    // Index 5 carries the override over both editor transports. Restoring
    // the raw word uses the same apply path, without reading Flash live.
    uint8_t state_req[]={35,1,2,3,4,5,0}, out[132];
    unsigned n=0;
    assert(!editor_exchange(state_req,sizeof state_req,out,&n) && n==132);
    assert((out[118]&0xf0)==0x90 && out[25]==16);
    uint8_t restore[]={STORAGE_PREFS,1,2,3,4,0,0,255,255,255,255};
    assert(!storage_exchange(restore,sizeof restore,out,&n) && latency_override==LATENCY_PRESET);
    mode_is(8);
    puts("PASS Latency Override modes, saved preset policy, scenes, cold recall, USB lock, Flash rollback and WET limit");
    return 0;
}

#undef BUILD_ID

#endif

#if COMPUTE_M7
#include "dma_reentry.h"
#include "spillover.h"
#endif

int main(int argc, char **argv)
{
#if COMPUTE_M7
    if (argc==3 && !strcmp(argv[1],"--dma-convergence")) return test_dma_convergence(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--spillover")) return test_spillover(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--dma-reentry")) return test_dma_reentry(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--dma-return")) return test_dma_return(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--dma-scene")) return test_dma_scene(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--resident-scenes")) return test_resident_scenes(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--dma-walk")) return test_dma_walk(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--latency-override")) return test_latency_override(argv[2]);
    if (argc==2 && !strcmp(argv[1],"--hold-display")) return test_hold_display();
    if (argc==3 && !strcmp(argv[1],"--menu-update")) return test_menu_update(argv[2]);
    if (argc==4 && !strcmp(argv[1],"--tempo-migration")) return test_tempo_migration(argv[2],argv[3]);
    if (argc>=3 && !strcmp(argv[1],"--effect-menu")) return test_effect_menu(argc-2,argv+2);
    if (argc==4 && !strcmp(argv[1],"--cabinet-offer")) return test_cabinet_offer(argv+2);
    if (argc==4 && !strcmp(argv[1],"--chain-screens")) return test_chain_screens(argv+2);
#endif
#ifdef COMPUTE_SPL2_TEST
    if (argc>=3 && !strcmp(argv[1],"--labels")) {
        for (int j=2;j<argc;++j) {
            unsigned size=read_file(argv[j],fx_transfer,sizeof fx_transfer);
            if (fx_validate(fx_transfer,size)) {fprintf(stderr,"Rejected %s\n",argv[j]); return 1;}
            printf("%u\n",micro_schema(fx_transfer,fx_transfer[32]));
            for (unsigned i=0;i<fx_transfer[32];++i) {
                FxControl c=fx_control(fx_transfer,i);
                if (!fx_choice(fx_transfer,i,c.min)) continue;
                for (unsigned v=c.min;v<=c.max;v+=c.step)
                    puts(fx_choice(fx_transfer,i,v));
            }
        }
        return 0;
    }
    if (argc==4 && !strcmp(argv[1],"--minimum-dma")) return test_minimum_dma(argv[2],argv[3]);
    if (argc>=3 && !strcmp(argv[1],"--spl2")) {
        for (int j=3;j<argc;++j) {
            unsigned size=read_file(argv[j],fx_transfer,sizeof fx_transfer);
            if (fx_validate(fx_transfer,size)) {
                fprintf(stderr,"LLFX rejected: %s\n",argv[j]);
                return 1;
            }
        }
        printf("Validated %d published images with firmware loader\n",argc-3);
        return test_spl2(argv[2]);
    }
#endif
#if COMPUTE_M7
    if (argc==4 && !strcmp(argv[1],"--replace-module")) return test_replace_module(argv[2],argv[3]);
    if (argc==3 && !strcmp(argv[1],"--library-update")) return test_library_update(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--preset-reclaim")) return test_preset_reclaim(argv[2]);
    if (argc==5 && !strcmp(argv[1],"--library-transfer")) return library_transfer_test(argv[2],argv[3],argv[4]);
    if (argc==2 && !strcmp(argv[1],"--storage")) return storage_model();
    if (argc==3 && !strcmp(argv[1],"--retained-bypass")) return test_retained_bypass_state(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--ui-storage")) {
        static uint8_t file[4096];
        unsigned size=read_file(argv[2],file,sizeof file);
        memset(nor,0xff,sizeof nor);
        store_supported=require_drained=1;
        assert(!llp_boot() && !store_mount());
        assert(!store_edit(fx_u32(file+12),file,size,0) && !fx_install(file,size,0,0));
        uint8_t q[15]={ED_EDIT,1,0,0,0,ED_PARAM,0x80}, response[132];
        unsigned count;
        ota_wr32(q+7,editor_revision());
        q[13]=36;
        assert(!editor_exchange(q,15,response,&count) && count==9 && fx_u16(response+7)==36);
        assert(!llp_save(0,1));
        llp_learn_slot=llp_learn_control=0;
        assert(!llp_bind(26));
        llp_midi(0x7f00b00b | (26<<16));
        assert(fx_get(fx_live.slot[0],0)==100);
        assert(!llp_save(0,0));
        fx_put(fx_live.slot[0]->image,fx_live.slot[0]->value,0,0);
        assert(!llp_apply(0) && fx_get(fx_live.slot[0],0)==100);
        llp_midi(0x0000b00b | (26<<16));
        assert(!fx_get(fx_live.slot[0],0));
        puts("PASS shared edit endpoint, MIDI Learn, preset and mapping recall");
        return 0;
    }
    if (argc==3 && !strcmp(argv[1],"--metadata")) return test_metadata_update(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--aux-audio")) return test_aux_resources(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--raw-input")) return test_raw_input(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--quadramaschine"))
        return test_quadramaschine_storage(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--snapshot32")) return test_snapshot32(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--midi-poly")) return test_poly(argv[2]);
    if (argc==5 && !strcmp(argv[1],"--midi-router")) return test_midi_router(argv+2);
    if (argc==3 && !strcmp(argv[1],"--nam-lane")) { test_nam_lane(argv[2]); return 0; }
    if (argc==4 && !strcmp(argv[1],"--clock-upgrade")) {
        uint8_t old[4096];
        unsigned old_size=read_file(argv[2],old,sizeof old);
        unsigned size=read_file(argv[3],fx_transfer,sizeof fx_transfer);
        assert(!fx_validate(old,old_size) && !fx_validate(fx_transfer,size));
        FxInstance inst={.image=fx_transfer};
        LlpInstance saved={.id=fx_u32(old+12),.count=old[32],.reserved={'P','4'}};
        unsigned data[]={1777,83,37,13,0,52,0}, mapped[]={0,3,4,16,10};
        for (unsigned div=0;div<5;++div) {
            data[4]=div;
            for (unsigned k=0;k<saved.count;++k) fx_put(old,(uint8_t *)saved.parameter,k,data[k]);
            for (unsigned k=0;k<saved.count;++k) {
                unsigned v=llp_clock_value(&inst,&saved,k);
                assert(fx_migrate_clock(saved.id,k,v)==(k==4 ? mapped[div] : data[k]));
            }
        }
        puts("PASS all five legacy digital-delay encodings, packed Dry/Wet and Tails");
        return 0;
    }
#endif
#if COMPUTE_M7
#ifdef TEST_LIVE_FOOT
    if (argc==3 && !strcmp(argv[1],"--live-foot")) return test_live_foot(argv[2]);
#endif
    if (argc==3 && !strcmp(argv[1],"--commands")) return test_commands(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--preset-boot")) return test_preset_boot(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--split-merge")) return split_model(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--live-toggle")) {
        unsigned n=read_file(argv[2],fx_transfer,sizeof fx_transfer);
        // A cold hint is a forecast only. Reusing the same image must
        // still give a pristine state. A different tempo or clock must
        // measure again, including when the slot index is unchanged.
        unsigned bpm=master_bpm,mhz=clock_domain;
        assert(active_mode<0);
        for (unsigned attempt=0;attempt<4;++attempt) {
            unsigned before=calls8+calls16;
            if (attempt==2) master_bpm=bpm==120 ? 140 : 120;
            if (attempt==3) clock_domain=396;
            FxSetup cold={0};
            assert(!fx_stage(&cold,fx_transfer,n,0,0));
            assert((calls8+calls16==before)==(attempt==1));
            FxInstance *inst=cold.slot[0];
            assert(inst && !inst->budget_frames);
            for (unsigned i=0;i<fx_state_bytes(inst->image);++i) assert(!inst->state[i]);
            if (attempt==3) {
                // A version upgrade may migrate controls before profiling.
                before=calls8+calls16;
                fx_put(inst->image,inst->value,0,fx_get(inst,0) ? 0 : 1);
                fx_profile_sync(inst);
                assert(calls8+calls16>before);
            }
            inst->state[0]=42;
        }
        master_bpm=bpm;
        clock_domain=mhz;
        assert(!fx_install(fx_transfer,n,0,0) && !fx_install(fx_transfer,n,1,0));
        assert(!set_latency(-1,80));
        mode_is(8);
        {
            // The higher raw ratio passes with EQ, the shorter window fails.
            __typeof__(dma_meter) meter=dma_meter;
            __typeof__(dma_admission) saved=dma_admission;
            dma_admission=(__typeof__(dma_admission)){.limit=90,.reserve=432};
            admission_frame=PROBE_WARM_FRAMES+64;
            dma_meter.previous_service=3150;
            dma_meter.block_window=4000;
            adaptive_observe(0,1,0);
            assert(!dma_admission.excursions);
            dma_meter.previous_service=2950;
            dma_meter.block_window=3750;
            adaptive_observe(0,1,0);
            assert(dma_admission.excursions==1);
            assert(dma_admission.peak==2950 && dma_admission.interval==3750);
            admission_frame=0;
            dma_meter=meter;
            dma_admission=saved;
        }
        run_periods(48);
        // No new pair means no safe handoff. Bound the wait and retain
        // the route, then consume a real pair before the successful edit.
        unsigned old_pairs=dma.stats->transfers, old_mask=fx_live.enabled;
        no_events=1;
        assert(fx_toggle(1)==FX_AUDIO_BUSY && irqs && running);
        assert(fx_live.enabled==old_mask && dma.stats->transfers==old_pairs);
        no_events=0;
        next_event=clock_ticks+period;
        assert(!fx_toggle(1));
        assert(dma.stats->transfers!=old_pairs && !dma.pending[RX] && !dma.pending[TX]);
        run_periods(48);
        FxInstance *dry=fx_live.slot[0], *returning=fx_live.slot[1];
        // An edited dry control has reached ALNK but foreground has not
        // assigned a fresh graph key. Independent cold peaks cannot fit.
        dry->ticks8=dry->ticks16=400*FM1_TICKS_PER_US;
        memset(dry->window_ticks,0,sizeof dry->window_ticks);
        fx_put(dry->image,dry->value,0,fx_get(dry,0) ? 0 : 1);
        fx_controls_written();
        run_periods(3);
        assert(budget_changed && dry->budget_key==fx_budget_key(dry));
        FxSetup next=fx_live;
        next.enabled=3;
        assert(plan_graph(&next,0,-1,90).mode<0);
        unsigned opened=opens, attempts=dma_admission.attempts;
        unsigned frames=returning->budget_frames;
        returning->budget_frames=0;
        assert(plan_graph_for(&next,0,-1,90,8,DMA_TOGGLE).mode<0);
        returning->budget_frames=frames;
        DmaDecision decision=plan_graph_for(&next,0,-1,90,8,DMA_TOGGLE);
        assert(decision.mode==DMA48_8);
        GraphTiming *history=timing_for(&decision.key);
        history->paired[DMA48_8]=SHORT_PROVEN_BLOCKS;
        history->window[DMA48_8]=period;
        history->demand[DMA48_8]=period*5/4;
        assert(plan_graph_for(&next,0,-1,90,8,DMA_TOGGLE).mode<0);
        history->paired[DMA48_8]=history->window[DMA48_8]=history->demand[DMA48_8]=0;
        history->faults=1u<<DMA48_8;
        assert(plan_graph_for(&next,0,-1,90,8,DMA_TOGGLE).mode<0);
        history->faults=~0u;
        history->retry=fm1_ticks()-2*1000000u*FM1_TICKS_PER_US;
        DmaDecision recheck=plan_graph_for(&next,0,-1,90,8,DMA_TOPOLOGY);
        assert(recheck.mode<0 && recheck.probe_modes==0xf8);
        recheck=plan_graph_for(&next,0,-1,90,16,DMA_USER_ENABLE);
        assert(recheck.mode<0 && recheck.probe_modes==0xb8);
        assert(!plan_graph_for(&next,0,-1,90,8,DMA_TOGGLE).probe_modes);
        GraphKey stream_key=graph_key(&next,LOAD_IN);
        GraphTiming *stream=timing_for(&stream_key);
        stream->faults=0xf8;
        recheck=plan_graph_for(&next,LOAD_IN,-1,90,8,DMA_TOPOLOGY);
        assert(recheck.mode<0 && !recheck.probe_modes);
        stream->faults=0;
        history->retry=fm1_ticks(); // explicit user enable still observes the cooldown
        assert(fx_toggle(1)==FX_MODE && fx_live.enabled==1);
        assert(opens==opened && dma_admission.attempts==attempts);
        history->faults=history->retry=0;
        assert(!fx_toggle(1) && fx_live.enabled==3);
        assert(opens==opened && dma_admission.attempts==attempts);
        assert(!history->qualified && !history->paired[DMA48_8]);
        run_periods(40);
        assert(history->paired[DMA48_8]==SHORT_PROVEN_BLOCKS);
        // Cached admission at 128 must arm the same downshift path as
        // live pressure, even when no muted probe was needed this time.
        assert(!fx_toggle(1));
        mode_is(8);
        run_periods(40);
        history->faults=(1u<<DMA48_8)|(1u<<DMA48_16)|(1u<<DMA48_32)|(1u<<DMA48_64);
        history->qualified=1u<<DMA48_128;
        history->window[DMA48_128]=modes[DMA48_128].period_ticks;
        history->demand[DMA48_128]=history->window[DMA48_128]/2;
        assert(!fx_toggle(1));
        mode_is(128);
        assert(dma_recovery.pending && dma_admission.attempts==attempts);
        dry->ticks8=20*FM1_TICKS_PER_US;
        // An actual failed sweep vetoes an automatic retry, while transient
        // live faults alone can recover after a stable interval.
        history->probe_failed=history->faults;
        assert(plan_graph_for(&fx_live,0,-1,90,0,DMA_RECOVER).mode==DMA48_128);
        history->probe_failed=0;
        simulated_ticks=100;
        run_periods(48);
        clock_ticks+=TOPOLOGY_SETTLE_TICKS;
        next_event=clock_ticks+period;
        adaptive_service();
        mode_is(8);
        assert(!dma_recovery.pending);
        dry->ticks16=20*FM1_TICKS_PER_US;
        // A structural edit inherits the current period until its one
        // deferred check. A transient blocker is not a decision on DMA8.
        assert(!set_latency(DMA48_16,80));
        fixed_mode=-1;
        assert(!chain_remove(1) && topology_check_pending);
        mode_is(16);
        run_periods(48);
        topology_edited_at=fm1_ticks()-TOPOLOGY_SETTLE_TICKS;
        adaptive_observe(0,0,1);
        assert(strikes==1);
        adaptive_service();
        mode_is(16);
        assert(topology_check_pending);
        run_periods(48);
        assert(!strikes);
        topology_edited_at=fm1_ticks()-TOPOLOGY_SETTLE_TICKS;
        tuning=1;
        adaptive_service();
        assert(topology_check_pending);
        tuning=0;
        usb.up=usb.config=1;
        uac_defaults();
        assert(set_interface(UAC_AS_IF,1)==0x48);
        adaptive_service();
        unsigned held=opens;
        assert(adaptive_services==LOAD_IN && topology_check_pending);
        // SET_INTERFACE may also be seen first by the final locked check.
        assert(!commit_latency(&fx_live,&guitar_route,-1,80,DMA_RECHECK));
        assert(topology_check_pending && opens==held);
        assert(set_interface(UAC_AS_IF,0)==0x48);
        adaptive_service();
        assert(!adaptive_services);
        clock_ticks+=TOPOLOGY_SETTLE_TICKS;
        next_event=clock_ticks+period;
        adaptive_service();
        assert(!topology_check_pending && dma_admission.attempts==attempts);
        mode_is(8);
        // A stale large-period sample must not block a new observation
        // window. Advance model time only, including a TIMER4 wrap.
        assert(!set_latency(DMA48_16,80));
        fixed_mode=-1;
        run_periods(48);
        dma_recovery.pending=1;
        dma_recovery.backoff=0;
        for (unsigned step=0;step<7;++step) {
            dma_recovery.peak=step ? period*9/10 : 0;
            dma_recovery.since=fm1_ticks();
            clock_ticks+=TOPOLOGY_SETTLE_TICKS<<dma_recovery.backoff;
            next_event=clock_ticks+period;
            adaptive_service();
            assert(dma_recovery.pending && !strcmp(dma_recovery.blocked,"Low headroom"));
            assert(dma_recovery.backoff==(step<5 ? step+1 : 5));
            mode_is(16);
        }
        dma_recovery.peak=period;
        adaptive_observe(0,0,1);
        run_periods(48);
        assert(!strikes && dma_recovery.peak && dma_recovery.peak<period/2);
        clock_ticks+=TOPOLOGY_SETTLE_TICKS<<dma_recovery.backoff;
        next_event=clock_ticks+period;
        adaptive_service();
        mode_is(8);
        assert(!dma_recovery.pending && dma_admission.attempts==attempts);
        // A single high, on-time pair used to veto recovery indefinitely.
        for (unsigned spike=3800;spike<=3960;spike+=160) {
            run_periods(48);
            dma_meter.previous_service=spike;
            dma_meter.block_window=4000;
            adaptive_observe(spike,1,0);
            run_periods(12000);
            assert(!strikes && observing->demand[DMA48_8]==spike);
            assert(!set_latency(DMA48_16,80));
            fixed_mode=-1;
            run_periods(48);
            dma_recovery.pending=1;
            dma_recovery.backoff=dma_recovery.retry_from=0;
            dma_recovery.peak=period/4;
            clock_ticks+=TOPOLOGY_SETTLE_TICKS;
            next_event=clock_ticks+period;
            adaptive_service();
            mode_is(8);
        }
        // A temporary miss on a proven key must not compare a normal
        // two-times-longer block against the last short overrun forever.
        run_periods(48);
        assert(observing->paired[DMA48_8]==SHORT_PROVEN_BLOCKS);
        dma_recovery.retry_from=0; // No earlier failed downshift in this scenario.
        dma_meter.last_service=period+period/10;
        for (unsigned i=0;i<3;++i) adaptive_observe(dma_meter.last_service,0,1);
        adaptive_service();
        mode_is(16);
        assert(dma_recovery.pending && !dma_recovery.retry_from);
        run_periods(48);
        dma_recovery.peak=period*5/8;
        clock_ticks+=TOPOLOGY_SETTLE_TICKS;
        next_event=clock_ticks+period;
        adaptive_service();
        mode_is(8);
        assert(!dma_recovery.pending && dma_admission.attempts==attempts);
        // Preset recall parks ALNK first. Even a direct cached decision
        // has no active_mode to compare against at publication.
        run_periods(48);
        GraphTiming *cached=observing;
        const unsigned short_bit=1u<<DMA48_8;
        cached->budget=short_bit | (1u<<DMA48_16) | (1u<<DMA48_32) | (1u<<DMA48_64);
        cached->faults=0;
        assert(park_preset_audio()==DMA48_8);
        FxSetup recalled=fx_live;
        // A qualified long period can have a higher live peak than the
        // synthetic trial. Returning from a different preset should not
        // repeat the entire trial just because that peak exceeds 90%.
        {
            GraphTiming saved=*cached;
            unsigned bit=1u<<DMA48_64;
            cached->budget=~bit;
            cached->probe_failed=cached->faults=0;
            cached->window[DMA48_64]=32000;
            cached->demand[DMA48_64]=30400;
            cached->clean[DMA48_64]=cached->paired[DMA48_64]=SHORT_PROVEN_BLOCKS;
            cached->last_good=cached->qualified=bit;
            assert(plan_graph(&recalled,0,-1,90).mode<0);
            recall_probing=1;
            assert(plan_graph(&recalled,0,-1,90).mode==DMA48_64);
            cached->qualified=0;
            assert(plan_graph(&recalled,0,-1,90).mode<0);
            cached->qualified=bit;
            cached->last_good=0;
            assert(plan_graph(&recalled,0,-1,90).mode<0);
            cached->last_good=bit;
            cached->probe_failed=bit;
            assert(plan_graph(&recalled,0,-1,90).mode<0);
            cached->probe_failed=0;
            --cached->clean[DMA48_64];
            assert(plan_graph(&recalled,0,-1,90).mode<0);
            ++cached->clean[DMA48_64];
            cached->demand[DMA48_64]=31361;
            assert(plan_graph(&recalled,0,-1,90).mode<0);
            cached->demand[DMA48_64]=30400;
            cached->faults=bit;
            assert(plan_graph(&recalled,0,-1,90).mode<0);
            cached->faults=0;
            cached->budget|=bit;
            assert(plan_graph(&recalled,0,-1,90).mode<0);
            recall_probing=0;
            *cached=saved;
        }
        assert(!fx_publish(&recalled));
        mode_is(128);
        assert(dma_recovery.pending);
        run_periods(48);
        clock_ticks+=TOPOLOGY_SETTLE_TICKS;
        next_event=clock_ticks+period;
        adaptive_service();
        mode_is(8);
        assert(!(cached->budget&short_bit) && (cached->budget&(1u<<DMA48_32)));
        // A service reservation can hold the larger epoch with no live
        // promotion. Releasing it must give MINIMAL a fresh check.
        cached->budget &= ~(1u<<DMA48_16); // independent clean stream
        assert(!set_latency(DMA48_16,80));
        fixed_mode=-1;
        run_periods(48);
        assert(set_interface(UAC_AS_IF,1)==0x48);
        adaptive_service();
        assert(adaptive_services==LOAD_IN);
        assert(set_interface(UAC_AS_IF,0)==0x48);
        adaptive_service();
        assert(!adaptive_services && dma_recovery.pending);
        run_periods(48);
        dma_recovery.peak=1; // nonempty but integer percentage rounds to zero
        clock_ticks+=TOPOLOGY_SETTLE_TICKS;
        next_event=clock_ticks+period;
        adaptive_service();
        mode_is(8);
        // A new synchronous MINIMAL recall starts provisionally. The
        // bank pair alone must not qualify this key for a later return.
        {
            GraphTiming saved=*cached;
            unsigned ticks=recalled.slot[0]->ticks8;
            assert(park_preset_audio()==DMA48_8);
            *cached=(GraphTiming){.key=saved.key,.used=1,.budget=0xf8 & ~short_bit};
            recalled.slot[0]->ticks8=4100;
            assert(!llp_publish(&recalled));
            mode_is(8);
            assert(cached==observing && cached->provisional==short_bit && !cached->qualified);
            assert(dma_admission.warm==PROBE_SIGNAL_FRAMES &&
                   dma_admission.blocks>=SHORT_PROVEN_BLOCKS && dma_admission.blocks<PROBE_TEST_FRAMES/8);
            run_periods(48);
            assert(!cached->provisional && cached->qualified==short_bit);
            assert(park_preset_audio()==DMA48_8);
            cached->budget|=short_bit;
            assert(!llp_publish(&recalled));
            assert(dma_admission.warm==PROBE_WARM_FRAMES && dma_admission.blocks>=PROBE_TEST_FRAMES/8);
            assert(park_preset_audio()==DMA48_8);
            cached->demand[DMA48_8]=cached->window[DMA48_8]+1;
            cached->rechecked=0;
            assert(!llp_publish(&recalled));
            assert(dma_admission.warm==PROBE_WARM_FRAMES && (cached->rechecked&short_bit));
            assert(park_preset_audio()==DMA48_8);
            unsigned ticks16=recalled.slot[0]->ticks16;
            recalled.slot[0]->ticks8=6000;
            recalled.slot[0]->ticks16=8100;
            *cached=(GraphTiming){.key=saved.key,.used=1};
            assert(!llp_publish(&recalled));
            mode_is(32);
            assert(!dma_admission.per_mode[DMA48_16] && !cached->probe_failed && dma_recovery.pending);
            run_periods(48);
            assert(cached->qualified==(1u<<DMA48_32) && park_preset_audio()==DMA48_32);
            unsigned trials=dma_admission.attempts;
            assert(!llp_publish(&recalled) && dma_admission.attempts==trials);
            mode_is(32);
            run_periods(48);
            assert(!fx_toggle(0));
            run_periods(48);
            cached->demand[DMA48_32]=cached->window[DMA48_32]*SHORT_TRIAL_PERCENT/100+1;
            assert(!live_peak_trial(cached,DMA48_32));
            cached->demand[DMA48_32]=cached->window[DMA48_32]+1;
            cached->faults|=1u<<DMA48_32;
            assert(!live_peak_trial(cached,DMA48_32));
            cached->faults&=~(1u<<DMA48_32);
            assert(live_peak_trial(cached,DMA48_32));
            assert(!fx_toggle(0));
            mode_is(64);
            assert(dma_admission.attempts==trials && dma_recovery.pending);
            assert(cached==observing && cached->demand[DMA48_32]>cached->window[DMA48_32]);
            recalled.slot[0]->ticks16=ticks16;
            recalled.slot[0]->ticks8=ticks;
            *cached=saved;
            assert(!set_latency(DMA48_8,80));
            fixed_mode=-1;
            run_periods(48);
        }
        // Force a real muted sweep. One bad pair needs a second full
        // pass, two bad pairs must prevent an automatic return.
        for (unsigned spikes=1;spikes<=2;++spikes) {
            assert(park_preset_audio()==DMA48_8);
            cached->budget=0xf8;
            cached->probe_failed=0;
            probe_spikes=spikes;
            assert(!fx_publish(&recalled));
            assert(!probe_spikes);
            if (spikes==1) {
                mode_is(8);
                assert((cached->qualified&short_bit) && !(cached->probe_failed&short_bit));
            } else {
                mode_is(16);
                assert(cached->probe_failed&short_bit);
                assert(plan_graph_for(&fx_live,0,-1,90,0,DMA_RECOVER).mode!=DMA48_8);
            }
        }
        // A quiet fixed window must not erase the full trial verdict.
        {
            GraphTiming saved=*cached;
            unsigned bit=1u<<DMA48_16;
            cached->probe_failed|=bit;
            cached->budget|=bit;
            cached->clean[DMA48_16]=0;
            fixed_mode=DMA48_16;
            run_periods(64);
            assert(cached->clean[DMA48_16]==SHORT_PROVEN_BLOCKS);
            assert(cached->probe_failed&cached->budget&bit);
            // FIXED may qualify a soft warning just below a period, not
            // a real overrun, fault, or a full negative probe.
            cached->probe_failed &= ~bit;
            for (unsigned kind=0;kind<3;++kind) {
                cached->budget|=bit;
                cached->faults=(kind==1) ? bit : 0;
                cached->clean[DMA48_16]=0;
                cached->demand[DMA48_16]=kind ? period-1 : period;
                cached->window[DMA48_16]=period;
                run_periods(64);
                assert(cached->clean[DMA48_16]==SHORT_PROVEN_BLOCKS);
                assert(!!(cached->budget&bit)==(kind!=2));
                assert(!!(cached->faults&bit)==(kind==1));
                assert(cached->demand[DMA48_16]==(kind ? period-1 : period));
            }
            fixed_mode=-1;
            *cached=saved;
        }
        // Rechecking a parked graph must not provoke another known
        // short failure. The selected size still needs a fresh trial.
        cached->budget=0xf8;
        assert(park_preset_audio()==DMA48_16);
        unsigned previous_trials=dma_admission.attempts;
        assert(!fx_publish(&recalled));
        assert(dma_admission.attempts==previous_trials+1);
        assert(!dma_admission.per_mode[DMA48_8]);
        assert(dma_admission.per_mode[DMA48_16]==PROBE_ACCEPTED);
        mode_is(16);
        // A live failure that already bounced back to 16 must remain
        // guarded across a same-key recall, until real relief arrives.
        cached->probe_failed=0;
        dma_recovery.fingerprint=cached->key.parameters;
        dma_recovery.retry_from=16;
        dma_recovery.failed_load=55;
        assert(park_preset_audio()==DMA48_16 && !fx_publish(&recalled));
        assert(dma_recovery.pending && dma_recovery.retry_from==16);
        run_periods(48);
        dma_recovery.peak=period/2;
        clock_ticks+=TOPOLOGY_SETTLE_TICKS;
        next_event=clock_ticks+period;
        adaptive_service();
        mode_is(16);
        assert(!strcmp(dma_recovery.blocked,"Load repeated"));
        dma_recovery.peak=period/4;
        clock_ticks+=TOPOLOGY_SETTLE_TICKS<<dma_recovery.backoff;
        next_event=clock_ticks+period;
        adaptive_service();
        mode_is(8);
        // A service or role change must never borrow a timing veto. Churn
        // through two full rotations, including the USB baseline slot.
        GraphTiming *live=observing;
        GraphKey key=live->key;
        key.radio=1;
        GraphTiming *radio=timing_for(&key);
        assert(radio!=live && !radio->probe_failed);
        radio->probe_failed=short_bit;
        key.services=LOAD_OUT;
        usb_baseline=timing_for(&key);
        assert(usb_baseline!=radio && !usb_baseline->probe_failed);
        for (unsigned i=0;i<2*sizeof timings/sizeof *timings;++i) {
            ++key.parameters;
            GraphTiming *fresh=timing_for(&key);
            assert(fresh!=live && !fresh->probe_failed && !fresh->budget && !fresh->faults);
            fresh->probe_failed=short_bit;
        }
        assert(!usb_baseline && find_timing(&live->key)==live);
        // A 110% witness is within the provisional allowance. Even when
        // quiet now, an unpinned recall must qualify it before publication.
        assert(park_preset_audio()==DMA48_8);
        live->faults=live->budget=live->probe_failed=0;
        live->paired[DMA48_8]=SHORT_PROVEN_BLOCKS;
        live->window[DMA48_8]=4000;
        live->demand[DMA48_8]=4400;
        DmaDecision provisional=plan_graph(&recalled,0,-1,90);
        assert(provisional.mode==DMA48_8 && provisional.over_period);
        previous_trials=dma_admission.attempts;
        assert(!fx_publish(&recalled));
        assert(dma_admission.attempts==previous_trials+1);
        assert(live->demand[DMA48_8]==4400 && live->window[DMA48_8]==4000);
        // The successful muted trial and real banks supersede that old
        // estimate. A repeat recall must not spend another 378 ms muted.
        run_periods(18000);
        assert(park_preset_audio()==DMA48_8 && !fx_publish(&recalled));
        assert(dma_admission.attempts==previous_trials+1);
        assert(live->demand[DMA48_8]==4400 && live->window[DMA48_8]==4000);
        // A previous soft budget warning at the only remaining size must
        // not strand a currently overloaded epoch. Hard vetoes still win.
        assert(!set_latency(DMA48_64,80));
        fixed_mode=-1;
        run_periods(48);
        unsigned last=1u<<DMA48_128;
        live->budget=last;
        live->probe_failed=last;
        assert(plan_graph_for(&fx_live,0,-1,90,65,DMA_PRESSURE).mode<0);
        live->probe_failed=0;
        live->faults=last;
        assert(plan_graph_for(&fx_live,0,-1,90,65,DMA_PRESSURE).mode<0);
        live->faults=0;
        assert(plan_graph_for(&fx_live,0,-1,90,65,DMA_EDIT).mode<0);
        for (unsigned j=0;j<3;++j) adaptive_observe(period+100,0,1);
        adaptive_service();
        mode_is(128);
        assert(live->budget&last);
        puts("PASS live bypass, cold and veto guards, isolated trial and cached DMA128 recovery");
        return 0;
    }
#endif
#if COMPUTE_M7
    if (argc==3 && !strcmp(argv[1],"--parallel-usb")) {
        unsigned size=read_file(argv[2],fx_transfer,sizeof fx_transfer);
        assert(!fx_install(fx_transfer,size,0,0));
        assert(!chain_split(1,0,1,1,35) && guitar_route.scratch);
        for (unsigned frames=8;frames<=16;frames*=2)
            for (unsigned rate=44100;rate<=48000;rate+=3900)
                for (unsigned io=LOAD_IN;io<=(LOAD_IN|LOAD_OUT);io+=LOAD_IN)
                    usb_dma_trial(frames,rate,io,0);
        return 0;
    }
#endif
    if (argc==3 && !strcmp(argv[1],"--usb-admission")) {
        unsigned size=read_file(argv[2],fx_transfer,sizeof fx_transfer);
        assert(!fx_install(fx_transfer,size,0,0));
        usb_admission_test();
        return 0;
    }
#ifdef TEST_REVERSE_TAILS
    if (argc==3 && !strcmp(argv[1],"--reverse-tails")) {
        test_reverse_tails(argv[2]);
        return 0;
    }
#endif
    if (argc>2 && !strcmp(argv[1],"--levels")) {
        for (int i=2;i<argc;++i) { test_wet_levels(argv[i]); test_tail_cut(argv[i]); }
        puts("PASS DMA8 stereo dry/wet, startup, ramp, boost, saturation and tail");
        return 0;
    }
#ifdef TEST_NEBEL
    assert(argc == 6);
    return test_nebelmaschine_host(argv);
#endif
#ifdef TEST_SCHWARZLOCH
    assert(argc == 6);
    return test_schwarzloch_host(argv);
#endif
#ifdef TEST_POLYHARM
    assert(argc == 6);
    return test_pitch_chain(argv);
#endif
#ifdef TEST_PITSCH
    if (argc==3 && !strcmp(argv[1],"--graph")) return test_graph(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--sequence32")) return test_sequence32(argv[2]);
    if (argc==3 && !strcmp(argv[1],"--ui-probe")) return test_ui_probe(argv[2]);
    assert(argc==2);
    return test_pitsch_host(argv[1]);
#endif
#ifdef COMPUTE_GLITSCH_TEST
    assert(argc==5);
    return test_glitschmaschine_host(argv);
#endif
#ifdef COMPUTE_ABI14_TEST
    assert(argc==2);
    return test_extended_amp(argv[1]);
#endif
#ifdef COMPUTE_CAB_TEST
    assert(argc==5 || argc==6 || argc==7);
    return test_cab_host(argc,argv);
#endif
#ifdef TEST_AMP_CHAIN
    if (argc == 5 || argc == 6) {
        unsigned k=read_file(argv[1],fx_transfer,sizeof fx_transfer);
        mistress_size=read_file(argv[2],mistress_file,sizeof mistress_file);
        delay_size=read_file(argv[3],delay_file,sizeof delay_file);
        amp_size=read_file(argv[4],amp_file,sizeof amp_file);
        gate.enabled=1;
        assert(!set_latency(DMA48_16,80));
        assert(!fx_install(fx_transfer,k,0,0));
        assert(!fx_install(amp_file,amp_size,1,0));
        FxInstance *amp=fx_live.slot[1];
        assert(amp->process==ritmik_process);
        fx_put(amp->image,amp->value,0,3); // LEAD, channel four
        assert(!fx_install(mistress_file,mistress_size,2,0));
        amp->ticks8=80*FM1_TICKS_PER_US; // cold probe sum exceeds the nominal period
        unsigned starts=stats[DMA48_8].starts;
        spike_on_dma8=modes[DMA48_8].period_ticks;
        assert(!set_latency(-1,80));
        mode_is(8);
        assert(!spike_on_dma8 && stats[DMA48_8].starts==starts+2);
        assert(!fx_install(delay_file,delay_size,3,0) && wet.active);
        assert(requested_services() & LOAD_GATE);
        mode_is(8);
#if COMPUTE_M7
        if (argc==6) {
            if (!strcmp(argv[5],"tap")) {test_foot_holds(); return 0;}
            assert(!strcmp(argv[5],"home"));
            test_home_with_effects();
            return 0;
        }
#endif
        for (unsigned i=0;i<128;++i) {run_periods(1); run_job();}
        unsigned opened=opens;
        short_rx=1; run_periods(1); short_rx=0;
        run_periods(40);
        assert(!set_latency(-1,80) && opens==opened);
        mode_is(8);
        // A proven manual run can override even a pessimistic probe. Three
        // distinct tight callback windows must still move the graph up.
        assert(!set_latency(DMA48_8,80));
        amp->ticks8=220*FM1_TICKS_PER_US;
        run_periods(40);
        assert(!set_latency(-1,80));
        mode_is(8);
        dma_meter.block_window=period;
        dma_meter.previous_service=period-1;
        for (unsigned i=0;i<3;++i) adaptive_observe(period-1,1,0);
        adaptive_service();
        mode_is(16);
        puts("PASS Gate + KENTAUR + RITMIK LEAD + MISTRESS with and without CPU1 Delay: DMA8 trial, isolated fault, repeated pressure -> DMA16");
        return 0;
    }
#endif
    assert(argc == 4);
    unsigned k = read_file(argv[1], fx_transfer, sizeof fx_transfer);
    mistress_size = read_file(argv[2], mistress_file, sizeof mistress_file);
    delay_size = read_file(argv[3], delay_file, sizeof delay_file);
    require_drained = 1;
#if COMPUTE_M7
    int rc=test_presets(k);
    if (!rc) test_display();
    return rc;
#endif
    FxSetup empty = {0};
    assert(!fx_publish(&empty));
    assert(!fx_install(fx_transfer,k,0,0));
    usb_filter_test();
    usb_admission_test();
    usb_epoch_test();
    usb_dma_trial(8,44100,LOAD_IN|LOAD_OUT,0);
    usb_dma_trial(16,48000,LOAD_IN|LOAD_OUT,0);
    usb_dma_trial(128,48000,LOAD_IN|LOAD_OUT,0);
    assert(!fx_publish(&empty));
    assert(!fx_install(delay_file, delay_size, 0, 0));
    assert(wet.owner && wet.frames == 64 && !foreground_waits);
    mode_is(8);
    assert(!set_latency(DMA48_8,80));
    assert(set_latency(DMA48_128,80) == FX_MODE && !strcmp(adaptive_reason, "Wet block limit"));
    no_events = 1; // Drive every IRQ slice explicitly on the sample timeline below.
    FxInstance *delay = wet.owner;
    fx_put(delay->image,delay->value,0,20);
    fx_put(delay->image,delay->value,1,80);
    fx_put(delay->image,delay->value,2,100);
    Master unity = {.gain = GAIN_ONE};
    int first = -1;
    uint8_t params[16];
    memcpy(params, delay->value, sizeof params);
    // Remove the route before the first echo. Its captured input and feedback
    // must still match the synchronous module, including stereo isolation.
    for (int t = 0; t < 6000; t += 8) {
        if (t == 136) {
            assert(!fx_serial(mistress_file,mistress_size));
            assert(fx_live.slot[0] != delay && wet.owner == delay && !wet.active);
        }
        int32_t input[16] = {0}, output[16], ref[16];
        if (!t) input[0] = 1048576;
        memcpy(ref,input,sizeof ref);
        sync_delay(reference_state, params, ref, 8);
        m3_transfer(&unity,input,output,16);
        for (unsigned i = 0; i < 16; ++i) {
            assert(abs(output[i]-ref[i]) <= 1);
            if (t && first < 0 && output[i]) first = t+i/2;
        }
        if (!t) assert(output[0] == input[0]);
        run_job();
    }
    assert(first == 961 && completed > 80 && wet.owner == delay && !wet.active);
    assert(!foreground_waits && !wet.misses);
    assert(!fx_publish(&empty));
    assert(!fx_install(delay_file,delay_size,2,0) && wet.owner == delay);
    // A competing DSP job occupies the generic core. Dry must pass on time.
    while (wet.offset) {
        int32_t zeros[16] = {0};
        m3_transfer(&unity,zeros,zeros,16);
        run_job();
    }
    assert(worker_submit(generic_job,42));
    unsigned jobs = completed;
    for (unsigned i = 0; i < 40; ++i) {
        int32_t in[16], out[16];
        for (unsigned j=0; j<16; ++j) in[j] = (int)(i*256+j);
        m3_transfer(&unity,in,out,16);
        if (i >= 16) assert(!memcmp(in,out,sizeof in));
    }
    assert(wet.misses && completed == jobs && !foreground_waits);
    run_job();
    // Hold a wet job past its playback deadline and verify that it cannot
    // write into a capture or playback bank, or emit a stale echo on recovery.
    int32_t zeros[16] = {0}, out[16];
    while (!worker_busy()) m3_transfer(&unity,zeros,out,16);
    unsigned work = wet.work, missed = wet.misses;
    int32_t snapshot[128];
    memcpy(snapshot,wet_banks[work].pcm,sizeof snapshot);
    for (unsigned i=0;i<24;++i) m3_transfer(&unity,zeros,out,16);
    assert(wet.misses > missed && !memcmp(snapshot,wet_banks[work].pcm,sizeof snapshot));
    run_job();
    for (unsigned i=0;i<300;++i) {
        m3_transfer(&unity,zeros,out,16);
        assert(!memcmp(out,zeros,sizeof out));
        run_job();
    }
    assert(!fx_publish(&empty));
    for (unsigned i=0; wet.owner && i<16000; ++i) {
        m3_transfer(&unity,zeros,out,16);
        run_job();
    }
    assert(!wet.owner && !worker_busy());
    assert(!fx_install(fx_transfer,k,0,0));
    assert(!fx_install(mistress_file,mistress_size,1,0));
    assert(!set_latency(-1,80));
    online = 0;
    assert(fx_install(delay_file,delay_size,2,0) == FX_MODE && guitar_route.count == 2);
    online = 1;
    assert(!fx_install(delay_file,delay_size,2,0));
    mode_is(8);
    unsigned headroom = adaptive_headroom;
    assert(!set_latency(DMA48_8,50) && adaptive_warning);
    assert(!strcmp(adaptive_reason,"DSP LIMIT exceeded") && fx_live.enabled == 7);
    mode_is(8);
    assert(!set_latency(-1,80) && !adaptive_warning);
    no_events = 0;
    next_event = clock_ticks + period;
    while (!worker_busy()) m3_transfer(&unity,zeros,out,16);
    int mode = store_pause_audio();
    assert(mode == DMA48_8 && !worker_busy() && foreground_waits == 1 && !running);
    store_resume_audio(mode);
    mode_is(8);
    assert(!set_latency(DMA48_16,80));
    mode_is(16);
    assert(!set_latency(DMA48_64,80));
    mode_is(64);
    for (unsigned frames=8; frames<=16; frames*=2)
        for (unsigned rate=44100; rate<=48000; rate+=3900)
            for (unsigned io=LOAD_IN; io<=(LOAD_IN|LOAD_OUT); io+=LOAD_IN)
                usb_dma_trial(frames,rate,io,1);
    printf("PASS dry DMA8, trio MINIMAL margin %u%%; 128-frame pipeline, compensated 20 ms tap at frame %d; tails, late jobs and reclaim\n",headroom,first);
}
