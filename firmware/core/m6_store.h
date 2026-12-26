// SPDX-License-Identifier: GPL-3.0-only
#include "m6_layout.h"
// Keep foreground NOR transactions outside the hot audio and USB XIP code.
#if COMPUTE_UNIFIED
#define STORE_COLD __attribute__((noinline,minsize,section(".xip_cold")))
#else
#define STORE_COLD
#endif
#if COMPUTE_LIB6
enum { STORE_SECTORS=150, STORE_MAGIC=0x3642494c, STORE_PRESET_BANK=254,
       BANK_COUNT=8, LIB6_SCHEMA=0x01900601, STORE_REV_MAX=0x3fffffff };
typedef struct {
    uint32_t uid;
    uint8_t mask, length, flags, version;
    char name[32];
} BankInfo;
#elif COMPUTE_UNIFIED
enum { STORE_SECTORS=(M6_STORE_HI-M6_STORE_LO)/M6_SECTOR+74, STORE_MAGIC=0x3542494c };
#else
enum { STORE_SECTORS=(M6_STORE_HI-M6_STORE_LO)/M6_SECTOR, STORE_MAGIC=0x3242494c };
#endif
enum {
#if COMPUTE_LIB6
       STORE_SLOTS=144,
#else
       STORE_SLOTS=STORE_SECTORS-2,
#endif
       STORE_PAYLOAD = M6_SECTOR-256, LEGACY_MAGIC = 0x3646584c,
       FX_FULL = 7, FX_IO, FX_DAMAGED };
enum { STORE_FX, STORE_IR, STORE_MICRO };
typedef struct {
    uint32_t id, version;
#if COMPUTE_UNIFIED
    uint32_t generation:30, kind:2;
    uint32_t file_crc;
    uint16_t size;
    uint8_t tail_sector, tail_offset; // Offset in units of STORE_TAIL_ALIGN.
#else
    uint32_t generation, file_crc;
    uint16_t size;
    uint8_t legacy, kind;
    uint8_t name[20];
#endif
} StoreEntry;
typedef struct {
    uint32_t magic, revision, inverse;
    StoreEntry entries[STORE_SLOTS];
    uint8_t owner[STORE_SECTORS]; // Zero, one-based full-page owner, or STORE_SHARED.
#if COMPUTE_LIB6
    uint16_t reserved;
    uint32_t schema, next_uid, watermark, reset_tick;
    BankInfo bank[BANK_COUNT];
#endif
    uint32_t checksum;
} StoreDirectory;
#if COMPUTE_UNIFIED
enum { STORE_SHARED=255, STORE_RESERVE=1, STORE_TAIL_ALIGN=16 };
#if COMPUTE_LIB6
_Static_assert(sizeof(StoreEntry)==20 && sizeof(StoreDirectory)==3384,"LIB6 layout");
#else
_Static_assert(sizeof(StoreEntry)==20 && sizeof(StoreDirectory)==3044,"LIB5 layout");
#endif
_Static_assert(STORE_SHARED>(int)STORE_SECTORS && sizeof(StoreDirectory)<=STORE_PAYLOAD,"LIB5 limits");

static unsigned store_tail_bytes(const StoreEntry *e) { return e->size%STORE_PAYLOAD; }
static unsigned store_align_tail(unsigned n) { return (n+STORE_TAIL_ALIGN-1)&~(STORE_TAIL_ALIGN-1u); }
#else
_Static_assert(sizeof(StoreEntry)==40 && sizeof(StoreDirectory)==3216,"LIB2 layout");
#endif
#if COMPUTE_LIB6
static StoreDirectory library __attribute__((section(".lib6.directory"),aligned(8)));
#else
static StoreDirectory library;
#endif
static uint8_t store_damaged[STORE_SLOTS];
static int directory_bank, store_ready;
static int store_read(uint32_t addr, void *p, unsigned n);
static int store_program(uint32_t addr, const void *p, unsigned n);
static int store_erase(uint32_t addr);
static uint32_t ota_crc16(const uint8_t *p, uint32_t n, uint32_t c);

#if COMPUTE_UNIFIED
// Keep old logical indices 8..79 in place. Names are already in the
// payload. Cache them on mount (audio parked), never read NOR in the UI.
static uint8_t store_names[STORE_SLOTS][20] __attribute__((section(".panel.scratch")));
_Static_assert(STORE_SLOTS<=sizeof store_names/20,"label cache capacity");
#define STORE_NAME(e) store_names[(e)-library.entries]
#include "nam_models.h"
static unsigned store_addr(unsigned s)
{
#if COMPUTE_LIB6
    unsigned p=s<2 ? 0xbf+s : s<72 ? 0x54+s-2 : s<78 ? 0x9b+s-72 :
        s==78 ? 0xa4 : s<99 ? 0xa6+s-79 : s<129 ? 0xc1+s-99 :
        s==129 ? 0xe5 : s<137 ? 0xe7+s-130 : 0xf0+s-137;
    return p*M6_SECTOR;
#else
    const unsigned moved=(M6_STORE_LO-0x40000u)/M6_SECTOR;
    // Append extents, preserving every deployed LIB3 sector number.
    if (s>=126) return 0xa6000u+(s-126)*M6_SECTOR;
    if (s==125) return 0xa4000u;
    if (s>=123) return 0xfb000u+(s-123)*M6_SECTOR;
    if (s>=117) return 0xf0000u+(s-117)*M6_SECTOR;
    if (s==116) return 0xe5000u;
    if (s>=moved && s<80) return 0x40000u+s*M6_SECTOR;
    if (s>=80) s=s-80+moved;
    if (s<32) return 0xbf000u+s*M6_SECTOR;
    if (s<39) return 0xe7000u+(s-32)*M6_SECTOR;
    return 0xf6000u+(s-39)*M6_SECTOR;
#endif
}
#else
#define STORE_NAME(e) ((e)->name)
static unsigned store_addr(unsigned sector) { return M6_STORE_LO + sector*M6_SECTOR; }
#endif
static unsigned store_checksum(const StoreDirectory *d)
{
    return ota_crc16((const uint8_t *)d+4, sizeof *d-8, 0);
}

#if !COMPUTE_UNIFIED
// The released 971 format uses alternating pairs of sectors per module.
// Import in place. Its header occupies the first page of the selected pair.
static int store_import(void)
{
    typedef struct { uint32_t magic, gen, inverse, id, version, size, crc, seal; } OldHead;
    for (unsigned i = 0; i < 4; ++i) {
        OldHead best = {0};
        unsigned sector = 0;
        for (unsigned b = 0; b < 2; ++b) {
            OldHead h;
            unsigned s = (0x80000-M6_STORE_LO)/M6_SECTOR + i*4 + b*2;
            if (store_read(store_addr(s), &h, sizeof h)) return FX_IO;
            if (h.magic != LEGACY_MAGIC || h.gen != ~h.inverse ||
                h.seal != ota_crc16((const uint8_t *)&h+4, 24, 0) ||
                (h.id ? (!h.version || h.size < 68 || h.size > 4096) : (h.size || h.crc || h.version))) continue;
            if (!best.magic || (int32_t)(h.gen-best.gen) > 0) { best = h; sector = s; }
        }
        if (best.gen > library.revision) library.revision = best.gen;
        if (!best.id) continue;
        StoreEntry *e = &library.entries[i];
        *e = (StoreEntry){.id=best.id, .version=best.version, .generation=best.gen,
                          .file_crc=best.crc, .size=best.size, .legacy=1};
        library.owner[sector] = i+1;
        if (best.size > STORE_PAYLOAD-256) library.owner[sector+1] = i+1;
        if (store_read(store_addr(sector)+256+40, e->name, sizeof e->name)) return FX_IO;
    }
    return FX_OK;
}

#else
static STORE_COLD int store_valid(const StoreDirectory *d)
{
#if COMPUTE_LIB6
    if (!d->revision || d->revision>STORE_REV_MAX || d->schema!=LIB6_SCHEMA || d->reserved ||
        d->watermark==UINT32_MAX || d->reset_tick>d->watermark || d->bank[0].uid!=1 ||
        d->bank[0].length!=7 || memcmp(d->bank[0].name,"DEFAULT",7)) return 0;
    unsigned required=1, owned=0;
    for (unsigned i=0;i<BANK_COUNT;++i) {
        const BankInfo *b=d->bank+i;
        if (!b->uid) {
            if (b->mask || b->length || b->flags || b->version) return 0;
            continue;
        }
        if (b->uid>=d->next_uid || b->flags || b->version!=1 || !b->length || b->length>31 ||
            b->name[b->length] || b->name[0]==' ' || b->name[b->length-1]==' ') return 0;
        for (unsigned j=0;j<b->length;++j) if (b->name[j]<32 || b->name[j]>126) return 0;
        for (unsigned j=0;j<i;++j)
            if (d->bank[j].uid==b->uid || (b->length==d->bank[j].length &&
                !memcmp(b->name,d->bank[j].name,b->length))) return 0;
        for (unsigned m=b->mask;m;m>>=1) required+=m&1;
    }
#endif
    uint8_t count[STORE_SLOTS]={0}, shared[STORE_SECTORS]={0};
    if (d->owner[0] || d->owner[1]) return 0;
    for (unsigned s=2;s<STORE_SECTORS;++s) {
        unsigned owner=d->owner[s];
#if COMPUTE_LIB6
        if (owner==STORE_PRESET_BANK) { ++owned; continue; }
#endif
        if (!owner || owner==STORE_SHARED) continue;
        if (owner>STORE_SLOTS) return 0;
        ++count[owner-1];
    }
#if COMPUTE_LIB6
    if (owned!=required) return 0;
#endif
    for (unsigned i=0;i<STORE_SLOTS;++i) {
        const StoreEntry *e=d->entries+i;
        unsigned tail=store_tail_bytes(e), sector=e->tail_sector, off=e->tail_offset*STORE_TAIL_ALIGN;
        if (!e->id) {
            if (count[i] || sector || off || e->size) return 0;
            continue;
        }
#if COMPUTE_LIB6
        if (!e->generation || e->generation>d->revision) return 0;
#endif
        if (e->size<68 || e->size>FX_CAPACITY || e->kind>STORE_MICRO ||
            e->size/STORE_PAYLOAD!=count[i]) return 0;
        if (!tail) {
            if (sector || off) return 0;
        } else {
            if (sector<2 || sector>=STORE_SECTORS || d->owner[sector]!=STORE_SHARED ||
                off+store_align_tail(tail)>STORE_PAYLOAD) return 0;
            shared[sector]=1;
        }
        for (unsigned j=0;j<i;++j) {
            const StoreEntry *other=d->entries+j;
            if (e->id==other->id && e->kind==other->kind) return 0;
            if (tail && sector==other->tail_sector &&
                off<other->tail_offset*STORE_TAIL_ALIGN+store_align_tail(store_tail_bytes(other)) &&
                other->tail_offset*STORE_TAIL_ALIGN<off+store_align_tail(tail)) return 0;
        }
    }
    for (unsigned s=2;s<STORE_SECTORS;++s)
        if ((d->owner[s]==STORE_SHARED)!=shared[s]) return 0;
    return 1;
}

// A file begins at its lowest dedicated page, or in a shared page if small.
static STORE_COLD unsigned store_first_addr(unsigned slot)
{
    const StoreEntry *e=library.entries+slot;
    if (e->size<STORE_PAYLOAD) return store_addr(e->tail_sector)+e->tail_offset*STORE_TAIL_ALIGN;
    for (unsigned s=2;s<STORE_SECTORS;++s)
        if (library.owner[s]==slot+1) return store_addr(s);
    return 0;
}

static unsigned store_free_sectors(const StoreDirectory *d)
{
    unsigned free=0;
    for (unsigned s=2;s<STORE_SECTORS;++s) free+=!d->owner[s];
    return free;
}
#endif
#if COMPUTE_LIB6
// This NOLOAD object is never a source of persistent state. CPU0 owns it.
// Also discard a tentative winner when the second read or a label fails.
static void bank_invalidate(void);
static STORE_COLD void store_invalidate(void)
{
    bank_invalidate();
    store_ready=0;
    directory_bank=-1;
    memset(&library,0,sizeof library);
}

static STORE_COLD unsigned store_scan(void)
#else
static STORE_COLD unsigned store_mount(void)
#endif
{
    store_ready = 0;
    directory_bank = -1;
#if !COMPUTE_LIB6
    memset(&library, 0, sizeof library);
#endif
    memset(store_damaged, 0, sizeof store_damaged);
    for (unsigned b = 0; b < 2; ++b) {
        StoreDirectory d;
        if (store_read(store_addr(b), &d, sizeof d)) return FX_IO;
        if (d.magic != STORE_MAGIC || d.revision != ~d.inverse || d.checksum != store_checksum(&d)) continue;
#if COMPUTE_UNIFIED
        if (!store_valid(&d)) continue;
#if COMPUTE_LIB6
        if (directory_bank>=0 && library.revision==d.revision && memcmp(&d,&library,sizeof d)) return FX_DAMAGED;
#endif
#endif
        if (directory_bank < 0 || (int32_t)(d.revision-library.revision) > 0) {
            library = d;
            directory_bank = b;
        }
    }
#if COMPUTE_UNIFIED
    if (directory_bank<0) return FX_DAMAGED; // unprovisioned or torn, never autoformat
    memset(store_names,0,sizeof store_names);
    memset(nam_model_banks,0,sizeof nam_model_banks);
    for (unsigned i=0;i<STORE_SLOTS;++i) {
        const StoreEntry *e=library.entries+i;
        if (!e->id || e->kind==STORE_MICRO) continue;
        unsigned addr=store_first_addr(i);
        uint8_t header[68+6*24+7*NAM_MODEL_NAME];
        if (e->kind==STORE_FX) {
            if (store_read(addr,header,60)) return FX_IO;
            memcpy(store_names[i],header+40,20);
        } else if (store_read(addr+20,store_names[i],20)) return FX_IO;
        if (!fx_label(store_names[i],20)) {
            memcpy(store_names[i],"Damaged",8);
            store_damaged[i]=1;
        } else if (e->kind==STORE_FX && fx_nam(header)) {
            unsigned n=e->size<sizeof header ? e->size : sizeof header;
            if (store_read(addr+60,header+60,n-60)) return FX_IO;
            nam_model_update(i,header,n);
        }
    }
#else
    if (directory_bank < 0 && store_import()) return FX_IO;
#endif
    store_ready = 1;
    return FX_OK;
}

#if COMPUTE_LIB6
static STORE_COLD unsigned store_mount(void)
{
    // The first valid bank replaces every byte before any comparison.
    unsigned rc=store_scan();
    if (rc) {
        store_invalidate();
        memset(store_names,0,sizeof store_names);
        memset(nam_model_banks,0,sizeof nam_model_banks);
        memset(store_damaged,0,sizeof store_damaged);
    }
    return rc;
}
#endif

static unsigned store_verify(unsigned addr, const uint8_t *expected, unsigned n)
{
    uint8_t page[256];
    while (n) {
        unsigned count = n < sizeof page ? n : sizeof page;
        if (store_read(addr, page, count)) return FX_IO;
        if (memcmp(expected, page, count)) return FX_DAMAGED;
        addr += count;
        expected += count;
        n -= count;
    }
    return FX_OK;
}

// Directory kind zero is an executable module. Resource IDs are slot+1
// within their own namespace, so slot zero remains usable.
#if COMPUTE_M7
enum { MICRO_USERS=48, MICRO_MAGIC=0x3155504d, MICRO2_MAGIC=0x3255504d,
       MICRO_RECORD_BYTES=56, MICRO2_RECORD_BYTES=64 };
static unsigned micro_validate_record(const uint8_t *r,unsigned n)
{
    if (n!=MICRO_RECORD_BYTES && n!=MICRO2_RECORD_BYTES) return FX_FORMAT;
    int wide=n==MICRO2_RECORD_BYTES;
    if (!fx_u32(r) || (!wide && r[12]>128) || r[13]>3 || r[14]>1 || r[15]!=wide ||
        (wide && !r[12] && r[14]) || !fx_label(r+16,16)) return FX_FORMAT;
    return FX_OK;
}
static unsigned micro_validate_bank(const uint8_t *p,unsigned n)
{
    if (n<68 || n>12+MICRO_USERS*MICRO2_RECORD_BYTES) return FX_FORMAT;
    unsigned magic=fx_u32(p), count=fx_u32(p+4), offset=8;
    if ((magic!=MICRO_MAGIC && magic!=MICRO2_MAGIC) || !count || count>MICRO_USERS) return FX_FORMAT;
    for (unsigned i=0;i<count;++i) {
        if (n-4-offset<MICRO_RECORD_BYTES) return FX_FORMAT;
        unsigned width=magic==MICRO2_MAGIC && p[offset+15] ? MICRO2_RECORD_BYTES : MICRO_RECORD_BYTES;
        if (width>n-4-offset || micro_validate_record(p+offset,width)) return FX_FORMAT;
        offset+=width;
    }
    if (offset!=n-4) return FX_FORMAT;
    return fx_crc_ok(p,n) ? FX_OK : FX_CRC;
}
static unsigned lir_header(const uint8_t *p,unsigned n,unsigned *head)
{
    if (n<172 || n>LIR_MAX || memcmp(p,"LIR1",4) || fx_u16(p+4)!=1 ||
        fx_u16(p+6)>=32 || fx_u32(p+8)!=n || fx_u32(p+12)!=48000 ||
        !fx_label(p+20,20)) return FX_FORMAT;
    unsigned taps=fx_u32(p+16);
    if (!taps || taps>8192) return FX_BOUNDS;
    *head=split_ir_head_bytes(taps);
    unsigned large=taps>512 ? (taps-512+127)/128 : 0;
    return n==*head+516*large ? FX_OK : FX_BOUNDS;
}

static int lir_taps_valid(const uint8_t *p)
{
    for (unsigned i=40;i<168;i+=4)
        if ((fx_u32(p+i)&0x7fffffffu)>0x41800000u) return 0;
    return 1;
}

static unsigned lir_validate(const uint8_t *p,unsigned n)
{
    unsigned head, rc=lir_header(p,n,&head);
    if (rc) return rc;
    if (!lir_taps_valid(p)) return FX_FORMAT;
    unsigned off=168;
    while (off<n-4) {
        if (fx_u32(p+off)>0x41800000u) return FX_FORMAT;
        off+=off<head-4 ? 132 : 516;
    }
    return fx_crc_ok(p,n) ? FX_OK : FX_CRC;
}
#endif

// Walk the full extents in directory order, then the shared tail in LIB5.
static STORE_COLD unsigned store_span(unsigned slot,unsigned pos,unsigned *sector,unsigned *address)
{
    const StoreEntry *e=&library.entries[slot];
    if (pos>=e->size) return 0;
#if COMPUTE_LIB6
    if (e->size-pos<STORE_PAYLOAD) {
        *address=store_addr(e->tail_sector)+e->tail_offset*STORE_TAIL_ALIGN;
        return e->size-pos;
    }
#endif
    while (*sector<STORE_SECTORS) {
        unsigned s=(*sector)++;
        if (library.owner[s]!=slot+1) continue;
        unsigned n=STORE_PAYLOAD;
        *address=store_addr(s);
#if COMPUTE_UNIFIED
        if (n>e->size-pos) return 0;
#else
        unsigned skip=e->legacy && !pos ? 256 : 0;
        *address+=skip;
        n-=skip;
        if (n>e->size-pos) n=e->size-pos;
#endif
        return n;
    }
#if COMPUTE_UNIFIED
    unsigned tail=store_tail_bytes(e);
    if (tail && pos+tail==e->size) {
        *address=store_addr(e->tail_sector)+e->tail_offset*STORE_TAIL_ALIGN;
        return tail;
    }
#endif
    return 0;
}

#if COMPUTE_M7
// Verify the entire object, including late scales and both recorded CRCs,
// before publishing the private CAB head view. The on-flash file is unchanged.
static STORE_COLD unsigned store_ir_head(unsigned slot,uint8_t *head)
{
    const StoreEntry *e=&library.entries[slot];
    if (e->kind!=STORE_IR || e->size<172 || e->size>LIR_MAX || e->size%4) return FX_DAMAGED;
    uint8_t page[256];
    unsigned pos=0, sector=2, addr, span, head_bytes=0, scale=168;
    uint32_t crc=~0u, footer=0;
    while ((span=store_span(slot,pos,&sector,&addr))) {
        while (span) {
            unsigned n=span<sizeof page ? span : sizeof page;
            if (store_read(addr,page,n)) return FX_IO;
            if (!pos) {
                if (n<168) return FX_DAMAGED;
                if (lir_header(page,e->size,&head_bytes) || !lir_taps_valid(page) ||
                    1+fx_u16(page+6)!=e->id) return FX_DAMAGED;
            }
            unsigned payload=n;
            if (pos+n==e->size) {
                payload-=4;
                footer=fx_u32(page+payload);
            }
            crc=fx_crc_update(crc,page,payload);
            while (scale<pos+payload) {
                if (fx_u32(page+scale-pos)>0x41800000u) return FX_DAMAGED;
                scale+=scale<head_bytes-4 ? 132 : 516;
            }
            if (pos<head_bytes-4) {
                unsigned keep=head_bytes-4-pos;
                memcpy(head+pos,page,payload<keep ? payload : keep);
            }
            pos+=n;
            span-=n;
            addr+=n;
        }
    }
    if (pos!=e->size || footer!=e->file_crc || footer!=~crc) return FX_DAMAGED;
    split_compact_ir(head,head_bytes,footer);
    return FX_OK;
}
#endif

static STORE_COLD unsigned store_file(unsigned slot, uint8_t *dest, const uint8_t *compare)
{
    const StoreEntry *e = &library.entries[slot];
    unsigned pos=0, sector=2, addr,n;
    if (!e->id || (e->kind==STORE_IR && e->size>33112) || e->size < 68 || e->size > FX_CAPACITY) return FX_DAMAGED;
    while ((n=store_span(slot,pos,&sector,&addr))) {
        if (compare) {
            unsigned rc=store_verify(addr,compare+pos,n);
            if (rc) return rc;
        } else if (store_read(addr,dest+pos,n)) return FX_IO;
        pos+=n;
    }
    if (pos != e->size) return FX_DAMAGED;
    int crc_matches=1;
    if (!compare) crc_matches=fx_u32(dest+pos-4)==e->file_crc;
    if (e->kind!=STORE_FX) {
#if COMPUTE_M7
        if (e->kind==STORE_MICRO && (compare || (!micro_validate_bank(dest,pos) && crc_matches))) return FX_OK;
        if (e->kind==STORE_IR && (compare || (!lir_validate(dest,pos) &&
            1+fx_u16(dest+6)==e->id && crc_matches))) return FX_OK;
#endif
        return FX_DAMAGED;
    }
    if (!compare) {
        unsigned rc=fx_validate(dest,pos);
        if (rc!=FX_ABI && rc) {store_damaged[slot]=1; return FX_DAMAGED;}
        if (fx_u32(dest+12)!=e->id || fx_u32(dest+16)!=e->version ||
            !crc_matches) return FX_DAMAGED;
        if (rc) {store_damaged[slot]=2; return rc;}
        store_damaged[slot]=0;
    }
    return FX_OK;
}

// Program the inactive directory body and read it back before sealing its magic.
static STORE_COLD unsigned store_commit(StoreDirectory *next)
{
    unsigned bank = directory_bank == 0 ? 1 : 0;
    unsigned addr = store_addr(bank);
#if COMPUTE_LIB6
    if (!store_ready || library.revision>=STORE_REV_MAX || next->revision!=library.revision+1 ||
        !store_valid(next)) return FX_ORDER;
    next->magic=STORE_MAGIC;
    next->inverse=~next->revision;
    next->checksum=store_checksum(next);
    uint8_t *body=(uint8_t *)next;
    if (store_erase(addr) || store_program(addr+256,body+256,sizeof *next-256) ||
        store_verify(addr+256,body+256,sizeof *next-256) ||
        store_program(addr,body,256) || store_verify(addr,body,256)) {
        store_invalidate();
        return FX_IO;
    }
#else
    next->magic = UINT32_MAX;
    next->inverse = ~next->revision;
    next->checksum = store_checksum(next);
    if (store_erase(addr) || store_program(addr+4, (uint8_t *)next+4, sizeof *next-4) ||
        store_verify(addr, (uint8_t *)next, sizeof *next)) return FX_IO;
    next->magic = STORE_MAGIC;
    if (store_program(addr, &next->magic, 4) || store_verify(addr, (uint8_t *)next, 4)) return FX_IO;
#endif
    library = *next;
    directory_bank = bank;
    store_ready = 1;
    return FX_OK;
}

#if COMPUTE_UNIFIED
static unsigned store_allocate(const StoreDirectory *next,unsigned start,const uint8_t *head,unsigned n)
{
    for (unsigned s=start;s<STORE_SECTORS;++s) {
        if (library.owner[s] || next->owner[s]) continue;
        unsigned a=store_addr(s);
        // Keep the alternate RF journal signature out of sector headers,
        // including shared pages. A short tail is followed by erased padding.
        if (n>=4 && fx_u32(head)==0x55aaaa55u &&
            ((a>=0xa3000 && a<0xbe000) || a==0xe7000 || a==0xe8000)) continue;
        return s;
    }
    return 0;
}

static STORE_COLD unsigned store_pack_tail(StoreDirectory *next,unsigned slot,const uint8_t *tail)
{
    StoreEntry *e=next->entries+slot;
    unsigned n=store_tail_bytes(e), packed=store_align_tail(n);
    uint16_t used[STORE_SECTORS]={0};
    for (unsigned i=0;i<STORE_SLOTS;++i) {
        const StoreEntry *other=next->entries+i;
        if (other->tail_sector) used[other->tail_sector]+=store_align_tail(store_tail_bytes(other));
    }
    unsigned source=0, best=0;
    for (unsigned s=2;s<STORE_SECTORS;++s) {
        if (next->owner[s]==STORE_SHARED && used[s]>best && used[s]+packed<=STORE_PAYLOAD) {
            source=s;
            best=used[s];
        }
    }
    unsigned target=store_allocate(next,2,tail,n);
    if (!target) return 0;
    next->owner[target]=STORE_SHARED;
    if (source) next->owner[source]=0;
    unsigned off=packed;
    for (unsigned i=0;source && i<STORE_SLOTS;++i) {
        StoreEntry *other=next->entries+i;
        if (other->tail_sector!=source) continue;
        other->tail_sector=target;
        other->tail_offset=off/STORE_TAIL_ALIGN;
        off+=store_align_tail(store_tail_bytes(other));
    }
    e->tail_sector=target;
    return off;
}

static STORE_COLD unsigned store_write_tail(const StoreDirectory *next,unsigned slot,const uint8_t *file,unsigned end)
{
    const StoreEntry *e=next->entries+slot;
    unsigned addr=store_addr(e->tail_sector);
    if (store_erase(addr)) return FX_IO;
    uint8_t page[256];
    for (unsigned off=0;off<end;off+=sizeof page) {
        memset(page,255,sizeof page);
        for (unsigned i=0;i<STORE_SLOTS;++i) {
            const StoreEntry *entry=next->entries+i;
            if (entry->tail_sector!=e->tail_sector) continue;
            unsigned start=entry->tail_offset*STORE_TAIL_ALIGN, stop=start+store_tail_bytes(entry);
            if (start>=off+sizeof page || stop<=off) continue;
            unsigned at=start>off ? start : off;
            if (stop>off+sizeof page) stop=off+sizeof page;
            if (i==slot) memcpy(page+at-off,file+at-start,stop-at);
            else {
                const StoreEntry *old=library.entries+i;
                unsigned from=store_addr(old->tail_sector)+old->tail_offset*STORE_TAIL_ALIGN+at-start;
                if (store_read(from,page+at-off,stop-at)) return FX_IO;
            }
        }
        if (store_program(addr+off,page,sizeof page) ||
            store_verify(addr+off,page,sizeof page)) return FX_IO;
    }
    return FX_OK;
}
#endif

static STORE_COLD unsigned store_change_kind(uint32_t id, const uint8_t *file, unsigned size, uint32_t generation, unsigned kind)
{
    if (!store_ready || !id) return FX_IO;
    unsigned slot = STORE_SLOTS;
    for (unsigned i = 0; i < STORE_SLOTS; ++i) {
        if (library.entries[i].id == id && library.entries[i].kind==kind) { slot = i; break; }
        if (!library.entries[i].id && slot == STORE_SLOTS) slot = i;
    }
    if (slot == STORE_SLOTS) return file ? FX_FULL : FX_OK;
    const StoreEntry *old = &library.entries[slot];
    if (!file && !old->id) return FX_OK;
    if (!file && old->generation != generation) return FX_ORDER;
    if (file && (size<68 || size>FX_CAPACITY)) return FX_FORMAT;
    if (file && old->id && old->size==size && old->file_crc==fx_u32(file+size-4)) {
        unsigned rc = store_file(slot, NULL, file);
        if (rc != FX_DAMAGED) return rc;
    }

#if COMPUTE_LIB6
    if (library.revision>=STORE_REV_MAX) return FX_ORDER;
#endif
    StoreDirectory next = library;
    ++next.revision;
    StoreEntry *e = &next.entries[slot];
    *e = (StoreEntry){0};
    for (unsigned s = 2; s < STORE_SECTORS; ++s)
        if (next.owner[s] == slot+1) next.owner[s] = 0;
#if COMPUTE_UNIFIED
    if (old->tail_sector) {
        unsigned s=old->tail_sector;
        next.owner[s]=0;
        for (unsigned i=0;i<STORE_SLOTS;++i)
            if (next.entries[i].tail_sector==s) { next.owner[s]=STORE_SHARED; break; }
    }
    unsigned tail_end=0;
#endif
    if (file) {
        *e = (StoreEntry){.id=id, .kind=kind, .version=kind!=STORE_FX ? 1 : fx_u32(file+16), .generation=next.revision,
                          .size=size, .file_crc=fx_u32(file+size-4)};
#if COMPUTE_UNIFIED
        unsigned s=2, full=size/STORE_PAYLOAD;
        for (unsigned i=0;i<full;++i) {
            s=store_allocate(&next,s,file+i*STORE_PAYLOAD,STORE_PAYLOAD);
            if (!s) return FX_FULL;
            next.owner[s++]=slot+1;
        }
        if (store_tail_bytes(e)) {
            tail_end=store_pack_tail(&next,slot,file+full*STORE_PAYLOAD);
            if (!tail_end) return FX_FULL;
        }
#if !COMPUTE_LIB6
        if (store_free_sectors(&next)<STORE_RESERVE) return FX_FULL;
#endif
#else
        if (kind!=STORE_MICRO) memcpy(e->name, file+(kind==STORE_IR ? 20 : 40), sizeof e->name);
        unsigned needed = (size+STORE_PAYLOAD-1)/STORE_PAYLOAD;
        // Preserve all legacy headers until the very first new directory is sealed.
        unsigned limit = directory_bank < 0 ? (0x80000-M6_STORE_LO)/M6_SECTOR : STORE_SECTORS;
        for (unsigned s=2;s<limit && needed;++s) {
            if (library.owner[s]) continue;
            next.owner[s] = slot+1;
            --needed;
        }
        if (needed) return FX_FULL;
#endif
    }
#if !COMPUTE_LIB6
    store_ready = 0;
#endif
    unsigned pos = 0;
    for (unsigned s=2;s<STORE_SECTORS && pos<size;++s) {
        if (next.owner[s]!=slot+1) continue;
        unsigned addr=store_addr(s), n=STORE_PAYLOAD;
#if !COMPUTE_UNIFIED
        if (n>size-pos) n=size-pos;
#endif
        if (store_erase(addr) || store_program(addr,file+pos,n) ||
            store_verify(addr,file+pos,n)) return FX_IO;
        pos+=n;
    }
#if COMPUTE_UNIFIED
    if (tail_end) {
        unsigned rc=store_write_tail(&next,slot,file+pos,tail_end);
        if (rc) return rc;
    }
#endif
    unsigned rc = store_commit(&next);
#if COMPUTE_UNIFIED
    if (!rc) {
        memset(store_names[slot],0,20);
        if (file && kind!=STORE_MICRO) memcpy(store_names[slot],file+(kind==STORE_IR ? 20 : 40),20);
        nam_model_update(slot,kind==STORE_FX ? file : NULL,size);
    }
#endif
    if (!rc) store_damaged[slot] = 0;
    return rc;
}

static unsigned store_change(uint32_t id, const uint8_t *file, unsigned size, uint32_t generation)
{
    return store_change_kind(id,file,size,generation,STORE_FX);
}

#undef STORE_COLD
