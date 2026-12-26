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
    for (unsigned j=0;j<40;++j) { assert(!bank_replace(j,NULL,40)); reboot(); assert(!llp_exists(j)); }
    assert(store_free_sectors(&library)==147);
    puts("PASS");
}
