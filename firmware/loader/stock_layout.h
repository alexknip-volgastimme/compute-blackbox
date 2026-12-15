/* SPDX-License-Identifier: GPL-3.0-only
 * Restore Stock extension for the two audited Black Box heads only.
 * Source and target tables are in physical order. Cache the whole critical
 * window before touching NOR. No USB input during boot publication.
 */
#ifndef FROM_V20
#define FROM_V20 0
#endif
#define LAYOUT_STAGE 0xba000u
#define BACKUP_RECORD 0xbcf00u
#define LAYOUT_PIN 0xbcd00u
static uint8_t boot[0x6000], journal[ST_BLOCK], key_mac[ST_BLOCK];
#if FROM_V20
#define LAYOUT_MAGIC "CLAY0001"
static uint32_t source[256];
#else
#define LAYOUT_MAGIC "CLAY0002"
#define PRIMARY_PIN 0xe3d00u
// Physical source CRCs, then three CRCs of the unpinned alternate.
static uint32_t source[259];
#endif

static int layout_check_head(uint32_t start, uint32_t addr, uint32_t crc)
{
    static const uint32_t legacy[]={0xb8f80600,0xad33c114,0xaa160f5e,0x823fb522};
    static const uint32_t modern[]={0x897db40e,0x6cf9369f,0xd4b7f1e3,0xa57014db,0xb332b62e,0xbeafcd41};
    return addr>=start || crc==(start==0x4000 ? legacy : modern)[addr/ST_BLOCK];
}

static int layout_preflight(void)
{
    uint32_t key, image=0, bank=0, sum=0, end=0, crc=0;
    if (receive(ST_META,meta,sizeof meta) ||
        !ota_memeq(meta,(const uint8_t*)LAYOUT_MAGIC,8) ||
        !stock_geometry() || ota_rd32(meta+8)!=fl_jedec_ram() ||
        ota_rd32(meta+12)!=stock_crc(0,meta+32,1024) ||
        ota_rd32(meta+28)!=stock_crc(0,meta,28) ||
        meta[20]>1 || meta[21]!=FROM_V20 || ldr_head_ok() || ldr_chip_key(&key) || key!=0x980f) return -1;
#if FROM_V20
    const uint32_t start=ota_rd16(meta+22);
    if (start!=0x4000 && start!=0x6000) return -2;
#else
    const uint32_t start=0xa000-LDR_APP_LO;
#endif
    const int backup=meta[20];
    const uint32_t vm=backup ? 0xa3000 : start==0x6000 ? 0x9f000 : 0xa5000;
    if (ota_rd16(meta+22)!=start || receive(ST_META+sizeof meta,(uint8_t*)source,sizeof source) ||
        stock_crc(0,(uint8_t*)source,sizeof source)!=ota_rd32(meta+24) ||
        receive(ST_META+sizeof meta+sizeof source,stage,32) ||
        stock_crc(0,stage,32)!=ota_rd32(meta+16)) return -2;
    for (unsigned i=0;i<32;i++) stage[i+32]=~stage[i];
    // An erased key_mac is also a protected identity sector. Never take
    // its contents (or the journal) from the transport.
    if (ldr_fread(0xff000,key_mac,ST_BLOCK) || ldr_fread(ST_SAVED,journal,ST_BLOCK) ||
        ldr_fread(LAYOUT_PIN,actual,64)) return -4;
    int retry=ota_memeq(stage,actual,64);
#if FROM_V20
    for (unsigned i=0;i<64;i++) if ((actual[i]&stage[i])!=stage[i]) return -4;
#endif
    if (ldr_fread(BACKUP_RECORD,actual,80)) return -3;
    if (!pending(actual) || !ota_rd16(actual) || ota_rd32(actual+72)!=LAYOUT_STAGE) {
        if (FROM_V20) return -4;
        retry=0;
    } else if (!retry && !FROM_V20) {
        return -4;
    }
#if !FROM_V20
#if !COMPUTE_MODERN
    // Legacy COMPUTE can retain the sole RF page in A3 or A5. The
    // forward pass verifies 9F before retiring either source. On retry
    // the pinned target may therefore be the only remaining copy.
    if (!backup && erased(journal,ST_BLOCK)) {
        uint32_t src=0xa3000;
        if (source[src/ST_BLOCK]!=ota_rd32(meta+32+vm/1024)) src=0xa5000;
        if (source[src/ST_BLOCK]!=ota_rd32(meta+32+vm/1024) ||
            ldr_fread(src,journal,ST_BLOCK)) return -4;
        if (!expected(vm,journal) &&
            (!retry || ldr_fread(vm,journal,ST_BLOCK) || !expected(vm,journal))) return -4;
    }
#endif
    // A verified primary pin authorizes reconstruction after a torn
    // erase of the old restart area. Before binding, all 256 source
    // sectors must still match the approved snapshot.
    int bound=0;
    if (!retry) {
        if (ldr_fread(PRIMARY_PIN,actual,64)) return -3;
        for (unsigned i=0;i<64;i++) if ((actual[i]&stage[i])!=stage[i]) return -4;
        bound=ota_memeq(actual,stage,64);
    }
    uint8_t *copy=stage+ST_BLOCK;
    if (!retry) {
        if (ldr_fread(OTA_AREA,copy,3*ST_BLOCK) || ota_rd32(copy+4)!=OTA_AREA ||
            ota_rd32(copy+8)>0x2d00 || ldr_fread(OTA_RES,copy+0x2f00,112) ||
            !pending(copy+0x2f00) || ota_rd32(copy+0x2f48)!=OTA_AREA) return -6;
        ota_wr32(copy+4,LAYOUT_STAGE);
        ota_wr16(copy,ota_crc16(copy+2,30,0));
        ota_wr32(copy+0x2f48,LAYOUT_STAGE);
        ota_wr16(copy+0x2f00,ota_crc16(copy+0x2f02,78,0));
    }
#endif
    if (ota_rd32(journal)!=0x55aaaa55) return -4;
    for (uint32_t a=0;a<ST_META;a+=ST_BLOCK) {
        if (ldr_fread(a,actual,ST_BLOCK)) return -3;
        if (a>=LAYOUT_STAGE && a<ST_SAVED) {
#if !FROM_V20
            if (!retry && (pending(actual+0xf00) ||
                (!bound && stock_crc(0,actual,ST_BLOCK)!=source[a/ST_BLOCK]))) return -4;
#endif
            if (a==0xbc000) {
                for (unsigned i=0xd00;i<0xd40;i++) actual[i]=255;
            }
            if (ota_rd32(meta+32+a/1024)!=0xf154670au) return -4;
#if !FROM_V20
            const uint8_t *page=retry ? actual : copy+(a-LAYOUT_STAGE);
            if (stock_crc(0,page,ST_BLOCK)!=source[256+(a-LAYOUT_STAGE)/ST_BLOCK]) return -4;
            continue;
#endif
        }
#if !FROM_V20
        if (!retry && a==0xe3000)
            for (unsigned i=0xd00;i<0xd40;i++) actual[i]=255;
#endif
        uint32_t old=stock_crc(0,actual,ST_BLOCK);
        if ((!retry && old!=source[a/ST_BLOCK]) || !layout_check_head(LDR_APP_LO,a,old)) return -4;
        if (a>=LAYOUT_STAGE && a<ST_SAVED) {
            if (old!=source[a/ST_BLOCK]) return -4;
            continue;
        }
        if (a>=ST_SAVED && (a<ST_BANK || a>=ST_END)) {
            if (old!=source[a/ST_BLOCK] || !expected(a,actual)) return -4;
            continue;
        }
        if (a>=vm && a<LAYOUT_STAGE && !(backup && lib4_vm(a))) {
            uint32_t want=(!backup && a==vm) ? stock_crc(0,journal,ST_BLOCK) : 0xf154670au;
            if (ota_rd32(meta+32+a/1024)!=want) return -4;
            continue;
        }
        if (receive(a,target,ST_BLOCK) || !expected(a,target) || pending(target+0xf00)) return -3;
        if (a<sizeof boot) {
            if (!layout_check_head(start,a,stock_crc(0,target,ST_BLOCK))) return -5;
            for (unsigned i=0;i<ST_BLOCK;i++) boot[a+i]=target[i];
        }
        if (!backup) {
            if (a<vm) image=stock_crc(image,target,ST_BLOCK);
            if (a>=ST_BANK) bank=stock_crc(bank,target,a==0xfc000 ? 7370-4096 : ST_BLOCK);
        } else if (a>=start && (a==start || a-start<end)) {
            unsigned off=a-start, skip=off ? 0 : 32;
            ldr_sfc(target,ST_BLOCK,off,key);
            if (!off) {
                end=ota_rd32(target+8); sum=ota_rd16(target+2);
                if (end<0x120 || end>vm-start || ota_rd16(target)!=ota_crc16(target+2,30,0) ||
                    ota_rd32(target+4)!=0x2000120 || ota_rd32(target+40)!=0x47740-start ||
                    ota_rd32(target+100)!=vm || ota_rd32(target+164)!=0xbe000 ||
                    ota_rd32(target+196)!=ST_BANK) return -5;
            }
            unsigned n=end-off>ST_BLOCK ? ST_BLOCK : end-off;
            crc=ota_crc16(target+skip,n-skip,crc);
        }
        ldr_progress(a,ST_META);
    }
    if (backup ? crc!=sum : (image!=(start==0x6000 ? 0xbecd09d2 : 0x9d4b2065) || bank!=0x178e91dc)) return -5;
    return retry ? 1 : 0;
}

static int layout_bind(void)
{
#if FROM_V20
    if (ldr_prog(LAYOUT_PIN,stage,64)) return -7;
#else
    if (ldr_prog(PRIMARY_PIN,stage,64) || ldr_fread(PRIMARY_PIN,actual,64) ||
        !ota_memeq(actual,stage,64)) return -7;
    uint8_t *copy=stage+ST_BLOCK;
    for (unsigned i=0;i<64;i++) copy[0x2d00+i]=stage[i];
    // Publish the alternate only after verifying all three pages,
    // including the pin and every byte after the restart record CRC.
    uint16_t crc=ota_rd16(copy+0x2f00);
    ota_wr16(copy+0x2f00,0xffff);
    for (unsigned off=0;off<3*ST_BLOCK;off+=ST_BLOCK)
        if (!matches(LAYOUT_STAGE+off,copy+off) && program(LAYOUT_STAGE+off,copy+off)) return -7;
    ota_wr16(copy+0x2f00,crc);
    if (ldr_prog(BACKUP_RECORD,copy+0x2f00,2) || !matches(0xbc000,copy+0x2000)) return -7;
#endif
    return ldr_fread(LAYOUT_PIN,actual,64) || !ota_memeq(actual,stage,64) ? -7 : 0;
}

static int stock_session(void)
{
    int rc=layout_preflight();
    if (rc<0 || (!rc && (rc=layout_bind()))) return rc;
    uint32_t vm=meta[20] ? 0xa3000 : ota_rd16(meta+22)==0x6000 ? 0x9f000 : 0xa5000;
#if !FROM_V20
    // The SPL scans downwards. Retire E4 before replacing its E0 loader.
    if (receive(0xe4000,target,ST_BLOCK) || !expected(0xe4000,target)) return -8;
    if (!matches(0xe4000,target) && program(0xe4000,target)) return -9;
#endif
    // Keep the original boot window intact through all transport operations.
    for (unsigned a=0x6000;a<ST_END;a+=ST_BLOCK) {
        if ((a>=LAYOUT_STAGE && a<ST_BANK) || (!FROM_V20 && a==0xe4000)) continue;
        if (a>=vm && a<LAYOUT_STAGE && !(meta[20] && lib4_vm(a))) {
            if (!meta[20] && a==vm) {
                if (!matches(a,journal) && program(a,journal)) return -9;
            } else if (ldr_fread(a,actual,ST_BLOCK) || (!erased(actual,ST_BLOCK) && ldr_erase(a))) return -9;
        } else {
            if (receive(a,target,ST_BLOCK) || !expected(a,target)) return -8;
            if (!matches(a,target) && program(a,target)) return -9;
        }
        ldr_progress(a,ST_META);
    }
    for (unsigned a=0x6000;a<ST_META;a+=ST_BLOCK) {
        if (a>=LAYOUT_STAGE && a<ST_SAVED) continue;
        if (ldr_fread(a,actual,ST_BLOCK) || !expected(a,actual)) return -10;
        ldr_progress(a,ST_META);
    }
    if (!matches(0xff000,key_mac)) return -10;
    // Critical section. Sector zero contains JLFS and is published last.
    // A torn SPL requires independent recovery, never assume MIDI Resume.
    for (unsigned end=sizeof boot;end;end-=ST_BLOCK) {
        unsigned a=end-ST_BLOCK;
        if (!expected(a,boot+a) || (!matches(a,boot+a) && program(a,boot+a))) return -12;
    }
    for (unsigned a=0;a<sizeof boot;a+=ST_BLOCK)
        if (!matches(a,boot+a)) return -12;
    for (unsigned end=ST_SAVED;end>LAYOUT_STAGE;) {
        end-=ST_BLOCK;
        if (ldr_erase(end) || ldr_fread(end,actual,ST_BLOCK) || !expected(end,actual)) return -11;
    }
    if (!matches(0xff000,key_mac)) return -10;
    ldr_record_clear();
    (void)ota_read(0xf0000000u,target,8);
    return 0;
}
