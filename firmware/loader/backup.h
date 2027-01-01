/* SPDX-License-Identifier: GPL-3.0-only
 * Restore a verified application and its layout-specific user ranges. The dedicated
 * service and its restart record stay in the app's reserved OTA window.
 */
#ifndef FROM_V20
#define FROM_V20 0
#endif
#if FROM_V20
#define BACKUP_TAG 0xbcd00u
#define BACKUP_RECORD 0xbcf00u
#else
#define BACKUP_TAG (OTA_AREA+0x3d00u)
#define BACKUP_RECORD OTA_RES
#endif

static int backup_range(uint32_t a)
{
#if COMPUTE_SERVICE_LIB6 && !FROM_V20
    // Panel preferences are identical on both sides. MIDI/EQ uses 9AF00.
    // Read and verify in place during conversion, allow same-layout Restore.
    if (a==0x9a000 && meta[25]!=meta[26]) return 0;
#endif
    return writable(a) && (FROM_V20 || ! (a>=OTA_AREA && a<OTA_AREA+OTA_AREA_LEN));
}

static int backup_check(uint32_t a, uint8_t *p)
{
    // E3 is reserved for a SHA-256 and its complement. On power loss a
    // partially programmed tag can only be completed with compatible bits.
#if FROM_V20
    if (a==0xbc000) {
        if (!pending(p+0xf00) || !ota_rd16(p+0xf00) || ota_rd32(p+0xf48)!=0xba000) return 0;
        for (unsigned j=0xd00;j<0xd40;j++) p[j]=255;
        return expected(a,p);
    }
    if (a>=OTA_AREA && a<OTA_AREA+OTA_AREA_LEN && !erased(p,ST_BLOCK)) return 0;
#else
    if (a==OTA_AREA+0x3000)
        return erased(p,0xd00) && erased(p+0xd40,0x2c0);
    if (a==OTA_RES-0xf00)
        return expected(a,p) && pending(p+0xf00) && ota_rd16(p+0xf00) && ota_rd32(p+0xf48)==OTA_AREA &&
            ota_memeq(p+0xf08,(const uint8_t *)"ota-FM-1_015",12);
#endif
    if (!expected(a,p)) return 0;
#if COMPUTE_SERVICE_LIB6
#if FROM_V20
    // A clean install has just two identical directories and one bank journal.
    if (a==0xbf000 || a==0xc0000) {
        if (ota_rd32(p)!=0x3642494cu || ota_rd32(p+4)!=1 || ota_rd32(p+8)!=~1u ||
            ota_rd32(p+3044)!=0x01900601 || ota_rd32(p+3060)!=1 ||
            p[3064] || p[3065]!=7 || !ota_memeq(p+3068,(const uint8_t *)"DEFAULT",7) ||
            ota_crc16(p+4,3376,0)!=ota_rd32(p+3380) || !erased(p+3384,712)) return 0;
    } else if (a==0x9a000) {
        if (!erased(p,3840) || ota_rd32(p+3840)!=0x3144494d ||
            stock_crc(0,p+3840,20)!=ota_rd32(p+3860) || !erased(p+3864,232)) return 0;
    } else if (a==0xa1000) {
        if (ota_rd32(p)!=0x364c4e4au || ota_rd32(p+12)!=1 ||
            stock_crc(0,p,176)!=ota_rd32(p+176) || !erased(p+180,3916)) return 0;
    } else if (a>=0x54000 && backup_range(a) && !erased(p,ST_BLOCK)) return 0;
#else
    if (a!=0x9a000 && backup_range(a) && a>=(meta[25]==6 ? 0x54000u : 0x48000u) &&
        !erased(p+3840,256)) return 0;
#endif
#endif
#if COMPUTE_SERVICE_V3
    if (meta[24] && lib4_vm(a) && (ota_rd32(p)==0x55aaaa55 ||
        ((meta[24]&2) && !erased(p+3840,256)))) return 0;
#endif
    if (a>=0x1000 && a<0xff000 && pending(p+0xf00)) return 0;
    if ((a==0xe7000 || a==0xe8000) && ota_rd32(p)==0x55aaaa55) return 0;
    // Some legacy units keep their only calibration in the first VM
    // sector. Neither restore nor resume may write any of these sectors.
    if (a==ST_SAVED && !erased(p,ST_BLOCK) && ota_rd32(p)!=0x55aaaa55) return 0;
    if (a==ota_rd32(meta+20) && ota_rd32(p)!=0x55aaaa55) return 0;
    if (a==0xbe000 && (ota_rd32(p)>>8!=0x6066 || (ota_crc16(p+4,6,0)&255)!=p[0])) return 0;
    return 1;
}

#if FACTORY_015
// #56. CRC32 of complete relocated sectors (including the erased tail).
// The source table is checked against physical Flash before the pin is written.
// SHA-256, RF calibration and the live Factory image are checked by the host.
static int previous_ota(uint32_t *source, int fresh)
{
    static const uint32_t loader[]={0x2087a77d,0x32260650,0xded6a177,0x0be34ff1,0x3c0bd357};
    uint8_t *r=actual+0xf00;
    uint32_t len=ota_rd32(r+44);
    if (!ota_memeq((uint8_t *)(source+0xb2),(const uint8_t *)loader,sizeof loader) ||
        source[0xb8]!=0xa16aa68f || source[0xb9]!=loader[1] ||
        !pending(r) || len<=4 || len>0xf00) return 0;
    // Pin the entire V20 request and erased slack, excluding its CRC and
    // normalizing only vmLen. The stored CRC covers the actual length.
    ota_wr32(r+44,0);
    if (stock_crc(0,r+2,254)!=0x795d2bf2) return 0;
    if (!fresh) return 1; // An interrupted erase can leave just the request.
    if (ota_rd32(actual)!=0x55aaaa55 || !erased(actual+len,0xf00-len)) return 0;
    for (unsigned i=4;i<len;) {
        unsigned n=ota_rd32(actual+i)>>20;
        if (!n || i+4+n>len || (ota_crc16(actual+i+4,n,0)&255)!=actual[i]) return 0;
        i+=4+n;
    }
    return 1;
}
#endif

static int backup_session(void)
{
    uint8_t tag[64];
    uint32_t key, end=0, sum=0, crc=0;
    if (receive(ST_META,meta,sizeof meta) || !ota_memeq(meta,(const uint8_t *)"CBKP0001",8) ||
        ota_rd32(meta+8)!=fl_jedec_ram() || meta[8]!=20 ||
        ota_rd32(meta+12)!=stock_crc(0,meta+32,1024) ||
        receive(ST_META+sizeof meta,tag,32) || ota_rd32(meta+16)!=stock_crc(0,tag,32) ||
        ldr_head_ok() || ldr_chip_key(&key) || key!=0x980f) return -1;
    uint32_t vm=ota_rd32(meta+20);
#if COMPUTE_SERVICE_LIB6 && FROM_V20
    if (vm!=ST_SAVED || meta[25]!=6 || meta[26] || meta[27]!=(LDR_APP_LO>>12)) return -4;
#else
    if (vm!=ST_SAVED && vm!=0xa3000 && vm!=0xa4000 && vm!=ST_VM) return -4;
#endif
#if COMPUTE_SERVICE_V3
    // Flags bind ownership of the expanded extents to the source and target.
    unsigned target_format=4, source_format=4;
#if COMPUTE_SERVICE_LIB6
#if FROM_V20
    target_format=6;
#else
    source_format=meta[26];
    target_format=meta[25];
    if (meta[24]!=3 || meta[27]!=(LDR_APP_LO>>12)) return -4;
#if FROM_LIB6
    if (source_format!=6 || (target_format!=5 && target_format!=6)) return -4;
#else
    if (source_format!=5 || target_format!=6) return -4;
#endif
#endif
#elif COMPUTE_SERVICE_LIB5 && !FROM_V20
    if (meta[25]) target_format=meta[25];
    if (meta[26]) source_format=meta[26];
#endif
    if (meta[24]>3 || (FROM_V20 && meta[24]!=2) ||
        (meta[24] && (vm==0xa4000 || !stock_geometry())) ||
        ota_rd32(meta+28)!=stock_crc(0,meta,28)) return -4;
    if (ldr_fread(BACKUP_TAG,actual,64)) return -3;
#if FACTORY_015
    // A torn pin precedes every erase. Recheck the whole source in that
    // case, normalizing only the pin bytes in the last service sector.
    for (unsigned i=0;i<32;i++) tag[i+32]=(uint8_t)~tag[i];
    int fresh=!ota_memeq(actual,tag,64);
#else
    int fresh=erased(actual,64);
#endif
    if (fresh && (meta[24]&1) && !user_directory_present(source_format)) return -4;
    uint32_t source[256];
    if (receive(ST_META+sizeof meta+32,(uint8_t*)source,sizeof source)) return -3;
#endif
    for (unsigned i=0;i<32;i++) tag[i+32]=(uint8_t)~tag[i];
    for (uint32_t a=0;a<ST_META;a+=ST_BLOCK) {
#if COMPUTE_SERVICE_V3
#if FACTORY_015
        if (fresh) {
            if (ldr_fread(a,actual,ST_BLOCK)) return -4;
            if (a==0xbc000) for (unsigned j=0xd00;j<0xd40;j++) actual[j]=255;
            if (stock_crc(0,actual,ST_BLOCK)!=source[a/ST_BLOCK]) return -4;
        }
#else
        if (fresh && (ldr_fread(a,actual,ST_BLOCK) || stock_crc(0,actual,ST_BLOCK)!=source[a/ST_BLOCK])) return -4;
#endif
#if FACTORY_015
        if (a==0xb7000 && source[0xb2]==0x2087a77d) {
            if (!fresh && ldr_fread(a,actual,ST_BLOCK)) return -4;
            if ((fresh || pending(actual+0xf00)) && !previous_ota(source,fresh)) return -4;
        } else {
#endif
        if (fresh && meta[24] && lib4_vm(a) && ota_rd32(actual)==0x55aaaa55) {
#if FROM_V20
            if (a==0xa4000 || ldr_fread(ST_SAVED,target,ST_BLOCK) ||
                !ota_memeq(actual,target,ST_BLOCK)) return -4;
#else
            return -4;
#endif
        }
#endif
        // Check the physical sectors too, even on an interrupted restore.
        if (backup_range(a) && (ldr_fread(a,actual,ST_BLOCK) ||
            pending(actual+0xf00) || ((a==0xe7000 || a==0xe8000) &&
            ota_rd32(actual)==0x55aaaa55))) return -4;
#if FACTORY_015
        }
#endif
        if (backup_range(a) ? receive(a,target,ST_BLOCK) : ldr_fread(a,target,ST_BLOCK)) return -3;
        if (!backup_check(a,target)) return -4;
        if (a>=LDR_APP_LO && (a==LDR_APP_LO || a-LDR_APP_LO<end)) {
            uint32_t off=a-LDR_APP_LO;
            if (!off && (ota_rd16(target)==0xffff || !ota_rd16(target))) return -5;
            ldr_sfc(target,ST_BLOCK,off,key);
            if (!off) {
#if COMPUTE_SERVICE_V3
#if COMPUTE_SERVICE_LIB6
                if (ota_rd32(target+40)!=(target_format==6 ? 0x53740 : 0x47740)-LDR_APP_LO ||
                    ota_rd32(target+8)>(target_format==6 ? 0x54000 : 0x48000)-LDR_APP_LO) return -5;
#else
                if ((ota_rd32(target+40)==0x47740-LDR_APP_LO) != !!(meta[24]&2)) return -5;
#endif
#endif
                end=ota_rd32(target+8);
                sum=ota_rd16(target+2);
                if (end<0x120 || end>0xa3000-LDR_APP_LO || ota_rd16(target)!=ota_crc16(target+2,30,0) ||
                    !ota_memeq(target+16,(const uint8_t *)"app_area_head",14) ||
                    ota_rd32(target+4)!=0x2000120 || ota_rd32(target+100)!=0xa3000 ||
                    ota_rd32(target+164)!=0xbe000 || ota_rd32(target+196)!=ST_BANK) return -5;
            }
            unsigned n=end-off>ST_BLOCK ? ST_BLOCK : end-off, skip=off ? 0 : 32;
            crc=ota_crc16(target+skip,n-skip,crc);
        }
        ldr_progress(a,ST_META);
    }
    if (crc!=sum || ldr_fread(BACKUP_TAG,actual,64)) return -5;
    for (unsigned i=0;i<64;i++)
        if ((actual[i]&tag[i])!=tag[i]) return -6;
    if (!ota_memeq(actual,tag,64) && (ldr_prog(BACKUP_TAG,tag,64) ||
        ldr_fread(BACKUP_TAG,actual,64) || !ota_memeq(actual,tag,64))) return -7;
    // The verified restart request remains live until all readbacks pass.
    uint8_t zero[2]={0,0};
    if (ldr_fread(LDR_APP_LO,actual,32)) return -7;
    ldr_sfc(actual,32,0,key);
    if (ota_rd16(actual)==ota_crc16(actual+2,30,0)) {
        if (ldr_prog(LDR_APP_LO,zero,2) || ldr_fread(LDR_APP_LO,actual,32)) return -7;
        ldr_sfc(actual,32,0,key);
        if (ota_rd16(actual)==ota_crc16(actual+2,30,0)) return -7;
    }
    if (ldr_erase(LDR_APP_LO) || ldr_fread(LDR_APP_LO,actual,ST_BLOCK) || !erased(actual,ST_BLOCK)) return -7;
    for (uint32_t a=LDR_APP_LO+ST_BLOCK;a<ST_META;a+=ST_BLOCK) {
        if (backup_range(a)) {
            int rc=install_sector(a);
            if (rc) return rc;
        }
    }
    for (uint32_t a=0;a<ST_META;a+=ST_BLOCK) {
        if (a==LDR_APP_LO) continue;
        if (ldr_fread(a,actual,ST_BLOCK) || !backup_check(a,actual)) return -10;
        ldr_progress(a,ST_META);
    }
    if (ldr_fread(BACKUP_TAG,actual,64) || !ota_memeq(actual,tag,64)) return -10;
#if COMPUTE_SERVICE_V3
    if ((meta[24]&2) && !user_directory_present(target_format)) return -10;
#endif
    int rc=install_sector(LDR_APP_LO);
    if (rc) return rc;
    if (ldr_prog(BACKUP_RECORD,zero,2) || ldr_fread(BACKUP_RECORD,actual,2) || ota_rd16(actual)) return -11;
#if FROM_V20
    for (unsigned a=0xbd000;a>0xba000;) {
        a-=ST_BLOCK;
        if (ldr_erase(a) || ldr_fread(a,actual,ST_BLOCK) || !erased(actual,ST_BLOCK)) return -11;
    }
#endif
    ldr_record_clear();
    (void)ota_read(0xf0000000u,target,8);
    return 0;
}
