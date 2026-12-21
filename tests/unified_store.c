// SPDX-License-Identifier: GPL-3.0-only
#include "wet_model.h"
#include "storage_model.h"
#define FL_IN(a,n,lo,hi) ((a)>=(lo) && (a)<=(hi) && (n)<=(hi)-(a))
static void put32(uint8_t *p,uint32_t v) { memcpy(p,&v,4); }

static uint8_t bytes[FX_CAPACITY], initial[sizeof nor];
static void load_object(const char *path,unsigned kind)
{
    unsigned n=read_file(path,bytes,sizeof bytes);
    unsigned id=kind==STORE_IR ? 1+fx_u16(bytes+6) : fx_u32(bytes+12);
    assert(!store_change_kind(id,bytes,n,0,kind));
    assert(!store_mount());
    for (unsigned i=0;i<STORE_SLOTS;i++) if (library.entries[i].id==id && library.entries[i].kind==kind) {
        assert(!store_damaged[i] && !store_file(i,fx_transfer,NULL) && !memcmp(bytes,fx_transfer,n));
        return;
    }
    assert(0);
}

static uint8_t expected[sizeof nor];

static unsigned cut_operation(uint32_t id,const uint8_t *file,unsigned size,unsigned generation,unsigned kind)
{
    memcpy(initial,nor,sizeof nor);
    StoreDirectory before=library;
    mutations=0;
    assert(!store_change_kind(id,file,size,generation,kind));
    assert(!store_mount());
    StoreDirectory after=library;
    memcpy(expected,nor,sizeof nor);
    unsigned commands=mutations;
    assert(commands && before.revision!=after.revision);
    for (unsigned cut=1;cut<=commands;++cut) for (fraction=0;fraction<4;++fraction) {
        memcpy(nor,initial,sizeof nor);
        assert(!store_mount());
        mutations=0;
        cut_at=cut;
        assert(store_change_kind(id,file,size,generation,kind)==FX_IO);
        assert(!store_mount());
        int committed=cut==commands && fraction==3;
        const StoreDirectory *state=committed ? &after : &before;
        const uint8_t *image=committed ? expected : initial;
        assert(!memcmp(&library,state,sizeof library));
        for (unsigned s=2;s<STORE_SECTORS;++s) if (library.owner[s]) {
            unsigned addr=store_addr(s);
            assert(!memcmp(nor+addr,image+addr,M6_SECTOR));
        }
    }
    cut_at=0;
    memcpy(nor,expected,sizeof nor);
    assert(!store_mount());
    return commands*4;
}

static int catalog_space(int argc,char **argv)
{
    memset(nor,0xff,sizeof nor);
    StoreDirectory dir={.revision=1};
    assert(!store_commit(&dir));
    unsigned lib4=0,cuts=0;
    for (int i=0;i<argc;++i) {
        unsigned n=read_file(argv[i],bytes,sizeof bytes);
        lib4+=(n+STORE_PAYLOAD-1)/STORE_PAYLOAD;
        uint32_t id=fx_u32(bytes+12);
        cuts+=cut_operation(id,bytes,n,0,STORE_FX);
        assert(!store_file(i,NULL,bytes));
    }
    unsigned lib5=STORE_SLOTS-store_free_sectors(&library);
    printf("Catalog: %d binaries, LIB4 %u, LIB5 %u sectors, saved %u B, net after reserve %u B, %u torn writes\n",
           argc,lib4,lib5,(lib4-lib5)*STORE_PAYLOAD,(lib4-lib5-STORE_RESERVE)*STORE_PAYLOAD,cuts);
    assert(cuts>=3696 && lib5<lib4);
    return 0;
}

static void make_micro_fixture(uint8_t *file,unsigned count,uint32_t module)
{
    put32(file,MICRO_MAGIC);
    put32(file+4,count);
    for (unsigned i=0;i<count;++i) {
        uint8_t *record=file+8+i*MICRO_RECORD_BYTES;
        put32(record,module);
        memcpy(record+16,"Test preset",12);
    }
    unsigned end=8+count*MICRO_RECORD_BYTES;
    put32(file+end,fx_crc32(file,end));
    assert(!micro_validate_bank(file,end+4));
}

static int near_full_micro(const char *module_path)
{
    uint8_t original[12+MICRO_RECORD_BYTES]={0};
    uint8_t expanded[12+20*MICRO_RECORD_BYTES]={0};
    memset(nor,255,sizeof nor);
    store_supported=1;
    StoreDirectory dir={.revision=1};
    assert(!store_commit(&dir));
    const unsigned size=read_file(module_path,bytes,sizeof bytes);
    const uint32_t id=fx_u32(bytes+12);
    make_micro_fixture(original,1,id);
    make_micro_fixture(expanded,20,id);
    assert(!store_change_kind(1,original,sizeof original,0,STORE_MICRO));
    assert(!store_change(id,bytes,size,0));
    unsigned shared=library.entries[0].tail_sector;
    assert(shared && library.entries[1].tail_sector==shared);
    for (unsigned i=0;store_free_sectors(&library)>STORE_RESERVE && i<STORE_SLOTS-2;++i) {
        put32(bytes+12,0x77010000+i);
        put32(bytes+size-4,fx_crc32(bytes,size-4));
        assert(!store_change(fx_u32(bytes+12),bytes,size,0));
    }
    assert(store_free_sectors(&library)==STORE_RESERVE);
    assert(read_file(module_path,bytes,sizeof bytes)==size);
    memcpy(initial,nor,sizeof nor);
    mutations=0;
    assert(store_change_kind(1,expanded,sizeof expanded,0,STORE_MICRO)==FX_FULL);
    assert(!mutations && !memcmp(nor,initial,sizeof nor));
    assert(!store_mount());
    assert(!store_file(0,fx_transfer,NULL) && !memcmp(fx_transfer,original,sizeof original));
    assert(!store_file(1,NULL,bytes));

    assert(!store_change(library.entries[2].id,NULL,0,library.entries[2].generation));
    assert(!store_change_kind(1,expanded,sizeof expanded,0,STORE_MICRO));
    assert(!store_mount() && store_free_sectors(&library)==STORE_RESERVE);
    assert(!store_file(0,fx_transfer,NULL) && !memcmp(fx_transfer,expanded,sizeof expanded));
    assert(!store_file(1,NULL,bytes));
    puts("PASS shared micro bank growth refuses without mutations and succeeds after one sector is freed");
    return 0;
}

// The slot can have a sharp transient while the physical input is silent,
// or be steady while a raw attack arrives. Poison the unused I2S high byte.
static void duck_raw_key(void)
{
    WetBank play={0};
    int32_t raw[16], slot[16];
    for (unsigned i=0;i<16;++i) {
        raw[i]=(int32_t)0xa5000000u;
        slot[i]=1000000;
        play.envelope[i/2]=LLFX_ENVELOPE_FULL*4/5;
    }
    raw_input_slice=raw;
    wet.playable=1;
    wet.levels.dry=wet.duck=1.f;
    wet.duck_target=100;
    wet.dry_attack.armed=1;
    wet_mix_duck(slot,&play,8,100);
    assert(!wet.dry_attack.remaining && abs(slot[0]-200000)<=1);
    raw[1]=(int32_t)0xa5e00000u;
    wet_mix_duck(slot,&play,8,100);
    assert(wet.dry_attack.remaining && slot[0]>40000 && abs(slot[14]-200000)<=1);
    assert(wet.dry_attack.fast<270000.f); // -2^21, sign extended before rectifying
    raw_input_slice=NULL;
    memset(&wet,0,sizeof wet);
}

int main(int argc,char **argv)
{
    if (argc==2 && !strcmp(argv[1],"--storage")) return storage_model();
    if (argc>2 && !strcmp(argv[1],"--catalog")) return catalog_space(argc-2,argv+2);
    if (argc==3 && !strcmp(argv[1],"--near-full")) return near_full_micro(argv[2]);
    assert(argc==5);
    duck_raw_key();
    store_supported=1;
    memset(nor,0xff,sizeof nor);
    assert(store_mount()==FX_DAMAGED);
    StoreDirectory dir={.revision=1};
    assert(!store_commit(&dir));
    assert(!store_mount());
    uint8_t seen[256]={0};
    for (unsigned i=0;i<146;i++) {
        unsigned a=store_addr(i);
        assert(a<sizeof nor && !(a%4096) && !seen[a>>12]++);
    }
    for (unsigned i=0;i<256;i++) {
        unsigned a=i*4096;
        int writable=seen[i] || (i>=0x90 && i<0xa3) || (i>=0xe0 && i<0xe5);
        assert((!!UNIFIED_WRITE_OK(a,4096))==writable);
        for (unsigned off=a;off<a+4096;off+=256)
            assert((!!UNIFIED_WRITE_OK(off,256))==writable);
    }
    assert(!UNIFIED_WRITE_OK(0xa4fff,2) && !UNIFIED_WRITE_OK(0xfffff000u,4096));
    load_object(argv[1],STORE_FX);
    load_object(argv[2],STORE_FX);
    load_object(argv[3],STORE_IR);
    unsigned n=read_file(argv[1],bytes,sizeof bytes);
    unsigned id=fx_u32(bytes+12),version=fx_u32(bytes+16);
    put32(bytes+16,version+1);
    put32(bytes+n-4,fx_crc32(bytes,n-4));
    assert(!fx_validate(bytes,n));
    unsigned cuts=cut_operation(id,bytes,n,0,STORE_FX);
    StoreEntry nam=library.entries[1], ir=library.entries[2];
    assert(nam.tail_sector && ir.tail_sector);
    uint8_t head[LIR_HEAD_MAX];
    assert(!store_file(2,fx_transfer,NULL) && !store_ir_head(2,head));
    unsigned head_bytes=split_ir_head_bytes(fx_u32(fx_transfer+16));
    assert(fx_u32(head+8)==head_bytes && fx_u32(head+head_bytes-4)==ir.file_crc);
    assert(!memcmp(head,fx_transfer,8) && !memcmp(head+12,fx_transfer+12,head_bytes-16));
    // Damage outside the retained prefix must still reject the object.
    unsigned tail=store_addr(ir.tail_sector)+ir.tail_offset*STORE_TAIL_ALIGN;
    nor[tail]^=1;
    assert(store_ir_head(2,head)==FX_DAMAGED);
    nor[tail]^=1;
    assert(!store_ir_head(2,head));
    // Deletion on a shared page retires only its own entry.
    cuts+=cut_operation(nam.id,NULL,0,nam.generation,STORE_FX);
    assert(!store_file(2,fx_transfer,NULL));
    unsigned nam_size=read_file(argv[2],bytes,sizeof bytes);
    cuts+=cut_operation(nam.id,bytes,nam_size,0,STORE_FX);
    unsigned slot=1;
    put32(bytes+16,fx_u32(bytes+16)+1);
    put32(bytes+nam_size-4,fx_crc32(bytes,nam_size-4));
    cuts+=cut_operation(nam.id,bytes,nam_size,0,STORE_FX);
    assert(!store_file(slot,fx_transfer,NULL) && !memcmp(fx_transfer,bytes,nam_size));
    unsigned version_after=library.entries[slot].version, newest=directory_bank;
    nor[store_addr(newest)+4]^=1;
    assert(!store_mount() && library.entries[slot].version==version_after-1);
    nor[store_addr(newest)+4]^=1;
    assert(!store_mount() && library.entries[slot].version==version_after);

    for (unsigned i=0;i<3;i++) {
        StoreEntry e=library.entries[i];
        assert(!store_change_kind(e.id,NULL,0,e.generation,e.kind));
    }
    n=read_file(argv[4],bytes,sizeof bytes);
    assert(n<=STORE_PAYLOAD/2);
    for (unsigned i=0;i<144;i++) {
        put32(bytes+12,0x77000000+i);
        put32(bytes+n-4,fx_crc32(bytes,n-4));
        assert(!store_change(fx_u32(bytes+12),bytes,n,0));
    }
    assert(!store_mount() && store_change(id,bytes,n,0)==FX_FULL);
    for (unsigned i=0;i<144;i++) {
        unsigned addr=store_first_addr(i);
        assert(fx_u32(nor+addr+12)==library.entries[i].id);
        assert(!memcmp(STORE_NAME(library.entries+i),nor+addr+40,20));
        for (unsigned p=3840;p<4096;p++) assert(nor[store_addr(i+2)+p]==255);
    }
    for (unsigned i=0;i<144;i+=2)
        assert(!store_change(library.entries[i].id,NULL,0,library.entries[i].generation));
    load_object(argv[2],STORE_FX);
    load_object(argv[3],STORE_IR);
    memset(nor,255,sizeof nor);
    dir=(StoreDirectory){.revision=1};
    assert(!store_commit(&dir));
    load_object(argv[2],STORE_FX);
    n=read_file(argv[1],bytes,sizeof bytes);
    for (unsigned i=0;i<STORE_SLOTS && store_free_sectors(&library)>STORE_RESERVE;++i) {
        put32(bytes+12,0x78000000+i);
        put32(bytes+n-4,fx_crc32(bytes,n-4));
        assert(!store_change(fx_u32(bytes+12),bytes,n,0));
    }
    assert(store_free_sectors(&library)==STORE_RESERVE);
    nam_size=read_file(argv[2],bytes,sizeof bytes);
    put32(bytes+16,fx_u32(bytes+16)+1);
    put32(bytes+nam_size-4,fx_crc32(bytes,nam_size-4));
    memcpy(initial,nor,sizeof nor);
    mutations=0;
    assert(store_change(nam.id,bytes,nam_size,0)==FX_FULL && !mutations);
    assert(!memcmp(initial,nor,sizeof nor) && !store_mount() && !store_file(0,fx_transfer,NULL));
    assert(!store_change(0x78000000,NULL,0,library.entries[1].generation));
    for (unsigned i=0;i<256;i++) if (!seen[i])
        for (unsigned n=0;n<4096;++n) assert(nor[4096*i+n]==255);
    printf("PASS LIB5: 144 objects, fragmented NAM/IR, reserve exhaustion, %u torn changes, protected sectors\n",cuts);
    return near_full_micro(argv[1]);
}
