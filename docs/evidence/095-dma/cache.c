// SPDX-License-Identifier: GPL-3.0-only
// Exercise the production reader, writer and profiler with the LIB6 NOR model.
#include "../../../tests/wet_model.h"
static uint8_t prior[sizeof nor],file[65536];
static void provision(void)
{
    memset(nor,255,sizeof nor);
    store_supported=1;
    active_mode=-1;
    assert(store_mount()==FX_DAMAGED);
    StoreDirectory d={.magic=STORE_MAGIC,.schema=LIB6_SCHEMA,.revision=1,.inverse=~1u,.next_uid=2,
        .bank={{.uid=1,.length=7,.version=BANK_FORMAT,.name="DEFAULT"}}};
    d.owner[149]=254;
    d.checksum=store_checksum(&d);
    memcpy(nor+store_addr(0),&d,sizeof d);
    assert(!store_mount());
    assert(!llp_mount());
}
static void mount_empty_ram(unsigned scope)
{
    memset(hints,0,sizeof hints);
    hint_cursor=0;
    memset(&hint_log,0,sizeof hint_log);
    hint_log.scope=scope;
    hint_mount();
}

int main(void)
{
    provision();
    unsigned n=read_file("web/modules/pedal-effects-v1/KENTAUR.llfx",file,sizeof file);
    mount_empty_ram(42);
    unsigned s=hint_log.sector, a=store_addr(s);
    assert(s && hint_available());
    memcpy(prior,nor,sizeof nor);
    simulated_ticks=100;
    FxSetup setup={0};
    assert(!fx_stage(&setup,file,n,0,0));
    assert(calls8==1024 && calls16==512 && hint_log.dirty==1);
    FxHint measured=hints[0];
    assert(measured.t8>=100 && measured.t16>=100);
    unsigned writes=mutations;
    active_mode=DMA48_8;
    hint_flush();
    assert(mutations==writes);
    active_mode=-1;
    hint_flush();
    hint_flush();
    assert(mutations==writes+1 && !hint_log.dirty);
    mount_empty_ram(43); // Another build or chip.
    assert(!hint_cursor);
    mount_empty_ram(42);
    assert(hint_cursor==1 && !memcmp(hints,&measured,sizeof measured));
    calls8=calls16=0;
    assert(!fx_stage(&setup,file,n,1,0) && !calls8 && !calls16);
    FxInstance *inst=setup.slot[1];
    assert(inst->state!=setup.slot[0]->state);
    unsigned bpm=master_bpm,clock=clock_domain;
    assert(fx_profile_key(inst)==measured.key);
    master_bpm=bpm+1;
    assert(fx_profile_key(inst)!=measured.key);
    master_bpm=bpm;
    clock_domain=clock==360 ? 396 : 360;
    assert(fx_profile_key(inst)!=measured.key);
    clock_domain=clock;
    assert(fx_profile_key(inst)==measured.key);
    assert(inst->hint_hit && !setup.slot[0]->hint_hit);
    // Isolate the implementation field from the independent image CRC guard.
    FxInstance revised=*inst;
    revised.image=file;
    file[16]^=1;
    assert(fx_profile_key(&revised)!=measured.key);
    file[16]^=1;
    assert(fx_profile_key(&revised)==measured.key);
    // A falsely low cost is not a permanent qualification. The graph
    // must learn a later peak, and discard that window on a key change.
    uint32_t key=fx_budget_key(inst);
    for (unsigned i=0;i<6000;++i) fx_budget_observe(inst,8,10,key);
    assert(fx_budget_cost(inst,8)==10);
    fx_budget_observe(inst,8,3700,key);
    assert(fx_budget_cost(inst,8)==3700);
    fx_put(inst->image,inst->value,0,1);
    fx_budget_observe(inst,8,10,fx_budget_key(inst));
    assert(!fx_budget_cost(inst,8));
    fx_profile_sync(inst);
    assert(calls8==1024 && calls16==512);
    inst->crc^=1;
    fx_profile_sync(inst);
    assert(calls8==2048 && calls16==1024);
    nor[a+20]^=1;
    mount_empty_ram(42);
    assert(!hint_cursor);
    fail_read=1;
    mount_empty_ram(42);
    assert(!hint_available());
    fail_read=0;
    for (unsigned i=1;i<256;++i) {
        memcpy(nor,prior,sizeof nor);
        mount_empty_ram(42);
        fx_hint_push(measured);
        hint_log.dirty=1;
        cut_at=mutations+1;
        fraction=3;
        prefix_cut=i;
        hint_flush();
        assert(!hint_available());
        mount_empty_ram(42);
        assert(!hint_cursor && !memcmp(prior,nor,a) &&
               !memcmp(prior+a+256,nor+a+256,sizeof nor-a-256));
    }
    prefix_cut=cut_at=0;
    memcpy(nor,prior,sizeof nor);
    mount_empty_ram(42);
    unsigned id=0;
    for (unsigned i=0;i<HINT_PAGES;++i) {
        for (unsigned k=0;k<HINT_BATCH;++k) fx_hint_push((FxHint){++id,1,123,246});
        hint_log.dirty=HINT_BATCH;
        hint_flush();
    }
    assert(!wear[a>>12] && hint_log.pages==15);
    mount_empty_ram(42);
    assert(wear[a>>12]==1 && hint_log.pages==3 && !hint_log.dirty);
    mount_empty_ram(42);
    for (unsigned k=0;k<HINT_COUNT;++k) assert(hints[k].crc==241+k);
    // Cross-bank recall and an independent instance use identical cold
    // controls. Preset labels, colour and restored knobs are not probe keys.
    assert(!store_change_kind(fx_u32(file+12),file,n,0,STORE_FX));
    assert(!bank_edit(BANK_CREATE,1,(const uint8_t *)"Stage",5,0));
    LlpPreset preset;
    llp_empty_defaults(&preset);
    preset.slot[0].id=fx_u32(file+12);
    preset.enabled[0]=1;
    fx_hint_push(measured);
    assert(!bank_replace(0,&preset,0));
    assert(!bank_focus(1));
    preset.slot[0].name_char='A';
    preset.scene_color[0]^=1;
    assert(!bank_replace(1,&preset,1));
    calls8=calls16=0;
    for (unsigned b=0;b<2;++b) {
        FxSetup next={0};
        unsigned missing=0;
        assert(!bank_focus(b) && !llp_cache(b));
        assert(!llp_stage(&llp_bank,&next,&missing,NULL) && !missing);
        assert(!calls8 && !calls16);
    }
    assert(!store_recycle(a) && !hint_available());
    library.owner[s]=1;
    library.owner[s]=0;
    hint_log.dirty=1;
    writes=mutations;
    hint_flush();
    assert(writes==mutations);
    memset(library.owner+2,1,sizeof library.owner-2);
    mount_empty_ram(42);
    assert(!hint_available() && !hint_cursor && mutations==writes);
    store_ready=0;
    provision();
    mount_empty_ram(42);
    fx_hint_push(measured);
    hint_log.dirty=1;
    require_drained=1;
    assert(!fx_publish(&fx_live));
    mode_is(8);
    writes=mutations;
    usb_ms=WORK_WRITE_MS-1;
    hint_idle();
    assert(!hint_log.observing);
    usb_ms=WORK_WRITE_MS+1;
    hint_idle();
    assert(hint_log.observing);
    run_periods(19000); // More than three seconds with audible input.
    hint_idle();
    assert(!llp_quiet_frames && mutations==writes);
    irq_input_level=0;
    run_periods(19000);
    assert(llp_quiet_frames>=LLP_QUIET_FRAMES);
    usb_audio.capture.enabled=1;
    hint_idle();
    assert(mutations==writes && !hint_log.observing);
    usb_audio.capture.enabled=0;
    hint_idle();
    run_periods(19000);
    hint_idle();
    mode_is(8);
    assert(mutations==writes+1 && !hint_log.dirty && llp_quiet_frames<0);
    puts("PASS idle write interval, audible veto, USB veto and quiet DMA8 resume");
    puts("PASS cold windows, hit, controls, CRC, scope, read failure, 255 cuts, compaction, reclaim and full NOR");
}
