/* SPDX-License-Identifier: GPL-3.0-only
 * Standalone BlackBox_020 RAM service. No generic host write/erase command.
 * The browser verifies the original files by SHA-256. Here we separately
 * verify the layout and check transport CRCs before and during writes.
 */
#define ST_BLOCK 4096u
#ifndef COMPUTE_MODERN
#define COMPUTE_MODERN 0
#endif
#if COMPUTE_SERVICE_V4
// Supported 1 MiB SPI NOR families with 4 KiB erase and 256 byte program.
static int stock_geometry(void)
{
    uint32_t id=fl_jedec_ram();
    return id==0x856014 || id==0xef4014 || id==0xc84014 || id==0xc22014;
}
#else
#define stock_geometry() (fl_jedec_ram()==0x856014)
#endif
#define ST_COPY 0xb5000u
#define ST_RECORD 0xb8f00u
#if COMPUTE_MODERN && !COMPUTE_BACKUP && !COMPUTE_LAYOUT
#define ST_VM 0x9f000u
#else
#define ST_VM 0xa5000u
#endif
// Only the new V20 writer owns the two extra application sectors.
#if COMPUTE_STOCK == 2 && !COMPUTE_BACKUP
#define ST_APP_END ST_VM
#else
#define ST_APP_END 0xa3000u
#endif
#define ST_SAVED 0xbd000u
#define ST_BANK 0xbf000u
#define ST_END 0xfd000u
#define ST_META 0x100000u

static uint8_t target[ST_BLOCK], actual[ST_BLOCK], stage[4*ST_BLOCK];
static uint8_t meta[32+256*4];

static uint32_t stock_crc(uint32_t c, const uint8_t *p, uint32_t n)
{
    c=~c;
#if COMPUTE_SERVICE_V4
    // Build the reflected CRC32 table in RAM once per service boot.
    static uint32_t table[256];
    if (!table[1]) {
        for (unsigned j=0;j<256;j++) {
            uint32_t v=j;
            for (unsigned i=0;i<8;i++) v=(v>>1)^((0u-(v&1u))&0xedb88320u);
            table[j]=v;
        }
    }
    while (n--) c=(c>>8)^table[(c^*p++)&255];
#else
    while (n--) {
        c^=*p++;
        for (unsigned i=0;i<8;i++) c=(c>>1)^((0u-(c&1u))&0xedb88320u);
    }
#endif
    return ~c;
}

static int receive(uint32_t addr, uint8_t *p, uint32_t n)
{
    while (n) {
        uint32_t count=n>512 ? 512 : n;
        if (ota_read(addr,p,count)) return -1;
        addr+=count; p+=count; n-=count;
    }
    return 0;
}

static int expected(uint32_t a, const uint8_t *p)
{
    return stock_crc(0,p,ST_BLOCK)==ota_rd32(meta+32+4*(a/ST_BLOCK));
}

#if COMPUTE_SERVICE_V3
static int lib4_vm(uint32_t a)
{
    return a==0xa4000 || (a>=0xa6000 && a<0xba000);
}

static int user_directory_present(unsigned generation)
{
    for (unsigned a=0xbf000;a<=0xc0000;a+=4096) {
#if COMPUTE_SERVICE_LIB6
        if (ldr_fread(a,actual,3384)) return 0;
        if (ota_rd32(actual+4)!=~ota_rd32(actual+8)) continue;
        if ((!generation || generation==6) && ota_rd32(actual)==0x3642494cu &&
            ota_rd32(actual+3044)==0x01900601 && ota_crc16(actual+4,3376,0)==ota_rd32(actual+3380)) return 1;
        if (generation==5 && ota_rd32(actual)==0x3542494cu &&
            ota_crc16(actual+4,3036,0)==ota_rd32(actual+3040)) return 1;
#else
        if (ldr_fread(a,actual,3044)) return 0;
        uint32_t magic=ota_rd32(actual);
#if COMPUTE_SERVICE_LIB5 && FROM_V20
        int valid=magic==0x3542494c;
#else
        int valid=(!generation || generation==4) && magic==0x3442494c;
#if COMPUTE_SERVICE_LIB5
        valid|=(!generation || generation==5) && magic==0x3542494c;
#endif
#endif
        if (valid && ota_rd32(actual+4)==~ota_rd32(actual+8) &&
            ota_crc16(actual+4,3036,0)==ota_rd32(actual+3040)) return 1;
#endif
    }
    return 0;
}
#endif

static int writable(uint32_t a)
{
#if COMPUTE_SERVICE_LIB6 && COMPUTE_BACKUP
    // Physical allowlist independent of host-supplied flags, including retries.
    return !(a&4095u) && ((a>=LDR_APP_LO && a<0xa3000) || a==0xa4000 ||
        (a>=0xa6000 && a<0xba000) || (a>=0xbf000 && a<0xdf000) ||
        a==0xe5000 || (a>=0xe7000 && a<0xee000) || (a>=0xf0000 && a<0xfd000));
#else
#if COMPUTE_SERVICE_V3 && COMPUTE_BACKUP
    if (meta[24] && lib4_vm(a)) return 1;
#endif
    return (a>=LDR_APP_LO && a<ST_APP_END) || (a>=ST_BANK && a<ST_END);
#endif
}

static int pending(const uint8_t *p)
{
    return ota_rd16(p+6)==0x5441 && ota_rd16(p)==ota_crc16(p+2,78,0);
}

static int erased(const uint8_t *p, uint32_t n)
{
    while (n--) if (*p++!=255) return 0;
    return 1;
}

// Construct the exact stream as stored by ota_stage_head, with a record
// physically separate from the compressed body. Publish the record last.
static void stage_at(uint32_t base)
{
    uint8_t *r=stage+0x3f00;
    ota_wr32(stage+4,base);
    ota_wr16(stage,ota_crc16(stage+2,30,0));
    ota_wr32(r+72,base);
    ota_wr16(r,ota_crc16(r+2,78,0));
}

static int matches(uint32_t a, const uint8_t *p)
{
    return !ldr_fread(a,actual,ST_BLOCK) && ota_memeq(p,actual,ST_BLOCK);
}

static int copy_valid(void)
{
    for (unsigned i=0;i<sizeof stage;i+=ST_BLOCK)
        if (!matches(ST_COPY+i,stage+i)) return 0;
    return 1;
}

static int program(uint32_t a, const uint8_t *p)
{
    if (ldr_erase(a)) return -1;
    // The SPL can mount on the first 32 bytes alone. Commit the header
    // checksum only after every other byte has been read back.
#if COMPUTE_LAYOUT
#define ST_PUBLISH 0u
#else
#define ST_PUBLISH LDR_APP_LO
#endif
    for (unsigned off=a==ST_PUBLISH ? 2 : 0;off<ST_BLOCK;) {
        unsigned n=256-(off&255);
        if (!erased(p+off,n) && ldr_prog(a+off,p+off,n)) return -1;
        off+=n;
    }
    if (a==ST_PUBLISH && (ldr_fread(a,actual,ST_BLOCK) || !erased(actual,2) ||
        !ota_memeq(p+2,actual+2,ST_BLOCK-2) || ldr_prog(a,p,2))) return -1;
    return matches(a,p) ? 0 : -1;
#undef ST_PUBLISH
}

#if COMPUTE_LAYOUT
#include "stock_layout.h"
#else
// V20 moves its VM into the final sector before BTIF during its own
// OTA entry. Copy it locally, never accepting VM bytes from the host.
// A torn copy can be completed only while our verified alternate is live.
static int vm_source(void)
{
    uint32_t src=ST_SAVED;
#if COMPUTE_STOCK == 2 && !COMPUTE_BACKUP
    // On resume the original may already have been replaced by app.bin.
    if (meta[20]>1) {
        src=meta[20]==2 ? 0xa3000 : 0xa4000;
        if (!ldr_fread(ST_VM,target,ST_BLOCK) && expected(ST_VM,target) &&
            ota_rd32(target)==0x55aaaa55 && copy_valid()) return 0;
    }
#endif
    if (ldr_fread(src,target,ST_BLOCK) || ota_rd32(target)!=0x55aaaa55 ||
        (src==ST_SAVED && !expected(ST_SAVED,target)) || !expected(ST_VM,target) ||
        ldr_fread(ST_VM,actual,ST_BLOCK)) return -1;
#if COMPUTE_MODERN && !COMPUTE_BACKUP
    // 9F is LLP on Unified. Only the device's BD journal can replace it.
    if (ota_rd32(actual)==0x55aaaa55 && !ota_memeq(target,actual,ST_BLOCK) && !copy_valid()) return -1;
    return 0;
#endif
    if (erased(actual,ST_BLOCK)) return 0;
    for (unsigned i=0;i<ST_BLOCK;i++)
        if ((actual[i]&target[i])!=target[i]) return -1;
    return copy_valid() ? 0 : -1;
}

static int mirror_vm(void)
{
    if (!meta[20]) return 0;
    if (vm_source()) return -4;
#if COMPUTE_MODERN && !COMPUTE_BACKUP
    if (!matches(ST_VM,target) && ldr_erase(ST_VM)) return -9;
#endif
    // Publish the local VM first page last, before replacing any app sector.
    for (unsigned end=ST_BLOCK;end;end-=256) {
        unsigned i=end-256;
        if (ldr_fread(ST_VM+i,actual,256)) return -9;
        if (!ota_memeq(actual,target+i,256) && ldr_prog(ST_VM+i,target+i,256)) return -9;
    }
    return matches(ST_VM,target) ? 0 : -9;
}

#if COMPUTE_SERVICE_V3 && !COMPUTE_BACKUP
#define STOCK_PIN 0xe3d00u
// E3 binds the verified source before invalidating the app. A second
// copy of the same pin travels with the alternate loader in B8.
static int check_source(int retry)
{
    if (meta[21]!=4 || meta[20]>2 || !stock_geometry()) return -4;
    if (retry) return 0;
    if (ldr_fread(STOCK_PIN,actual,64)) return -3;
    if (!erased(actual,64)) {
        for (unsigned j=0;j<64;j++)
            if ((actual[j]&stage[0x3d00+j])!=stage[0x3d00+j]) return -4;
        if (ota_memeq(actual,stage+0x3d00,64)) return 0;
    }
    uint32_t source[256];
    if (!user_directory_present(0) || receive(ST_META+sizeof meta+sizeof stage,(uint8_t*)source,sizeof source)) return -4;
    for (unsigned i=0;i<256;i++) {
        unsigned a=i*ST_BLOCK;
        if (a>=OTA_AREA && a<OTA_AREA+OTA_AREA_LEN) continue;
        if (ldr_fread(a,actual,ST_BLOCK) || stock_crc(0,actual,ST_BLOCK)!=source[i] ||
            (lib4_vm(a) && (!erased(actual+3840,256) || ota_rd32(actual)==0x55aaaa55))) return -4;
        ldr_progress(a,ST_META);
    }
    return 0;
}
#endif

static int preflight(void)
{
    uint32_t key, app=0, bank=0;
    if (receive(ST_META,meta,sizeof meta) ||
        !ota_memeq(meta,(const uint8_t *)(COMPUTE_MODERN ? "CSTK0023" : "CSTK0020"),8) ||
        ota_rd32(meta+8)!=fl_jedec_ram() || meta[8]!=20 || meta[20]>(ST_APP_END==ST_VM ? 3 : 1) ||
        ota_rd32(meta+12)!=stock_crc(0,meta+32,1024) ||
        ldr_head_ok() || ldr_chip_key(&key) || key!=0x980f) return -1;
    if (receive(ST_META+sizeof meta,stage,sizeof stage) ||
        stock_crc(0,stage,sizeof stage)!=ota_rd32(meta+16) ||
        ota_rd32(stage+4)!=ST_COPY || ota_rd32(stage+8)>0x3000 ||
        ota_rd16(stage)!=ota_crc16(stage+2,30,0) ||
        !pending(stage+0x3f00) || !ota_rd16(stage+0x3f00) ||
        ota_rd32(stage+0x3f48)!=ST_COPY) return -2;

#if COMPUTE_STOCK == 2 && !COMPUTE_BACKUP
    // An interrupted install may have partially erased the application tail
    // only after the alternate service and its restart record are verified.
    int retry=copy_valid();
#if COMPUTE_SERVICE_V3 && !COMPUTE_BACKUP
    if (check_source(retry)) return -4;
#if COMPUTE_MODERN
    if (meta[20]!=1) return -4;
#endif
#endif
#endif
    for (uint32_t a=0;a<ST_META;a+=ST_BLOCK) {
        if (ldr_fread(a,actual,ST_BLOCK)) return -3;
#if COMPUTE_STOCK == 2 && !COMPUTE_BACKUP
#if COMPUTE_MODERN
        if ((a==0xa3000 || a==0xa5000 || (a>=0xba000 && a<0xbd000)) && !erased(actual,ST_BLOCK)) return -4;
        if ((a>=0xa0000 && a<0xa3000) || a==0xa4000) {
            if (ota_rd32(meta+32+4*(a/ST_BLOCK))!=0xf154670au) return -4;
            continue;
        }
#else
        if (a==0xa3000 || a==0xa4000) {
            uint32_t old=ota_rd32(meta+24+(a-0xa3000)/1024);
            uint32_t crc=stock_crc(0,actual,ST_BLOCK);
            if (pending(actual+0xf00)) return -4;
            if (crc!=old) {
                // A torn tail may only be retried after the entire VM was
                // copied and checked, including the first-page state word.
                if (!retry || ldr_fread(ST_VM,target,ST_BLOCK) ||
                    ota_rd32(target)!=0x55aaaa55 || !expected(ST_VM,target)) return -4;
#if COMPUTE_SERVICE_V3
            } else if (a==0xa4000 && erased(actual+3840,256) && ota_rd32(actual)!=0x55aaaa55) {
                // Source library page 125 was checked against the safety copy.
#endif
            } else if (ota_rd32(actual)==0x55aaaa55) {
                if (!expected(ST_VM,actual)) return -4;
                if (meta[20]!=(a==0xa3000 ? 2 : 3) &&
                    (ldr_fread(ST_VM,target,ST_BLOCK) || !ota_memeq(actual,target,ST_BLOCK))) return -4;
            } else if (!erased(actual,ST_BLOCK) && crc!=0xc71c0011u &&
                       crc!=(a==0xa3000 ? 0x94623d75u : 0x7704ebe6u)) return -4;
        }
#endif
#endif
        const uint8_t *p=actual;
        if (a==ST_VM && meta[20]) {
            if (vm_source()) return -4;
            p=target;
        } else if (writable(a)) {
            if (receive(a,target,ST_BLOCK)) return -3;
#if COMPUTE_STOCK == 2 && !COMPUTE_BACKUP
            if ((a==0xa3000 && stock_crc(0,target,ST_BLOCK)!=0x94623d75u) ||
                (a==0xa4000 && stock_crc(0,target,ST_BLOCK)!=0x7704ebe6u)) return -5;
#endif
            p=target;
#if COMPUTE_SERVICE_V3 && !COMPUTE_BACKUP
        } else if (lib4_vm(a)) {
            if (ota_rd32(meta+32+4*(a/ST_BLOCK))!=0xf154670au) return -4;
            continue;
#endif
        } else if (a>=ST_COPY && a<ST_COPY+sizeof stage) {
            // The browser requires an erased window in the original capture.
            if (ota_rd32(meta+32+4*(a/ST_BLOCK))!=0xf154670au) return -4;
            continue;
        }
        if (!expected(a,p) || (a>=0x1000 && a<0xff000 && pending(p+0xf00))) return -4;
        if ((a==ST_VM || (a==ST_SAVED && !erased(p,ST_BLOCK))) &&
            ota_rd32(p)!=0x55aaaa55) return -4;
        if (a==0xbe000 && ((ota_rd32(actual)>>8)!=0x6066 ||
            (ota_crc16(actual+4,6,0)&255)!=actual[0])) return -4;
#if COMPUTE_MODERN
        if (a>=LDR_APP_LO && a<ST_VM) app=stock_crc(app,p,ST_BLOCK);
#else
        if (a<0xa5000) app=stock_crc(app,p,ST_BLOCK);
#endif
        if (a>=ST_BANK && a<ST_END)
            bank=stock_crc(bank,p,a==0xfc000 ? 7370-4096 : ST_BLOCK);
        if ((a==0xe7000 || a==0xe8000) && ota_rd32(actual)==0x55aaaa55) return -4;
    }
    // CRC32 of official flash.bin (including the existing head)
    // and both complete AM4 files including PATCHEND.
    if (app!=(COMPUTE_MODERN ? 0x39f4d36eu : 0x9d4b2065u) || bank!=0x178e91dcu) return -5;
    return 0;
}

static int relocate(void)
{
    if (copy_valid()) return 0;
    stage_at(OTA_AREA);
    for (unsigned i=0;i<0x3000;i+=ST_BLOCK)
        if (!matches(OTA_AREA+i,stage+i)) return -6;
    if (ldr_fread(OTA_RES,actual,80) || !ota_memeq(actual,stage+0x3f00,80)) return -6;
    stage_at(ST_COPY);
#if COMPUTE_SERVICE_V3 && !COMPUTE_BACKUP
    if (ldr_prog(STOCK_PIN,stage+0x3d00,64) || ldr_fread(STOCK_PIN,actual,64) ||
        !ota_memeq(actual,stage+0x3d00,64)) return -7;
    // The verified library sectors may now be reused. E4 is still live.
    int retry=0;
#else
    // Before invalidating the app, prove all four temporary sectors are empty.
    // On retry, a torn copy may contain only a subset of our programmed bits.
    if (ldr_fread(LDR_APP_LO,actual,ST_BLOCK)) return -6;
    int retry=erased(actual,ST_BLOCK);
    for (unsigned i=0;i<sizeof stage;i+=ST_BLOCK) {
        if (ldr_fread(ST_COPY+i,actual,ST_BLOCK)) return -6;
        for (unsigned j=0;j<ST_BLOCK;j++)
            if (!retry ? actual[j]!=255 : (actual[j]&stage[i+j])!=stage[i+j]) return -6;
    }
#endif
    if (!retry) {
        uint8_t invalid[2]={0,0};
        if (ldr_prog(LDR_APP_LO,invalid,2) || ldr_fread(LDR_APP_LO,actual,32)) return -7;
        ldr_sfc(actual,32,0,0x980f);
        if (ota_rd16(actual)==ota_crc16(actual+2,30,0)) return -7;
    }
    if (!retry && (ldr_erase(LDR_APP_LO) || ldr_fread(LDR_APP_LO,actual,ST_BLOCK) ||
                   !erased(actual,ST_BLOCK))) return -7;
    for (unsigned i=0;i<sizeof stage;i+=ST_BLOCK)
        if (program(ST_COPY+i,stage+i)) return -7;
    return copy_valid() ? 0 : -7;
}

static int install_sector(uint32_t a)
{
    if (!writable(a) || receive(a,target,ST_BLOCK) || !expected(a,target)) return -8;
    if (ldr_fread(a,actual,ST_BLOCK)) return -9;
    if (!ota_memeq(actual,target,ST_BLOCK) && program(a,target)) return -9;
    ldr_progress(a,ST_META);
    return 0;
}

static int stock_session(void)
{
    int rc=preflight();
    if (rc || (rc=relocate()) || (rc=mirror_vm())) return rc;
    // Replace the old record before replacing the loader that it references.
    // No COMPUTE boot cleanup can run while the directory is absent.
    if ((rc=install_sector(0xe4000))) return rc;
    for (uint32_t a=ST_BANK;a<ST_END;a+=ST_BLOCK)
        if (a!=0xe4000 && (rc=install_sector(a))) return rc;
    for (uint32_t a=LDR_APP_LO+ST_BLOCK;a<ST_APP_END;a+=ST_BLOCK)
        if ((rc=install_sector(a))) return rc;
#if COMPUTE_SERVICE_V3 && !COMPUTE_BACKUP
    for (unsigned a=COMPUTE_MODERN ? 0xa0000 : 0xa6000;a<0xba000;a+=ST_BLOCK) {
        if (a==0xa3000 || a==0xa5000) continue;
        if (a>=ST_COPY && a<ST_COPY+sizeof stage) continue;
        if (ldr_fread(a,actual,ST_BLOCK) || (!erased(actual,ST_BLOCK) && ldr_erase(a))) return -9;
    }
#endif
    // Recheck the entire bank, app and preserved data before publication.
    for (uint32_t a=0;a<ST_META;a+=ST_BLOCK) {
        if (a==LDR_APP_LO || (a>=ST_COPY && a<ST_COPY+sizeof stage)) continue;
        if (ldr_fread(a,actual,ST_BLOCK) || !expected(a,actual)) return -10;
        ldr_progress(a,ST_META);
    }
    if ((rc=install_sector(LDR_APP_LO))) return rc;
    // V20 now mounts. Retire the alternate request first. No OTA cleanup
    // of 0xe0000..0xe4fff is permitted after this point.
    for (uint32_t end=ST_COPY+sizeof stage;end>ST_COPY;) {
        end-=ST_BLOCK;
        if (ldr_erase(end) || ldr_fread(end,actual,ST_BLOCK) || !erased(actual,ST_BLOCK)) return -11;
    }
    ldr_record_clear();
    (void)ota_read(0xf0000000u,target,8);
    return 0;
}
#endif
