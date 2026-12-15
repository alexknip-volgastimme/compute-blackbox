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

int main(int argc,char **argv)
{
    if (argc==2 && !strcmp(argv[1],"--storage")) return storage_model();
    assert(argc==4);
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
    memcpy(initial,nor,sizeof nor);
    mutations=0;
    assert(!store_change(id,bytes,n,0));
    unsigned commands=mutations;
    for (cut_at=1;cut_at<=commands;cut_at++) for (fraction=0;fraction<4;fraction++) {
        memcpy(nor,initial,sizeof nor);
        assert(!store_mount());
        mutations=0;
        assert(store_change(id,bytes,n,0)==FX_IO);
        assert(!store_mount());
        assert(library.entries[0].version==version+(cut_at==commands && fraction==3));
        for (unsigned i=0;i<3;i++) assert(!store_file(i,fx_transfer,NULL));
    }
    cut_at=0;
    for (unsigned i=0;i<3;i++) {
        StoreEntry e=library.entries[i];
        assert(!store_change_kind(e.id,NULL,0,e.generation,e.kind));
    }
    assert(n<=3840);
    for (unsigned i=0;i<144;i++) {
        put32(bytes+12,0x77000000+i);
        put32(bytes+n-4,fx_crc32(bytes,n-4));
        assert(!store_change(fx_u32(bytes+12),bytes,n,0));
    }
    assert(!store_mount() && store_change(id,bytes,n,0)==FX_FULL);
    for (unsigned i=0;i<144;i++) {
        assert(!store_file(i,fx_transfer,NULL));
        assert(!memcmp(STORE_NAME(library.entries+i),fx_transfer+40,20));
        for (unsigned p=3840;p<4096;p++) assert(nor[store_addr(i+2)+p]==255);
    }
    for (unsigned i=0;i<144;i+=2)
        assert(!store_change(library.entries[i].id,NULL,0,library.entries[i].generation));
    load_object(argv[2],STORE_FX);
    load_object(argv[3],STORE_IR);
    for (unsigned i=0;i<256;i++) if (!seen[i]) assert(!memcmp(nor+4096*i,initial+4096*i,4096));
    printf("PASS LIB4: 144 objects, fragmented NAM/IR, %u torn updates, protected sectors\n",commands*4);
}
