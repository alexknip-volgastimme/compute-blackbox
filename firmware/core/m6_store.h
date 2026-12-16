// SPDX-License-Identifier: GPL-3.0-only
#include "m6_layout.h"
#if COMPUTE_UNIFIED
enum { STORE_SECTORS=(M6_STORE_HI-M6_STORE_LO)/M6_SECTOR+74, STORE_MAGIC=0x3442494c };
#else
enum { STORE_SECTORS=(M6_STORE_HI-M6_STORE_LO)/M6_SECTOR, STORE_MAGIC=0x3242494c };
#endif
enum { STORE_SLOTS = STORE_SECTORS-2,
       STORE_PAYLOAD = M6_SECTOR-256, LEGACY_MAGIC = 0x3646584c,
       FX_FULL = 7, FX_IO, FX_DAMAGED };
enum { STORE_FX, STORE_IR, STORE_MICRO };
typedef struct {
    uint32_t id, version, generation, file_crc;
    uint16_t size;
    uint8_t legacy, kind;
#if !COMPUTE_UNIFIED
    uint8_t name[20];
#endif
} StoreEntry;
typedef struct {
    uint32_t magic, revision, inverse;
    StoreEntry entries[STORE_SLOTS];
    uint8_t owner[STORE_SECTORS]; // Zero or one-based entry index, in file order.
    uint32_t checksum;
} StoreDirectory;
#if COMPUTE_UNIFIED
_Static_assert(sizeof(StoreEntry)==20 && sizeof(StoreDirectory)==3044,"LIB4 layout");
#else
_Static_assert(sizeof(StoreEntry)==40 && sizeof(StoreDirectory)==3216,"LIB2 layout");
#endif
static StoreDirectory library;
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
static int store_valid(const StoreDirectory *d)
{
    uint8_t count[STORE_SLOTS]={0};
    if (d->owner[0] || d->owner[1]) return 0;
    for (unsigned s=2;s<STORE_SECTORS;++s) {
        unsigned owner=d->owner[s];
        if (owner>STORE_SLOTS) return 0;
        if (owner) ++count[owner-1];
    }
    for (unsigned i=0;i<STORE_SLOTS;++i) {
        const StoreEntry *e=d->entries+i;
        if (!e->id) { if (count[i]) return 0; continue; }
        if (e->legacy>1 || e->size<68 || e->size>FX_CAPACITY || e->kind>2 ||
            (e->size+256*e->legacy+STORE_PAYLOAD-1)/STORE_PAYLOAD!=count[i]) return 0;
    }
    return 1;
}
#endif
static unsigned store_mount(void)
{
    store_ready = 0;
    directory_bank = -1;
    memset(&library, 0, sizeof library);
    memset(store_damaged, 0, sizeof store_damaged);
    for (unsigned b = 0; b < 2; ++b) {
        StoreDirectory d;
        if (store_read(store_addr(b), &d, sizeof d)) return FX_IO;
        if (d.magic != STORE_MAGIC || d.revision != ~d.inverse || d.checksum != store_checksum(&d)) continue;
#if COMPUTE_UNIFIED
        if (!store_valid(&d)) continue;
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
    for (unsigned s=2;s<STORE_SECTORS;++s) {
        if (!library.owner[s]) continue;
        unsigned i=library.owner[s]-1;
        StoreEntry *e=library.entries+i;
        if (e->kind==STORE_MICRO || store_names[i][0]) continue;
        unsigned addr=store_addr(s)+256*e->legacy;
        uint8_t header[68+6*24+7*NAM_MODEL_NAME];
        if (e->kind==STORE_FX) {
            if (store_read(addr,header,60)) return FX_IO;
            memcpy(store_names[i],header+40,20);
        } else if (store_read(addr+20,store_names[i],20)) return FX_IO;
        if (!fx_label(store_names[i],20)) {
            memcpy(store_names[i],"Damaged",8);
            store_damaged[i]=1;
        } else if (e->kind==STORE_FX && fx_nam(header)) {
            if (store_read(addr+60,header+60,sizeof header-60)) return FX_IO;
            nam_model_update(i,header,sizeof header);
        }
    }
#else
    if (directory_bank < 0 && store_import()) return FX_IO;
#endif
    store_ready = 1;
    return FX_OK;
}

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
static unsigned lir_validate(const uint8_t *p,unsigned n)
{
    if (n<172 || n>LIR_MAX || memcmp(p,"LIR1",4) || fx_u16(p+4)!=1 ||
        fx_u16(p+6)>=32 || fx_u32(p+8)!=n || fx_u32(p+12)!=48000 ||
        !fx_label(p+20,20)) return FX_FORMAT;
    unsigned taps=fx_u32(p+16);
    if (!taps || taps>8192) return FX_BOUNDS;
    unsigned small=((taps<512?taps:512)-1)/32;
    unsigned large=taps>512 ? (taps-512+127)/128 : 0;
    if (n!=172+132*small+516*large) return FX_BOUNDS;
    for (unsigned i=40;i<168;i+=4)
        if ((fx_u32(p+i)&0x7fffffffu)>0x41800000u) return FX_FORMAT;
    unsigned off=168;
    for (unsigned i=0;i<small+large;++i) {
        if (fx_u32(p+off)>0x41800000u) return FX_FORMAT;
        off+=i<small ? 132 : 516;
    }
    return fx_crc_ok(p,n) ? FX_OK : FX_CRC;
}
#endif

static unsigned store_file(unsigned slot, uint8_t *dest, const uint8_t *compare)
{
    const StoreEntry *e = &library.entries[slot];
    unsigned pos = 0;
    if (!e->id || (e->kind==STORE_IR && e->size>33112) || e->size < 68 || e->size > FX_CAPACITY) return FX_DAMAGED;
    for (unsigned s = 2; s < STORE_SECTORS && pos < e->size; ++s) {
        if (library.owner[s] != slot+1) continue;
        unsigned skip = e->legacy && !pos ? 256 : 0;
        unsigned n = STORE_PAYLOAD - skip;
        if (n > e->size-pos) n = e->size-pos;
        unsigned addr = store_addr(s) + skip;
        if (compare) {
            unsigned rc = store_verify(addr, compare+pos, n);
            if (rc) return rc;
        } else if (store_read(addr, dest+pos, n)) return FX_IO;
        pos += n;
    }
    if (pos != e->size) return FX_DAMAGED;
    if (e->kind!=STORE_FX) {
#if COMPUTE_M7
        if (e->kind==STORE_MICRO && (compare || (!micro_validate_bank(dest,pos) && fx_u32(dest+pos-4)==e->file_crc))) return FX_OK;
        if (e->kind==STORE_IR && (compare || (!lir_validate(dest,pos) &&
            1+fx_u16(dest+6)==e->id && fx_u32(dest+pos-4)==e->file_crc))) return FX_OK;
#endif
        return FX_DAMAGED;
    }
    if (!compare) {
        unsigned rc=fx_validate(dest,pos);
        if (rc!=FX_ABI && rc) {store_damaged[slot]=1; return FX_DAMAGED;}
        if (fx_u32(dest+12)!=e->id || fx_u32(dest+16)!=e->version ||
            fx_u32(dest+pos-4)!=e->file_crc) return FX_DAMAGED;
        if (rc) {store_damaged[slot]=2; return rc;}
        store_damaged[slot]=0;
    }
    return FX_OK;
}

// Program the inactive directory body and read it back before sealing its magic.
static unsigned store_commit(StoreDirectory *next)
{
    unsigned bank = directory_bank == 0 ? 1 : 0;
    unsigned addr = store_addr(bank);
    next->magic = UINT32_MAX;
    next->inverse = ~next->revision;
    next->checksum = store_checksum(next);
    if (store_erase(addr) || store_program(addr+4, (uint8_t *)next+4, sizeof *next-4) ||
        store_verify(addr, (uint8_t *)next, sizeof *next)) return FX_IO;
    next->magic = STORE_MAGIC;
    if (store_program(addr, &next->magic, 4) || store_verify(addr, (uint8_t *)next, 4)) return FX_IO;
    library = *next;
    directory_bank = bank;
    store_ready = 1;
    return FX_OK;
}

static unsigned store_change_kind(uint32_t id, const uint8_t *file, unsigned size, uint32_t generation, unsigned kind)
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
    if (file && old->id && old->size == size && old->file_crc == fx_u32(file+size-4)) {
        unsigned rc = store_file(slot, NULL, file);
        if (rc != FX_DAMAGED) return rc;
    }

    StoreDirectory next = library;
    ++next.revision;
    StoreEntry *e = &next.entries[slot];
    *e = (StoreEntry){0};
    for (unsigned s = 2; s < STORE_SECTORS; ++s)
        if (next.owner[s] == slot+1) next.owner[s] = 0;
    if (file) {
        *e = (StoreEntry){.id=id, .kind=kind, .version=kind!=STORE_FX ? 1 : fx_u32(file+16), .generation=next.revision,
                          .size=size, .file_crc=fx_u32(file+size-4)};
#if !COMPUTE_UNIFIED
        if (kind!=STORE_MICRO) memcpy(e->name, file+(kind==STORE_IR ? 20 : 40), sizeof e->name);
#endif
        unsigned needed = (size+STORE_PAYLOAD-1)/STORE_PAYLOAD;
        // Preserve all legacy headers until the very first new directory is sealed.
        unsigned limit = directory_bank < 0 ? (0x80000-M6_STORE_LO)/M6_SECTOR : STORE_SECTORS;
        for (unsigned s = 2; s < limit && needed; ++s) {
            if (library.owner[s]) continue;
#if COMPUTE_UNIFIED
            // Do not create a false alternate RF journal signature.
            unsigned pa=store_addr(s);
            unsigned offset=((size+STORE_PAYLOAD-1)/STORE_PAYLOAD-needed)*STORE_PAYLOAD;
            if (((pa>=0xa3000 && pa<0xbe000) || pa==0xe7000 || pa==0xe8000) && size-offset>=4 && fx_u32(file+offset)==0x55aaaa55u) continue;
#endif
            next.owner[s] = slot+1;
            --needed;
        }
        if (needed) return FX_FULL;
    }
    store_ready = 0;
    unsigned pos = 0;
    for (unsigned s = 2; s < STORE_SECTORS && pos < size; ++s) {
        if (next.owner[s] != slot+1) continue;
        unsigned addr = store_addr(s), n = size-pos;
        if (n > STORE_PAYLOAD) n = STORE_PAYLOAD;
        if (store_erase(addr) || store_program(addr, file+pos, n) ||
            store_verify(addr, file+pos, n)) return FX_IO;
        pos += n;
    }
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
