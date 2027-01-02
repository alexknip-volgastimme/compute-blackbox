// SPDX-License-Identifier: GPL-3.0-only
#include "wet_model.h"
#define FL_IN(a,n,lo,hi) ((a)>=(lo) && (a)<=(hi) && (n)<=(hi)-(a))
static uint8_t prior[sizeof nor],file[65536];
static void reboot(void)
{
    store_ready=0;
    assert(!store_mount());
    assert(!llp_mount());
}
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
    reboot();
}
static void profile_cache_version(void)
{
    hint_log.scope=0x12345678;
    hint_mount();
    assert(hint_available() && !hint_log.pages);
    unsigned sector=hint_log.sector,addr=store_addr(sector);
    HintPage legacy={.magic=HINT_MAGIC,.scope=hint_log.scope,.count=1,
                     .rows={{12,34,1200,2400}}};
    legacy.crc=fx_crc32((const uint8_t *)&legacy,sizeof legacy-4);
    assert(!store_program(addr,&legacy,sizeof legacy));
    hint_mount();
    assert(hint_log.pages==1 && !hint_cursor && !hints[0].crc);
    // The 0.9.8 experimental cache discounted even an over-period
    // first slice. Retire that scope without claiming the sector.
    legacy.scope=hint_log.scope^0x03000000u;
    legacy.crc=fx_crc32((const uint8_t *)&legacy,sizeof legacy-4);
    assert(!store_program(addr+256,&legacy,sizeof legacy));
    hint_mount();
    assert(hint_log.pages==2 && !hint_cursor && !hints[0].crc);
    fx_hint_push((FxHint){12,34,300,600});
    hint_log.dirty=1;
    hint_flush();
    assert(hint_log.pages==3 && !hint_log.dirty && !library.owner[sector]);
    memset(hints,0,sizeof hints);
    hint_cursor=0;
    hint_mount();
    assert(hint_cursor==1 && hints[0].t8==300 && hints[0].t16==600);
    assert(!store_erase(addr));
    hint_log=(__typeof__(hint_log)){0};
    memset(hints,0,sizeof hints);
    hint_cursor=0;
}

// Model costly first-time initialization and a later recurring peak.
static void configured_probe(void *state,const uint8_t *params,int32_t *pcm,unsigned frames)
{
    uint8_t *initialized=state;
    clock_ticks+=!*initialized ? 4800 : *initialized==1 ? 300 : 25;
    if (*initialized<2) ++*initialized;
    assert(params[LLFX_BPM]==master_bpm && pcm);
    if (frames==8) ++calls8;
    else ++calls16;
}

// Exercise the parked preset reader with a real LLFX and the modeled NOR.
// No audio epoch is necessary: counted_kentaur records the two cold probes.
static void resident_recall(unsigned n)
{
    LlpPreset p;
    llp_empty_defaults(&p);
    p.slot[0].id=p.slot[1].id=library.entries[0].id;
    p.enabled[0]=3;
    FxSetup next={0};
    unsigned missing=0;
    calls8=calls16=reads6=bytes6=0;
    assert(!llp_stage(&p,&next,&missing,NULL) && !missing && bytes6==n);
    FxInstance *a=next.slot[0], *b=next.slot[1];
    assert(a!=b && a->image==b->image && a->state!=b->state);
    // Loading the bytes must not price the factory controls. Apply the
    // same controls/tempo boundary as recall and share one configured hint.
    assert(!calls8 && !calls16 && a->profile_pending && b->profile_pending);
    llp_restore_controls(a,&p,0);
    llp_restore_controls(b,&p,1);
    fx_profile_recall(&next,NULL);
    assert(calls8==256 && calls16==128 && !a->hint_hit && b->hint_hit);
    assert(!a->profile_pending && !b->profile_pending && a->ticks8 && b->ticks16);
    a->state[0]=73;
    assert(!b->state[0]);
    fx_live=next;
    next=(FxSetup){0};
    fail_read=1;
    assert(!llp_stage(&p,&next,&missing,NULL) && !missing && bytes6==n);
    assert(next.slot[0]==a && next.slot[1]==b && a->state[0]==73);
    // Two presets can reuse the same executable and delay history with
    // different controls. A rejected candidate restores both price fields.
    FxProfileBackup old={0};
    unsigned original=fx_get(a,0),t8=a->ticks8,t16=a->ticks16;
    fx_put(a->image,a->value,0,original ? 0 : 1);
    LlfxProcess *original_process=a->process;
    a->process=configured_probe;
    fx_profile_recall(&next,&old);
    a->process=original_process;
    assert(calls8==512 && calls16==256 && !a->hint_hit && b->hint_hit);
    assert(a->state[0]==73 && a->ticks8==t8+300 && a->ticks16==t16+300);
    fx_profile_rollback(&next,&old);
    assert(a->ticks8==t8 && a->ticks16==t16 && !a->hint_hit && b->hint_hit);
    fx_profile_recall(&next,&old);
    assert(a->hint_hit && a->ticks8==t8+300 && a->state[0]==73);
    fx_put(a->image,a->value,0,original);
    fx_profile_recall(&next,&old);
    assert(a->hint_hit && a->ticks8==t8 && a->state[0]==73);
    assert(calls8==512 && calls16==256);
    // Exhaust the remaining state pool. Repricing a reused instance must
    // be optional, and even in this case rollback restores the old hint.
    uint8_t header[64]={0};
    unsigned bytes=fx_state_bytes(b->image);
    unsigned used=(unsigned)(b->state-fx_state_pool)+((bytes+15)&~15u);
    unsigned size=sizeof fx_state_pool-used;
    header[26]=size; header[27]=size>>8; header[38]=size>>16;
    FxInstance held={.image=header,.state=fx_state_pool+used};
    fx_live.slot[2]=&held;
    assert(!fx_room(&next,bytes,1));
    fx_put(a->image,a->value,0,original==2 ? 3 : 2);
    fx_profile_recall(&next,&old);
    assert(!a->hint_hit && a->ticks8==t8 && a->state[0]==73 && calls8==512);
    fx_profile_rollback(&next,&old);
    assert(a->hint_hit);
    fx_put(a->image,a->value,0,original);
    fx_live.slot[2]=NULL;
    // The verified prefix is also valid for cold sizing, including
    // duplicate slots. Checking rollback copies is a separate operation.
    assert(!llp_preflight(&p) && bytes6==n);
    assert(!llp_needs_repack(&next,0));
    fail_read=0;

    // A round trip through an empty graph may reuse code, never history.
    fx_live=next=(FxSetup){0};
    fail_read=1;
    const uint8_t *resident=a->image;
    assert(!llp_stage(&p,&next,&missing,NULL) && !missing && bytes6==n);
    assert(next.slot[0]->image==resident && !next.slot[0]->state[0]);
    assert(next.slot[1]->image==resident && next.slot[1]->state!=next.slot[0]->state);
    fx_live=next=(FxSetup){0};
    fail_read=0;
    // Simulate an idle module above a released 16-byte allocation.
    // Repack downwards even when the source overlaps the destination.
    memcpy(_llfx_banks+16,file,n);
    a->image=b->image=_llfx_banks+16;
    fail_read=1;
    assert(!llp_stage(&p,&next,&missing,NULL) && !missing && bytes6==n);
    assert(next.slot[0]->image==_llfx_banks && !memcmp(_llfx_banks,file,n));
    assert(next.slot[1]->image==_llfx_banks);
    fx_live=next=(FxSetup){0};
    fail_read=0;
    // A scratch lease may touch just the last byte of a released image.
    fx_lease((uintptr_t)resident+n-1,1,0);
    assert(!llp_resident(0));
    bytes6=0;
    assert(!llp_preflight(&p) && bytes6==n);
    assert(!llp_stage(&p,&next,&missing,NULL) && bytes6==2*n);
    a=next.slot[0];
    a->state[0]=73;
    fx_live=next;

    // Same-size valid LLFX, different version and CRC under the old entry.
    uint8_t *stored=nor+store_first_addr(0);
    uint32_t version=fx_u32(file+16)+1;
    memcpy(stored+16,&version,4);
    uint32_t crc=fx_crc32(stored,n-4);
    memcpy(stored+n-4,&crc,4);
    assert(!fx_validate(stored,n) && store_file(0,fx_transfer,NULL)==FX_DAMAGED);
    next=(FxSetup){0};
    assert(!llp_stage(&p,&next,&missing,NULL) && missing==3 && !next.slot[0]);
    memcpy(stored,file,n);
    missing=0;
    assert(!llp_stage(&p,&next,&missing,NULL) && !missing);
    stored[80]^=1;
    assert(store_file(0,NULL,a->image)==FX_DAMAGED && !llp_resident(0));
    assert(fx_stage(&next,stored,n,2,0)==FX_CRC);
    stored[80]^=1;

    // A reinstalled identical package requires a fresh NOR check, even
    // while old instances are pinned. A remount invalidates provenance too.
    unsigned id=p.slot[0].id;
    assert(!store_change(id,NULL,0,library.entries[0].generation));
    next=(FxSetup){0};
    assert(!llp_stage(&p,&next,&missing,NULL) && missing==3);
    assert(!store_change(id,file,n,0));
    missing=bytes6=0;
    assert(!llp_stage(&p,&next,&missing,NULL) && !missing && bytes6==n);
    assert(next.slot[0]==a && a->state[0]==73);
    reboot();
    assert(!llp_resident(0));
    fx_live=(FxSetup){0};

    // Recycle a verified descriptor through an uninstalled upload.
    next=(FxSetup){0};
    assert(!llp_stage(&p,&next,&missing,NULL) && llp_resident(0));
    next=(FxSetup){0};
    assert(!fx_stage(&next,file,n,0,0) && !llp_resident(0));
    calls8=calls16=0;
    unsigned bpm=master_bpm;
    fx_set_tempo(bpm+1);
    assert(!fx_stage(&next,file,n,1,0) && calls8==1024 && calls16==512);
    clock_domain=396;
    assert(!fx_stage(&next,file,n,2,0) && calls8==2048 && calls16==1024);
    clock_domain=360;
    fx_set_tempo(bpm);
    assert(!fx_stage(&next,file,n,3,0) && calls8==2048 && calls16==1024);
    puts("PASS resident identity, two states, damage, remount, upload, BPM and clock");
}

#include "storage_model.h"
static void unavailable(void)
{
    static const StoreDirectory empty;
    assert(!store_ready && directory_bank==-1 && !memcmp(&library,&empty,sizeof library));
}

static void retained_directory(void)
{
    StoreDirectory valid=library;
    unsigned before=mutations;
    memcpy(prior,nor,sizeof nor);
    for (unsigned reset=0;reset<4;++reset) {
        library=valid;
        if (reset==0) memset(&library,0,sizeof library);
        if (reset==1) memset(&library,0xff,sizeof library);
        if (reset==2) for (unsigned i=0;i<sizeof library;++i)
            ((uint8_t *)&library)[i]=(uint8_t)(i*137+59);
        store_supported=0;
        store_invalidate();
        unavailable();
        store_supported=1;
        reboot();
        assert(!memcmp(&valid,&library,sizeof valid));
    }
    // Fail on either directory, including after a valid first copy, or on a label.
    for (unsigned i=1;i<=3;++i) {
        fail_read_after=i;
        assert(store_mount()==FX_IO);
        unavailable();
        assert(!store_names[0][0] && !nam_model_banks[0] && !store_damaged[0]);
        reboot();
    }
    StoreDirectory other=valid;
    ++other.next_uid;
    other.checksum=store_checksum(&other);
    assert(store_valid(&other));
    memcpy(nor+store_addr(1-directory_bank),&other,sizeof other);
    assert(store_mount()==FX_DAMAGED);
    unavailable();
    memset(nor+store_addr(0),255,8192);
    assert(store_mount()==FX_DAMAGED);
    unavailable();
    memcpy(nor+store_addr(1),&valid,sizeof valid-4);
    assert(store_mount()==FX_DAMAGED);
    unavailable();
    memcpy(nor+store_addr(0),&valid,sizeof valid);
    reboot();
    assert(directory_bank==0 && !memcmp(&valid,&library,sizeof valid));
    memcpy(nor,prior,sizeof nor);
    reboot();
    assert(before==mutations);
    puts("PASS cold, stale and poisoned NOINIT, unsupported NOR, split/torn directories and read failures");
}
static unsigned peer_generation=1;
static int bt_editor_owns(uint32_t generation) { return generation==peer_generation; }
#include "../firmware/usb/library_transfer.h"

static void maintenance_reads(LlpPreset p)
{
    provision();
    assert(!bank_replace(0,&p,0) && !bank_replace(1,&p,0));
    assert(!bank_edit(BANK_CREATE,1,(const uint8_t *)"Stage",5,0));
    assert(!bank_focus(1) && !bank_replace(0,&p,0) && !bank_replace(1,&p,0) && !bank_focus(0));
    assert(!set_latency(DMA48_16,80));
    if (amp_state!=AMP_READY) model_cold_output(50);
    master_set(&master,50);
    run_periods(16);
    assert(master.gain && amp_state==AMP_READY);
    unsigned mode=active_mode,faults=dma.stats->faults;
    usb.config=1;
    usb.suspended=0;
    uint8_t control[7]={ED_MAINTENANCE,7};
    assert(store_service(control,sizeof control+7) && !storage_ack[7]);
    assert(master.maintenance && master.gain && !master.target);
    uint8_t read[20]={ED_BANK,1,0,0,0,0,0,BANK_READ};
    ota_wr32(read+9,editor_revision());
    for (unsigned bank=0;bank<2;++bank) {
        read[8]=bank;
        ota_wr32(read+13,library.bank[bank].uid);
        for (unsigned row=0;row<2;++row) {
            read[17]=row;
            assert(store_service(read,sizeof read+7) && !storage_ack[7] && storage_ack[8]==row);
            unsigned transfers=dma.stats->transfers;
            run_periods(16);
            assert(active_mode==(int)mode && amp_state==AMP_READY && dma.stats->transfers>transfers);
            assert(!master.gain && !master.target && !master.remaining);
            assert(dma.stats->faults==faults);
        }
    }
    master_set(&master,63);
    assert(master.position==63 && !master.target);
    control[5]=1;
    assert(store_service(control,sizeof control+7) && !storage_ack[7]);
    assert(!master.maintenance && master.target && master.remaining==RAMP_FRAMES);
    run_periods(16);
    assert(master.gain==master.target);

    control[5]=0;
    assert(store_service(control,sizeof control+7) && !storage_ack[7]);
    read[17]=99;
    assert(store_service(read,sizeof read+7) && storage_ack[7]==FX_BOUNDS);
    assert(!master.maintenance && master.target);
    assert(store_service(control,sizeof control+7) && !storage_ack[7]);
    usb_ms+=MAINTENANCE_IDLE_MS;
    maintenance_service();
    assert(!master.maintenance && master.target);
    assert(store_service(control,sizeof control+7) && !storage_ack[7]);
    usb.suspended=1;
    maintenance_service();
    assert(!master.maintenance && master.target);
    usb.suspended=0;
    assert(store_service(control,sizeof control+7) && !storage_ack[7]);
    assert(maintenance_exchange(control,sizeof control,MAINTENANCE_BLE,1)==20);
    control[5]=1;
    assert(!maintenance_exchange(control,sizeof control,MAINTENANCE_BLE,1) && master.maintenance);
    master_set(&master,0);
    assert(store_service(control,sizeof control+7) && !storage_ack[7]);
    run_periods(16);
    assert(!master.position && !master.maintenance && !master.gain && !master.target);
    master_set(&master,50);
    run_periods(16);
    control[5]=0;
    assert(store_service(control,sizeof control+7) && !storage_ack[7]);
    ++usb.resets;
    maintenance_service();
    assert(!master.maintenance && master.target);
    assert(store_service(control,sizeof control+7) && !storage_ack[7]);
    usb_ms=maintenance.started+MAINTENANCE_MAX_MS;
    maintenance.touched=usb_ms;
    maintenance_service();
    assert(!master.maintenance && master.target);
    stop_audio();
    puts("PASS maintenance Master fades, multiple banks, live DMA, read error, USB disconnect, idle/maximum timeout and logical mute");
}

static void competing_clients(LlpPreset p)
{
    provision();
    usb.config=1;
    assert(!llp_boot() && !store_mount());
    uint8_t open[]={FX_BEGIN,1,0,0,0,225,4,0,0}; // one 1249-byte row
    uint8_t data[1249]={31},write[7+63]={FX_WRITE,1};
    uint8_t commit[25]={ED_BANK_IMPORT,1,0,0,0,225,4,BANK_IMPORT,1};
    uint8_t reply[STORE_REPLY_BYTES];
    memcpy(data+1,&p,sizeof p);
    ota_wr32(commit+9,editor_revision());
    ota_wr32(commit+17,fx_crc32(data,sizeof data));
    memcpy(commit+21,"Live",4);
    unsigned before=mutations;
    assert(wireless_library_request(open,sizeof open,peer_generation,0)==18);
    assert(!wireless_library_request(open,sizeof open,peer_generation,1));
    assert(usb_transfer_request(open)==20 && usb_transfer_request(commit)==20);
    ++peer_generation;
    assert(!transfer_active());
    assert(!usb_transfer_request(open));
    assert(store_dispatch(open,sizeof open,reply)==8 && !reply[7]);
    assert(wireless_library_request(open,sizeof open,peer_generation,1)==20);
    usb_ms+=TRANSFER_TIMEOUT;
    assert(!wireless_library_request(open,sizeof open,peer_generation,1));
    assert(wireless_library_request(commit,sizeof commit,peer_generation,1)==FX_ORDER);
    for (unsigned off=0;off<sizeof data;off+=63) {
        unsigned n=sizeof data-off>63 ? 63 : sizeof data-off;
        write[5]=off; write[6]=off>>8;
        memcpy(write+7,data+off,n);
        assert(!wireless_library_request(write,7+n,peer_generation,1));
        assert(!wireless_library_request(write,7+n,peer_generation,1));
    }
    assert(usb_transfer_request(commit)==20 && mutations==before);
    assert(!wireless_library_request(commit,sizeof commit,peer_generation,1));
    before=mutations;
    assert(wireless_library_request(commit,sizeof commit,peer_generation,1)==FX_ORDER);
    assert(mutations==before);
    reboot();
    assert(!bank_focus(1) && bank_counts[1]==1 && !llp_cache(31));
    assert(!memcmp(&llp_bank,&p,sizeof p));
    puts("PASS BLE import, authorization, duplicate chunks, stale replay and competing USB client");
}
static unsigned cuts;
static void check_cut(unsigned slot,LlpPreset p)
{
    memcpy(prior,nor,sizeof nor);
    unsigned start=mutations, old=llp_exists(slot)!=0;
    LlpPreset prev;
    if (old) { assert(!llp_cache(slot)); prev=llp_bank; }
    assert(!bank_replace(slot,&p,slot));
    unsigned commands=mutations-start;
    for (unsigned j=1;j<=commands;++j) for (unsigned k=0;k<7;++k) {
        memcpy(nor,prior,sizeof nor);
        reboot();
        cut_at=mutations+j;
        prefix_cut=k==4 ? 160 : k==5 ? 192 : k==6 ? 255 : 0;
        fraction=k<4 ? k : 3;
        assert(bank_replace(slot,&p,slot));
        prefix_cut=cut_at=0;
        ++cuts;
        reboot();
        if (llp_exists(slot)) {
            assert(!llp_cache(slot));
            assert(!memcmp(&llp_bank,&p,sizeof p) || (old && !memcmp(&llp_bank,&prev,sizeof p)));
        } else assert(!old);
    }
    memcpy(nor,prior,sizeof nor);
    reboot();
    assert(!bank_replace(slot,&p,slot));
}
static void read_cost(unsigned slot, unsigned calls, unsigned bytes)
{
    reads6=bytes6=0;
    assert(!llp_cache(slot) && reads6==calls && bytes6==bytes);
}
static void failed_checkpoint(LlpPreset p)
{
    provision();
    assert(!bank_replace(7,&p,7));
    LlpWorking w={.origin=7,.preset=p,.dirty=1,.bank=llp_sound_epoch()},saved;
    assert(!llp_work_write(&w));
    cut_at=mutations+1;
    assert(bank_edit(BANK_CREATE,1,(const uint8_t *)"bad",3,0)==FX_IO);
    cut_at=0;
    unsigned before=mutations;
    fail_read_after=2;
    assert(store_mount()==FX_IO);
    unavailable();
    assert(!llp_ready && !journal_good && llp_cached==-1);
    assert(llp_work_write(&w)==FX_IO && bank_select(7,1)==FX_IO);
    assert(!store_mount());
    assert(llp_work_write(&w)==FX_IO && bank_select(7,1)==FX_IO);
    assert(!llp_mount());
    reads6=0;
    assert(!llp_mount());
    fail_read_after=reads6;
    assert(llp_mount() && !llp_ready && !journal_good);
    assert(llp_work_write(&w)==FX_IO && bank_select(7,1)==FX_IO);
    reboot();
    assert(before==mutations && !llp_work_mount(&saved) && !memcmp(&saved,&w,sizeof w));
    puts("PASS failed directory commit, remount and final bank page keep the previous working checkpoint");
}
static void imports_and_power(LlpPreset p)
{
    provision();
    assert(!bank_replace(7,&p,7));
    LlpWorking w={.origin=7,.preset=p,.dirty=1,.bank=llp_sound_epoch()};
    assert(!llp_work_write(&w));
    const uint8_t name[]="Stage";
    for (unsigned j=0;j<8;++j) {
        fx_transfer[1249*j]=j*5;
        memcpy(fx_transfer+1249*j+1,&p,sizeof p);
    }
    unsigned start=mutations;
    fx_transfer[0]=5;
    assert(bank_edit(BANK_IMPORT,1,name,5,8)==FX_FORMAT && mutations==start);
    fx_transfer[0]=0;
    memcpy(prior,nor,sizeof nor);
    assert(!bank_edit(BANK_IMPORT,1,name,5,8));
    unsigned commands=mutations-start;
    for (unsigned i=1;i<=commands;++i) {
        memcpy(nor,prior,sizeof nor);
        reboot();
        cut_at=mutations+i; fraction=2;
        assert(bank_edit(BANK_IMPORT,1,name,5,8));
        cut_at=0;
        reboot();
        assert(!bank_active && llp_exists(7));
        assert((!library.bank[1].uid && !bank_counts[1]) ||
               (library.bank[1].uid==2 && bank_counts[1]==8));
    }
    memcpy(nor,prior,sizeof nor);
    reboot();
    assert(!bank_edit(BANK_IMPORT,1,name,5,8));
    assert(!llp_work_mount(&w) && w.magic && w.bank==llp_sound_epoch());
    reads6=bytes6=0;
    assert(!bank_focus(1) && bank_counts[1]==8 && store_free_sectors(&library)==143);
    assert(reads6==3 && bytes6==768);
    assert(bank_pos[0]/3==bank_pos[5]/3 && bank_pos[0]/3!=bank_pos[25]/3);
    read_cost(0,2,1504);
    read_cost(0,0,0);
    read_cost(5,2,1504);
    read_cost(25,2,1504);
    fail_read_after=2;
    assert(llp_cache(0)==FX_IO && llp_cached<0);
    read_cost(0,2,1504);
    puts("Alternate bank 3 headers 768 B, cold/same page/cross page 2 reads 1504 B, cached 0 B");
    for (unsigned i=0;i<8;++i) assert(llp_exists(5*i) && !llp_cache(5*i));
    assert(bank_edit(BANK_DELETE,1,NULL,0,0));
    assert(!bank_focus(0));
    assert(!bank_edit(BANK_DELETE,1,NULL,0,0));
    assert(!bank_edit(BANK_CREATE,1,name,5,0));
    reboot();
    assert(library.bank[1].uid==3 && !bank_counts[1] && store_free_sectors(&library)==146);
    assert(!bank_edit(BANK_RENAME,1,(const uint8_t *)"Gig",3,0));
    assert(!llp_work_mount(&w) && w.magic && w.bank==llp_sound_epoch());
    fail_read_after=1;
    assert(llp_mount()==FX_IO);
    reboot();
    memcpy(prior,nor,sizeof nor);
    start=mutations;
    assert(!bank_reset());
    unsigned reset=mutations-start;
    for (unsigned i=1;i<=reset;++i) {
        memcpy(nor,prior,sizeof nor);
        reboot();
        cut_at=mutations+i; fraction=2;
        assert(bank_reset());
        cut_at=0;
        reboot();
        assert(!llp_work_mount(&w));
        if (library.bank[1].uid) assert(llp_exists(7) && w.magic && w.bank==llp_sound_epoch());
        else assert(!llp_exists(7) && (!w.magic || w.bank!=llp_sound_epoch()));
    }
    printf("Import %u cuts, reset %u, UID, checkpoint, duplicate, read failure PASS\n",commands,reset);
}

static void stress(LlpPreset p)
{
    provision();
    for (unsigned i=0;i<5;++i) assert(!bank_replace(i,&p,i));
    memset(wear,0,sizeof wear);
    unsigned start=mutations;
    for (unsigned j=0;j<10000;++j) {
        p.scene=j&3;
        assert(!bank_replace(0,&p,0));
        if (!(j%137)) {
            reboot();
            assert(!llp_cache(0) && llp_bank.scene==p.scene);
        }
    }
    unsigned high=0,sum=0,used=0;
    for (unsigned s=0;s<256;++s) if (wear[s]) {
        ++used;sum+=wear[s];
        if (wear[s]>high) high=wear[s];
        if (getenv("WEAR")) printf("wear,%02x,%u\n",s,wear[s]);
    }
    assert(high<160 && used>100 && sum<10200);
    printf("10000 hot saves, erases %u, programs %u, sectors %u, max %u, directories %u/%u\n",
        sum,mutations-start-sum,used,high,wear[191],wear[192]);
    unsigned revision=library.revision;
    for (unsigned i=0;i<1000;++i) assert(!bank_select(i%5,i%4));
    reboot();
    assert(llp_selected==4 && llp_last_scene(4)==3 && revision==library.revision);
    // Populate all free page owners with synthetic, size-valid full extents.
    // No module is recalled from these dummy extents.
    StoreDirectory d=library;
    unsigned k=0;
    for (unsigned s=2;s<STORE_SECTORS;++s) if (!d.owner[s]) {
        StoreEntry *e=d.entries+k;
        e->generation=1; e->id=k+1; e->version=1;
        d.owner[s]=k+1;
        e->size+=3840;
        if (e->size+3840>FX_CAPACITY) ++k;
    }
    ++d.revision;
    assert(!store_commit(&d) && !store_free_sectors(&library));
    assert(bank_replace(5,&p,5)==FX_OK && bank_replace(6,&p,6)==FX_FULL);
    llp_cached=-1;
    read_cost(0,2,1504);
    for (unsigned i=0;i<128;++i) assert(!bank_replace(1,&p,1));
    assert(!store_free_sectors(&library) && library.revision==d.revision);
    puts("1000 selection deltas, 128 full-store rewrites, full growth refused");
}

static unsigned object_faults(unsigned id,unsigned size,unsigned kind,unsigned generation)
{
    StoreDirectory before=library;
    memcpy(prior,nor,sizeof nor);
    unsigned start=mutations;
    assert(!store_change_kind(id,size ? file : NULL,size,generation,kind));
    unsigned commands=mutations-start;
    StoreDirectory after=library;
    static uint8_t expected[sizeof nor];
    memcpy(expected,nor,sizeof nor);
    for (unsigned j=1;j<=commands;++j) for (fraction=0;fraction<4;++fraction) {
        memcpy(nor,prior,sizeof nor);
        reboot();
        cut_at=mutations+j;
        assert(store_change_kind(id,size ? file : NULL,size,generation,kind)==FX_IO);
        cut_at=0;
        reboot();
        int committed=!memcmp(&library,&after,sizeof library);
        assert(committed || !memcmp(&library,&before,sizeof library));
        const uint8_t *state=committed ? expected : prior;
        for (unsigned s=2;s<STORE_SECTORS;++s) if (library.owner[s]) {
            unsigned off=store_addr(s);
            assert(!memcmp(state+off,nor+off,M6_SECTOR));
        }
    }
    memcpy(nor,expected,sizeof nor);
    reboot();
    return commands*4;
}

#define SQUASH_FIXTURE "archive/llfx/legacy/pedal-effects-v1/squash.llfx"
static void objects(void)
{
    provision();
    const char *paths[]={"web/modules/pedal-effects-v1/KENTAUR.llfx",
                         "web/modules/pedal-effects-v1/NAM-DUAL.llfx",
                         "web/modules/pedal-effects-v1/ir/Atlanta.llir",SQUASH_FIXTURE};
    unsigned ops=0;
    for (unsigned i=0;i<4;++i) {
        unsigned n=read_file(paths[i],file,sizeof file);
        unsigned id=i==2 ? fx_u16(file+6)+1u : fx_u32(file+12);
        ops+=object_faults(id,n,i==2 ? STORE_IR : STORE_FX,0);
        assert(!store_file(i,fx_transfer,NULL) && !memcmp(fx_transfer,file,n));
    }
    for (unsigned i=0;i<4;++i) {
        StoreEntry e=library.entries[i];
        assert(!store_file(i,file,NULL));
        if (e.kind==STORE_FX) {
            uint32_t version=e.version+1;
            memcpy(file+16,&version,4);
            uint32_t crc=fx_crc32(file,e.size-4);
            memcpy(file+e.size-4,&crc,4);
            ops+=object_faults(e.id,e.size,e.kind,e.generation);
            e=library.entries[i];
        }
        ops+=object_faults(e.id,0,e.kind,e.generation);
    }
    assert(store_free_sectors(&library)==147);
    unsigned n=read_file(SQUASH_FIXTURE,file,sizeof file);
    for (unsigned i=0;i<144;++i) {
        uint32_t id=0x74000000+i;
        memcpy(file+12,&id,4);
        uint32_t crc=fx_crc32(file,n-4);
        memcpy(file+n-4,&crc,4);
        assert(!store_change(id,file,n,0));
    }
    reboot();
    for (unsigned i=0;i<144;++i) assert(!store_file(i,fx_transfer,NULL));
    unsigned start=mutations;
    assert(store_change(0x75000000,file,n,0)==FX_FULL && mutations==start);
    printf("LLFX, NAM, IR add/replace/delete %u cuts, 144 object remount PASS\n",ops);
}

static void recall_each_bank(LlpPreset p)
{
    provision();
    assert(!bank_edit(BANK_CREATE,1,(const uint8_t *)"Stage",5,0));
    assert(!bank_replace(1,&p,1));
    assert(!bank_select(1,1));
    assert(!bank_replace(30,&p,30));
    assert(!bank_focus(1) && !bank_select(40,0));
    assert(!bank_replace(9,&p,9));
    assert(!bank_replace(36,&p,36));
    reboot();
    assert(bank_active==1 && llp_selected==36);
    assert(!bank_focus(0) && llp_selected==30);
    assert(!bank_select(30,2));
    reboot();
    assert(!bank_active && llp_selected==30 && llp_last_scene(30)==2);
    assert(!bank_focus(1) && llp_selected==36);
    FILE *f=fopen("build/host/recall6.nor","wb");
    assert(f && fwrite(nor,1,sizeof nor,f)==sizeof nor && !fclose(f));
    puts("PASS per-bank recall after a newer selection in the other bank");
    midi_global=midi_defaults;
    midi_global.value[0]=16;
    preset_change=PRESET_AUTO_DISCARD;
    page=PLAY;
    assert(!bank_focus(0));
    midi_command(0,0,0xb00b);
    midi_command(1,0,0x0120b00b); // Other source cannot complete USB selection
    midi_command(0,0,0x0120b10b); // OMNI, other channel
    midi_command(1,0,0x09c00c);
    midi_command(0,0,0x09c10c);
    assert(!bank_active);
    midi_command(0,0,0x0120b00b);
    assert(!bank_active);
    midi_command(0,0,0x09c00c);
    assert(bank_active==1 && llp_active==9);
    midi_command(1,0,0xb00b);
    midi_command(1,0,0x20b00b);
    preset_change=PRESET_FOOT_CONFIRM;
    llp_edit.scene_color[0]^=1;
    assert(sound_changed());
    midi_command(1,0,0x05c00c); // Empty, must not interrupt a dirty sound
    assert(bank_active==1 && llp_active==9 && page!=CONFIRM_VIEW);
    llp_edit.scene_color[0]^=1;
    preset_change=PRESET_AUTO_DISCARD;
    midi_command(1,0,0x24c00c);
    assert(llp_active==36);
    midi_global.value[MIDI_BANK_NEXT]=41;
    midi_global.value[MIDI_BANK_PREV]=42;
    midi_command(1,0,0x7f29b00b);
    assert(!bank_active && llp_active==30);
    midi_command(1,0,0x7f2ab00b);
    assert(bank_active==1 && llp_active==36);
    midi_global=midi_defaults;
    assert(park_preset_audio()!=-2);
    puts("PASS USB/BLE Bank Select, OMNI isolation, direct PC, bank wrap and missing position");
}

static unsigned random_step(void)
{
    static uint32_t seed=0x6ba086;
    seed^=seed<<13;
    seed^=seed>>17;
    seed^=seed<<5;
    return seed;
}

static void boundaries(LlpPreset p)
{
    provision();
    const uint8_t name[]="Stage";
    unsigned before=mutations;
    assert(bank_edit(BANK_DELETE,0,NULL,0,0)==FX_ORDER);
    assert(bank_edit(BANK_RENAME,0,name,5,0)==FX_ORDER);
    assert(bank_edit(BANK_CREATE,1,(const uint8_t *)"DEFAULT",7,0)==FX_FORMAT);
    assert(bank_edit(BANK_CREATE,1,name,0,0)==FX_FORMAT);
    assert(bank_edit(BANK_CREATE,1,name,32,0)==FX_FORMAT);
    library.next_uid=UINT32_MAX;
    assert(bank_edit(BANK_CREATE,1,name,5,0)==FX_ORDER);
    library.revision=STORE_REV_MAX;
    assert(store_change(123,file,68,0)==FX_ORDER);
    llp_generation=UINT32_MAX-1;
    assert(bank_replace(0,&p,0)==FX_ORDER && bank_select(40,0)==FX_IO);
    assert(before==mutations);
    reboot();
    assert(!bank_edit(BANK_CREATE,1,name,5,0));
    StoreDirectory d=library;
    d.bank[1].uid=1;
    assert(!store_valid(&d));
    d=library;
    d.owner[3]=145;
    assert(!store_valid(&d));
    d=library;
    d.bank[1].mask=1;
    assert(!store_valid(&d));
    d=library;
    d.entries[0]=(StoreEntry){.id=2,.generation=1,.size=3840,.kind=3};
    d.owner[2]=1;
    assert(!store_valid(&d));
    d.entries[0].kind=STORE_FX;
    assert(store_valid(&d));
    d.entries[1]=d.entries[0];
    d.owner[3]=2;
    assert(!store_valid(&d));
    d.entries[1].id=3;
    d.entries[1].size=3841;
    assert(!store_valid(&d));
    // Both directory copies are valid before corrupting the current one.
    before=mutations;
    nor[store_addr(directory_bank)+12]^=1;
    reboot();
    assert(!library.bank[1].uid && library.revision==1);
    nor[store_addr(directory_bank)+12]^=1;
    store_ready=0;
    assert(store_mount()==FX_DAMAGED && before==mutations);
    provision();
    assert(!bank_replace(3,&p,3));
    assert(!bank_edit(BANK_CREATE,1,name,5,0));
    assert(!bank_focus(1) && !bank_replace(12,&p,12));
    before=mutations;
    nor[store_addr(bank_pages[1][0])+500]^=1;
    reboot();
    assert(!bank_focus(1) && llp_cache(12)==FX_DAMAGED);
    assert(!bank_focus(0) && !llp_cache(3) && before==mutations);
    puts("PASS UID, revision, generation, duplicate, type, length, directory and single bank damage");
}

// Keep the expected contents independent of the catalog, UID and page layout.
static void mixed(LlpPreset p)
{
    provision();
    uint8_t expected[8][40]={0},name[]="Tour 1";
    unsigned versions[32]={0},n=read_file(SQUASH_FIXTURE,file,sizeof file);
    for (unsigned b=1;b<8;++b) {
        name[5]='0'+b;
        assert(!bank_edit(BANK_CREATE,b,name,6,0));
    }
    memset(wear,0,sizeof wear);
    unsigned start=mutations,objects=0,renew=0,selections=0;
    for (unsigned i=1;i<=10000;++i) {
        unsigned b=random_step()%8,slot=random_step()%40,kind=random_step()%100;
        if (kind<24) {
            unsigned k=random_step()%32,id=0x74000000+k,generation=0;
            for (unsigned j=0;j<144;++j)
                if (library.entries[j].id==id) generation=library.entries[j].generation;
            assert(!!generation==!!versions[k]);
            if (generation && !(random_step()%3)) {
                assert(!store_change(id,NULL,0,generation));
                versions[k]=0;
            } else {
                versions[k]=i;
                memcpy(file+12,&id,4);
                memcpy(file+16,&i,4);
                uint32_t crc=fx_crc32(file,n-4);
                memcpy(file+n-4,&crc,4);
                assert(!store_change(id,file,n,generation));
            }
            ++objects;
        } else if (kind==24 && b) {
            assert(!bank_focus(0));
            unsigned current=llp_selected;
            assert(!bank_select(current,current<40 ? expected[0][current]%4 : 0));
            unsigned old=library.bank[b].uid;
            assert(!bank_edit(BANK_DELETE,b,NULL,0,0));
            name[5]='0'+b;
            assert(!bank_edit(BANK_CREATE,b,name,6,0) && library.bank[b].uid>old);
            memset(expected[b],0,40);
            ++renew;
        } else {
            assert(!bank_focus(b));
            if (kind<42) {
                unsigned s=llp_selected;
                unsigned scene=s<40 ? random_step()%4 : 0;
                assert(!bank_select(s,scene));
                if (s<40) expected[b][s]=(expected[b][s]&~3u)|scene;
                reboot();
                assert(bank_active==b && llp_selected==s);
                ++selections;
            } else if (kind<63 && expected[b][slot]) {
                assert(!bank_replace(slot,NULL,40));
                expected[b][slot]=0;
            } else {
                unsigned v=4+random_step()%100;
                p.slot[0].name_char='A'+v/4;
                p.scene=v%4;
                assert(!bank_replace(slot,&p,slot));
                expected[b][slot]=v;
            }
        }
        if (i%50) continue;
        reboot();
        unsigned seen=0;
        for (unsigned j=0;j<144;++j) if (library.entries[j].id) {
            unsigned k=library.entries[j].id-0x74000000;
            assert(k<32 && !(seen&(1u<<k)) && versions[k]==library.entries[j].version);
            seen|=1u<<k;
            assert(!store_file(j,fx_transfer,NULL) && fx_u32(fx_transfer+16)==versions[k]);
        }
        for (unsigned k=0;k<32;++k) assert(!!(seen&(1u<<k))==!!versions[k]);
        for (unsigned k=0;k<8;++k) {
            unsigned count=0;
            assert(!bank_focus(k));
            for (unsigned j=0;j<40;++j) {
                unsigned v=expected[k][j];
                assert(!!llp_exists(j)==!!v);
                if (!v) continue;
                ++count;
                assert(!llp_cache(j) && llp_bank.scene==v%4 && llp_bank.slot[0].name_char=='A'+v/4);
            }
            assert(bank_counts[k]==count);
        }
    }
    unsigned sum=0,high=0;
    for (unsigned s=0;s<256;++s) {
        if (getenv("WEAR")) printf("mixed,%02x,%u\n",s,wear[s]);
        sum+=wear[s];
        if (high<wear[s]) high=wear[s];
    }
    printf("10000 mixed, %u object ops, %u bank recreations, %u cursor remounts, %u erases, %u programs, max %u\n",
        objects,renew,selections,sum,mutations-start-sum,high);
}

static void full_banks(void)
{
    provision();
    LlpPreset p;
    llp_empty_defaults(&p);
    p.midi[0]=(LlpMapping){3,77,15,255};
    for (unsigned i=0;i<16;++i) {
        p.slot[i].id=0x78900000+i;
        p.slot[i].count=255;
        memcpy(p.slot[i].reserved,"Y4",2);
        memset(p.slot[i].parameter,i+1,16);
        memset(p.extra[i],i+17,48);
    }
    for (unsigned b=0;b<8;++b) {
        uint8_t name[]={'B','0'+b};
        if (b) assert(!bank_edit(BANK_CREATE,b,name,2,0));
        assert(!bank_focus(b));
        for (unsigned k=0;k<40;++k) {
            p.extra[15][47]=k+b;
            assert(!bank_replace(k,&p,k));
        }
    }
    reboot();
    assert(store_free_sectors(&library)==147-8*14);
    for (unsigned b=0;b<8;++b) {
        assert(bank_mask(library.bank+b)==16383 && !bank_focus(b));
        for (unsigned k=0;k<40;++k) {
            p.extra[15][47]=k+b;
            assert(!llp_cache(k) && !memcmp(&llp_bank,&p,sizeof p));
        }
    }
    puts("PASS 8 x 40 presets, 16 opaque snapshots, stable bit 511");
}

static int resume_model(void)
{
    // Slot 25 is a cache miss during a library export on the live graph.
    LlpPreset p;
    llp_empty_defaults(&p);
    assert(!bank_replace(24,&p,24));
    llp_cached=-1;
    unsigned n=read_file("web/modules/pedal-effects-v1/KENTAUR.llfx",fx_transfer,sizeof fx_transfer);
    assert(!fx_publish(&fx_live));
    assert(!fx_install(fx_transfer,n,0,0));
    FxInstance *live=fx_live.slot[0];
    unsigned mask=fx_live.enabled;
    assert(live && mask && fixed_mode<0);
    master.position=56;
    model_cold_output(56);
    run_periods(20);
    unsigned start=opens, warm=warm_resumes;
    uint8_t read[13]={STORAGE_PRESET,1,0,0,0,24,0},out[128];
    memcpy(read+7,&llp_generation,4);
    assert(!llp_exchange(read,sizeof read,out,&n) && n==128);
    assert(warm_resumes==warm+1 && opens==start && amp && running);
    assert(fx_live.slot[0]==live && fx_live.enabled==mask);

    // Drive the actual post-Flash state machine at its upper size.
    assert(store_pause_audio()>=0);
    assert(store_resume_audio(DMA48_128));
    assert(store_pause_audio()==DMA48_128);
    lose_cold_tx=3;
    assert(!store_resume_audio(DMA48_128) && resume_pressure);
    assert(!running && !amp && resume_mode==DMA48_128);
    adaptive_service();
    assert(running && !amp && resume_mode<0 && dma.silent_banks==3);
    assert(active_mode>=0 && active_mode!=DMA48_128 && !resume_pressure);
    assert(fx_live.slot[0]==live && fx_live.enabled==mask);
    model_cold_output(56);
    unsigned pairs=dma.stats->transfers;
    run_periods(20);
    assert(amp && master.gain && dma.stats->transfers>pairs);
    puts("PASS warm LLP export and bounded MINIMAL recovery after two DMA128 TX reclaims");

    // A split completion can lose its deadline even when its last handler
    // and both callbacks are shorter than a period. Count the pair once.
    fm1_irq_off();
    unsigned cost=simulated_ticks;
    simulated_ticks=0;
    split_irq=1;
    fm1_alnk0_irq();
    split_irq=2;
    fm1_alnk0_irq();
    unsigned base=dma_meter.last_service, misses=runtime_deadline_misses;
    unsigned calls=(dma.mode->frames+15)/16;
    assert(base<period);
    split_irq=1;
    fm1_alnk0_irq();
    assert(dma_meter.split_valid);
    simulated_ticks=(period-base+calls-1)/calls;
    reclaim=1;
    split_irq=2;
    fm1_alnk0_irq();
    simulated_ticks=cost;
    reclaim=split_irq=0;
    assert(dma_meter.last_service>=period && dma_meter.last_service<period+40);
    assert(runtime_deadline_misses==misses+1 && !dma_meter.consecutive);
    puts("PASS split pair deadline at first IRQ, single strike on TX reclaim");
    assert(dma_meter.late_count==1 && !adaptive_pending);
    // No advancement from budget-only excursions, no cross-window carry.
    dma_meter.previous_service=period-1;
    dma_meter.block_window=period;
    adaptive_observe(period-1,1,0);
    assert(dma_meter.late_count==1 && !adaptive_pending);
    dma.stats->transfers+=4*48000/dma.mode->frames+1;
    adaptive_late_pair(period+1);
    assert(dma_meter.late_count==1);
    // At 0, 3, 5, 6 seconds the oldest witness expires at 5. The pair
    // at 3 must still participate in the rolling 3, 5, 6 window.
    for (unsigned i=0;i<3;++i) {
        clean_blocks=0;
        strikes=i==2 ? 3 : 0; // the foreground already consumed a warning
        dma.stats->transfers+=(3-i)*48000/dma.mode->frames;
        adaptive_late_pair(period+1);
        adaptive_observe(period+1,0,1);
        assert(!!(adaptive_pending&DMA_FAULT_PENDING)==(i==2));
    }
    assert(observing->faults&(1u<<active_mode));
    assert(observing->demand[active_mode]>=period);
    puts("PASS sparse completed overruns, expiry and retained peak");
    // Discard the intentionally skewed TX bank from the reclaim injection.
    reset_audio_epoch(active_mode);
    banks=0;
    split_irq=1;
    fm1_alnk0_irq();
    assert(dma_meter.split_valid && !dma_meter.late_count);
    unsigned old_since=dma.since, completed=dma.stats->transfers;
    simulated_ticks=period/calls+1;
    split_irq=3;
    fm1_alnk0_irq();
    assert(dma.since!=old_since && dma.stats->transfers==completed+1);
    assert(dma_meter.late_count==1 && runtime_deadline_misses==misses+5);
    puts("PASS completed late TX with following RX in same dispatch");
    return 0;
}

static void color_roundtrip(void)
{
    llp_empty_defaults(&llp_edit);
    llp_edit.scene_color[1]=0x1234;
    llp_active=LLP_TEMP;
    for (unsigned color=0;color<PRESET_COLORS;++color) {
        uint8_t save_as[]={color,color,'A'+color};
        assert(!editor_action(ED_SAVE_AS,save_as,sizeof save_as));
        uint8_t edit[]={color^8};
        assert(!editor_action(ED_PRESET_COLOR,edit,sizeof edit));
        assert(preset_color(&llp_edit)==(color^8));
        edit[0]=color;
        assert(!editor_action(ED_PRESET_COLOR,edit,sizeof edit) && !llp_save(color,0));
    }
    assert(park_preset_audio()!=-2);
    reboot();
    for (unsigned color=0;color<PRESET_COLORS;++color) {
        assert(!llp_apply(color));
        assert(preset_color(&llp_edit)==color && llp_edit.scene_color[1]==0x1234);
        assert(llp_groups[color/8].color[color%8]==color);
    }

    uint8_t cmd[20]={ED_BANK,1,0,0,0,0,0,BANK_READ};
    ota_wr32(cmd+9,editor_revision());
    ota_wr32(cmd+13,library.bank[0].uid);
    for (unsigned i=0;i<PRESET_COLORS;++i) {
        cmd[17]=i;
        for (unsigned extended=0;extended<2;++extended) {
            uint8_t bank_row[BANK_RECORD];
            for (unsigned off=0;off<BANK_RECORD;off+=128) {
                unsigned n=0;
                cmd[18]=off;cmd[19]=(off>>8)|(extended ? 128 : 0);
                assert(!bank_exchange(cmd,sizeof cmd,bank_row+off,&n));
                assert(n==(off+128>BANK_RECORD ? BANK_RECORD-off : 128));
            }
            LlpPreset p;
            memcpy(&p,bank_row+1,sizeof p);
            unsigned slot=bank_row[0];
            assert(slot<PRESET_COLORS && preset_color(&p)==(slot&(extended ? 15 : 7)));
            assert(p.scene_color[1]==0x1234 && p.slot[0].name_char=='A'+slot);
            if (extended) memcpy(fx_transfer+i*BANK_RECORD,bank_row,sizeof bank_row);
        }
    }
    assert(park_preset_audio()!=-2);
    assert(!bank_edit(BANK_IMPORT,1,(const uint8_t *)"COLORS",6,PRESET_COLORS));
    assert(park_preset_audio()!=-2);
    reboot();
    assert(!bank_switch(1));
    assert(park_preset_audio()!=-2);
    for (unsigned color=0;color<PRESET_COLORS;++color) {
        assert(!llp_cache(color) && preset_color(&llp_bank)==color);
        assert(llp_bank.scene_color[1]==0x1234);
    }

    // Extract the same LLP through the old and opted-in wire requests.
    uint8_t req[14]={LLP_READ,1,0,0,0,15}, bytes[LLP_FILE_MAX];
    ota_wr32(req+7,llp_generation);
    for (unsigned extended=0;extended<2;++extended) {
        req[13]=extended;
        for (unsigned off=0;off<sizeof bytes;off+=LLP_CHUNK) {
            unsigned n=0;
            req[11]=off;req[12]=off>>8;
            assert(!llp_exchange(req,13+extended,bytes+off,&n));
            assert(n==(off+LLP_CHUNK>sizeof bytes ? sizeof bytes-off : LLP_CHUNK));
        }
        LlpPreset p;
        assert(!llp_decode(bytes,sizeof bytes,&p) && preset_color(&p)==(extended ? 15 : 7));
        assert(p.scene_color[1]==0x1234);
        if (extended) assert(!llp_import(16,llp_generation,&p));
    }
    assert(park_preset_audio()!=-2);
    assert(!llp_cache(16) && preset_color(&llp_bank)==15);
    LlpWorking work={.origin=16,.dirty=1,.bank=llp_sound_epoch(),.preset=llp_bank};
    assert(!llp_work_write(&work) && preset_color(&work.preset)==15);
    assert(park_preset_audio()!=-2);
    reboot();
    assert(!llp_work_mount(&work) && work.magic && work.origin==16 && work.dirty);
    assert(preset_color(&work.preset)==15 && work.preset.scene_color[1]==0x1234);
    FILE *fixture=fopen("build/host/preset-colors.nor","wb");
    assert(fixture && fwrite(nor,1,sizeof nor,fixture)==sizeof nor && !fclose(fixture));
    puts("PASS 16 preset colors, Save/Save As, recall, bank and LLP transfer, working row and remount");
}

int main(int argc,char **argv)
{
    provision();
    uint8_t seen[256]={0};
    for (unsigned i=0;i<150;++i) {
        unsigned a=store_addr(i);
        assert(a>=0x54000 && a<0xfd000 && !(a&4095) && !seen[a>>12]++ && STORE_RANGE(a,4096));
    }
    for (unsigned i=0;i<256;++i) {
        unsigned a=i*4096;
        assert(!!STORE_RANGE(a,4096)==!!seen[i]);
        assert(!!UNIFIED_WRITE_OK(a,4096)==(seen[i] || i==0x9a || i==0xa1 || i==0xa2 || (i>=0xe0 && i<0xe5)));
    }
    if (argc==2 && !strcmp(argv[1],"--resume")) return resume_model();
    if (argc==2 && !strcmp(argv[1],"--storage")) return storage_model();
    if (argc>1) {
        FILE *f=fopen(argv[1],"rb");
        assert(f && fread(nor,1,sizeof nor,f)==sizeof nor);
        fclose(f);
        reboot();
        for (unsigned b=0;b<8;++b) if (library.bank[b].uid) {
            assert(!bank_focus(b));
            for (unsigned j=0;j<40;++j) if (llp_exists(j)) assert(!llp_cache(j));
        }
        for (unsigned i=0;i<144;++i) if (library.entries[i].id) assert(!store_file(i,fx_transfer,NULL));
        printf("C remount PASS, free %u pages\n",store_free_sectors(&library)); return 0;
    }
    unsigned n=read_file("web/modules/pedal-effects-v1/KENTAUR.llfx",file,sizeof file),id=fx_u32(file+12);
    assert(!store_change_kind(id,file,n,0,STORE_FX));
    reboot();
    assert(!store_file(0,NULL,file));
    // An incompatible 0.8.9 directory can coexist with stale pages.
    StoreDirectory legacy=library;
    legacy.bank[0].version=1;
    legacy.checksum=store_checksum(&legacy);
    memcpy(nor+store_addr(0),&legacy,sizeof legacy);
    memcpy(nor+store_addr(1),&legacy,sizeof legacy);
    memset(nor+store_addr(149),0,4096);
    llp_ready=store_ready=0;
    assert(!bank_initialize());
    reboot();
    for (unsigned i=0;i<4096;++i) assert(nor[store_addr(149)+i]==255);
    assert(!store_change_kind(id,file,n,0,STORE_FX));
    reboot();
    profile_cache_version();
    resident_recall(n);
    retained_directory();
    assert(!store_change_kind(id,NULL,0,library.entries[0].generation,STORE_FX));
    reboot();
    assert(store_free_sectors(&library)==147);
    LlpPreset p;
    llp_empty_defaults(&p);
    p.slot[0].name_char='A';
    for (unsigned i=0;i<8;++i) check_cut(i*5,p);
    assert(bank_counts[0]==8 && store_free_sectors(&library)==144);
    p.slot[0].name_char='B';
    check_cut(0,p);
    assert(!bank_select(0,2));
    p.scene=3;
    assert(!bank_replace(0,&p,0));
    assert(!bank_replace(5,&p,5));
    reboot();
    assert(llp_last_scene(0)==3);
    printf("Sparse 8/40, 3 pages, %u torn commands\n",cuts);
    for (unsigned j=0;j<40;++j) assert(!bank_replace(j,&p,j));
    assert(bank_counts[0]==40 && store_free_sectors(&library)==133);
    reads6=bytes6=0;
    assert(!bank_focus(0) && reads6==14 && bytes6==3584);
    // Memory import compares dependencies with ten 128-byte requests.
    // Only the first may read NOR or interrupt audio.
    uint8_t cmd[20]={ED_BANK,1,0,0,0,0,0,BANK_READ}, chunk[128], record[BANK_RECORD];
    ota_wr32(cmd+9,editor_revision());
    ota_wr32(cmd+13,library.bank[0].uid);
    reads6=0;
    for (unsigned off=0;off<BANK_RECORD;off+=128) {
        cmd[18]=off; cmd[19]=off>>8;
        unsigned n=0;
        assert(!bank_exchange(cmd,sizeof cmd,chunk,&n) && n && n<=128 && n<=BANK_RECORD-off);
        memcpy(record+off,chunk,n);
        assert(reads6==2);
    }
    assert(record[0]<40 && !memcmp(record+1,&p,sizeof p));
    cmd[9]^=1;
    unsigned reply_size=0;
    assert(bank_exchange(cmd,sizeof cmd,chunk,&reply_size)==FX_ORDER);
    read_cost(39,2,1504);
    read_cost(39,0,0);
    for (unsigned j=0;j<40;++j) { assert(!bank_replace(j,NULL,40)); reboot(); assert(!llp_exists(j)); }
    assert(store_free_sectors(&library)==147);
    objects();
    failed_checkpoint(p);
    imports_and_power(p);
    stress(p);
    full_banks();
    mixed(p);
    recall_each_bank(p);
    boundaries(p);
    maintenance_reads(p);
    competing_clients(p);
    assert(park_preset_audio()!=-2);
    provision();
    fx_live=(FxSetup){0};
    color_roundtrip();
    puts("PASS");
}
