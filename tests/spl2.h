// SPDX-License-Identifier: GPL-3.0-only
#include "fixtures/spl2/probe.h"

// Drive native test bindings through the production loader and dispatcher.
// A single step advances CPU0. Only run_job() lets CPU1 make progress.
static void probe_step(FxInstance *i,unsigned n,int32_t expected)
{
    int32_t pcm[32]={0},raw[32]={0};
    pcm[0]=10; pcm[1]=7;
    raw[0]=100;
    raw_input_slice=raw;
    fx_process_raw(i,pcm,n);
    raw_input_slice=NULL;
    split_solo(n);
    Head *h=(Head *)i->state;
    assert(h->peak==100 && h->value==expected);
    assert(pcm[0]==10+(i->value[0]==2 ? expected : 0));
}

static int test_spl2(const char *file)
{
    uint8_t query[]={FX_SLOT_COUNT,1,0,0,0,2,0}, reply[STORE_REPLY_BYTES];
    assert(store_dispatch(query,7,reply)==10 && !reply[7] && reply[8]==1 && reply[9]==255);
    unsigned size=read_file(file,fx_transfer,sizeof fx_transfer);
    assert(!fx_validate(fx_transfer,size));
    uint8_t *d=(uint8_t *)fx_payload(fx_transfer);
    for (unsigned at=13;at<=15;++at) {
        uint8_t old=d[at];
        d[at]=at==13 ? 9 : 0;
        ota_wr32(fx_transfer+size-4,fx_crc32(fx_transfer,size-4));
        assert(fx_validate(fx_transfer,size));
        d[at]=old;
    }
    ota_wr32(fx_transfer+size-4,fx_crc32(fx_transfer,size-4));
    assert(!fx_install(fx_transfer,size,0,0));
    FxInstance *i=fx_live.slot[0];
    Head *h=(Head *)i->state;
    no_events=1;
    assert(!spl.buffers && !spl.state);
    fx_put(i->image,i->value,0,0);
    split_service();
    probe_step(i,8,0);
    assert(!spl.state && !pending);
    fx_put(i->image,i->value,0,1);
    split_service();
    assert(spl.owner==i && !spl.buffers && spl.state_size==1120);
    unsigned waits=foreground_waits;
    for (unsigned f=0;f<192;f+=8) {
        probe_step(i,8,f>=128 ? 110 : 0);
        run_job();
    }
    assert(h->count==1 && !spl.misses && !spl.drops);
    // New mode between audio callbacks. The old reply cannot cross epochs.
    fx_put(i->image,i->value,0,2);
    probe_step(i,16,0);
    split_service();
    for (unsigned f=0;f<192;f+=16) {
        probe_step(i,16,f>=128 ? 220 : 0);
        if (f!=176) run_job();
    }
    assert(pending && h->count==1);
    // Stall the first phase beyond playback. No write to the submitted
    // capture, no stale reply, no IRQ wait and no delayed replay.
    const void *send=spl.job.resource;
    fx_put(i->image,i->value,1,42);
    for (unsigned f=0;f<320;f+=16) probe_step(i,16,f<64 ? 220 : 0);
    assert(((const Send *)send)->bias==3 && spl.params[1]==3);
    assert(spl.misses>=3 && spl.drops>=3 && foreground_waits==waits);
    uint8_t *loan=spl.state;
    split_service();
    assert(!spl.long_on && spl.state==loan && spl.job_owner==i);
    run_job();
    split_service();
    assert(!spl.state && !spl.job_owner && !spl.state_size);
    probe_step(i,8,0);
    assert(fx_get(i,0)==2);
    fx_put(i->image,i->value,0,0);
    split_service();
    fx_put(i->image,i->value,0,1);
    split_service();
    assert(spl.long_on);
    split_epoch();
    for (unsigned f=0;f<64;f+=8) probe_step(i,8,0);
    assert(h->frames==64 && pending);
    loan=spl.state;
    FxSetup empty={0};
    assert(!fx_publish_edit(&empty));
    split_service();
    assert(!spl.owner && spl.job_owner==i && spl.state==loan);
    assert(fx_reserved(&empty,2*FX_SLOTS+2)==i);
    run_job();
    split_service();
    assert(!spl.state && !spl.pending && !spl.job_owner && !spl.running);
    // A control-only variant borrows no PCM storage. Two instances share
    // immutable text, never histories or the in-progress message.
    d[12]|=128;
    ota_wr32(fx_transfer+size-4,fx_crc32(fx_transfer,size-4));
    assert(!fx_install(fx_transfer,size,0,0));
    assert(!fx_install(fx_transfer,size,1,0));
    i=fx_live.slot[0];
    FxInstance *other=fx_live.slot[1];
    assert(other->image==i->image && other->state!=i->state);
    split_service();
    assert(spl.owner==i && spl.state_size==96);
    for (unsigned f=0;f<64;f+=8) {
        probe_step(i,8,0);
        probe_step(other,8,0);
    }
    assert(pending && !spl.job.input);
    fx_put(i->image,i->value,0,0);
    split_service();
    assert(spl.owner==other && spl.job_owner==i && !spl.long_on);
    run_job();
    split_service();
    assert(spl.long_on && !spl.job_owner);
    for (unsigned f=0;f<144;f+=16) {
        probe_step(other,16,f>=128 ? 103 : 0);
        run_job();
    }
    adaptive_services|=LOAD_REAMP;
    split_service();
    assert(!spl.state && !spl.owner);
    adaptive_services&=~LOAD_REAMP;
    online=0;
    split_service();
    probe_step(other,8,0);
    assert(!spl.long_on && !spl.state && !pending);
    puts("PASS SPL2 DMA8/16, RAW head, analysis, mode switch, immutable job, stale discard and retirement");
    return 0;
}
