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
        .bank={{.uid=1,.length=7,.version=1,.name="DEFAULT"}}};
    d.owner[149]=254;
    d.checksum=store_checksum(&d);
    memcpy(nor+store_addr(0),&d,sizeof d);
    reboot();
}
#include "storage_model.h"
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
static void imports_and_power(LlpPreset p)
{
    provision();
    assert(!bank_replace(7,&p,7));
    LlpWorking w={.origin=7,.preset=p,.dirty=1,.bank=llp_sound_epoch()};
    assert(!llp_work_write(&w));
    const uint8_t name[]="Stage";
    for (unsigned j=0;j<8;++j) {
        fx_transfer[737*j]=j*5;
        memcpy(fx_transfer+737*j+1,&p,sizeof p);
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
    assert(!bank_focus(1) && bank_counts[1]==8 && store_free_sectors(&library)==144);
    assert(reads6==2 && bytes6==512);
    assert(bank_pos[0]/5==bank_pos[5]/5 && bank_pos[0]/5!=bank_pos[25]/5);
    read_cost(0,2,992);
    read_cost(0,0,0);
    read_cost(5,2,992);
    read_cost(25,2,992);
    fail_read_after=2;
    assert(llp_cache(0)==FX_IO && llp_cached<0);
    read_cost(0,2,992);
    puts("Alternate bank 2 headers 512 B, cold/same page/cross page 2 reads 992 B, cached 0 B");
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
    assert(bank_replace(5,&p,5)==FX_FULL);
    llp_cached=-1;
    read_cost(0,2,992);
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

static void objects(void)
{
    provision();
    const char *names[]={"KENTAUR.llfx","NAM-DUAL.llfx","ir/Atlanta.llir","squash.llfx"};
    unsigned ops=0;
    for (unsigned i=0;i<4;++i) {
        char path[128];
        snprintf(path,sizeof path,"web/modules/pedal-effects-v1/%s",names[i]);
        unsigned n=read_file(path,file,sizeof file);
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
    unsigned n=read_file("web/modules/pedal-effects-v1/squash.llfx",file,sizeof file);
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
    assert(!store_change_kind(id,NULL,0,library.entries[0].generation,STORE_FX));
    reboot();
    assert(store_free_sectors(&library)==147);
    LlpPreset p;
    llp_empty_defaults(&p);
    p.slot[0].name_char='A';
    for (unsigned i=0;i<8;++i) check_cut(i*5,p);
    assert(bank_counts[0]==8 && store_free_sectors(&library)==145);
    p.slot[0].name_char='B';
    check_cut(0,p);
    assert(!bank_select(0,2));
    p.scene=3;
    assert(!bank_replace(0,&p,0));
    assert(!bank_replace(5,&p,5));
    reboot();
    assert(llp_last_scene(0)==3);
    printf("Sparse 8/40, 2 pages, %u torn commands\n",cuts);
    for (unsigned j=0;j<40;++j) assert(!bank_replace(j,&p,j));
    assert(bank_counts[0]==40 && store_free_sectors(&library)==139);
    reads6=bytes6=0;
    assert(!bank_focus(0) && reads6==8 && bytes6==2048);
    read_cost(39,2,992);
    read_cost(39,0,0);
    for (unsigned j=0;j<40;++j) { assert(!bank_replace(j,NULL,40)); reboot(); assert(!llp_exists(j)); }
    assert(store_free_sectors(&library)==147);
    objects();
    imports_and_power(p);
    stress(p);
    puts("PASS");
}
