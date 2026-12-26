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

static void competing_clients(LlpPreset p)
{
    provision();
    usb.config=1;
    assert(!llp_boot() && !store_mount());
    uint8_t open[]={FX_BEGIN,1,0,0,0,225,2,0,0}; // one 737-byte row
    uint8_t data[737]={31},write[7+63]={FX_WRITE,1};
    uint8_t commit[25]={ED_BANK_IMPORT,1,0,0,0,225,2,BANK_IMPORT,1};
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
    unsigned versions[32]={0},n=read_file("web/modules/pedal-effects-v1/squash.llfx",file,sizeof file);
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
    retained_directory();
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
    failed_checkpoint(p);
    imports_and_power(p);
    stress(p);
    mixed(p);
    recall_each_bank(p);
    boundaries(p);
    competing_clients(p);
    puts("PASS");
}
