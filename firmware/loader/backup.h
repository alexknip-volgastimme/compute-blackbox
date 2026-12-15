/* SPDX-License-Identifier: GPL-3.0-only
 * Restore only the legacy application and user ranges. The dedicated
 * service and its restart record stay in the app's reserved OTA window.
 */
#define BACKUP_TAG (OTA_AREA+0x3d00u)

static int backup_range(uint32_t a)
{
    return writable(a) && !(a>=OTA_AREA && a<OTA_AREA+OTA_AREA_LEN);
}

static int backup_check(uint32_t a, const uint8_t *p)
{
    // E3 is reserved for a SHA-256 and its complement. On power loss a
    // partially programmed tag can only be completed with compatible bits.
    if (a==OTA_AREA+0x3000)
        return erased(p,0xd00) && erased(p+0xd40,0x2c0);
    if (!expected(a,p)) return 0;
    if (a==OTA_RES-0xf00)
        return pending(p+0xf00) && ota_rd16(p+0xf00) && ota_rd32(p+0xf48)==OTA_AREA &&
            ota_memeq(p+0xf08,(const uint8_t *)"ota-FM-1_015",12);
    if (a>=0x1000 && a<0xff000 && pending(p+0xf00)) return 0;
    if ((a==0xe7000 || a==0xe8000) && ota_rd32(p)==0x55aaaa55) return 0;
    // Some legacy units keep their only calibration in the first VM
    // sector. Neither restore nor resume may write any of these sectors.
    if (a==ST_SAVED && !erased(p,ST_BLOCK) && ota_rd32(p)!=0x55aaaa55) return 0;
    if (a==ota_rd32(meta+20) && ota_rd32(p)!=0x55aaaa55) return 0;
    if (a==0xbe000 && (ota_rd32(p)>>8!=0x6066 || (ota_crc16(p+4,6,0)&255)!=p[0])) return 0;
    return 1;
}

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
    if (vm!=ST_SAVED && vm!=0xa3000 && vm!=0xa4000 && vm!=ST_VM) return -4;
    for (unsigned i=0;i<32;i++) tag[i+32]=(uint8_t)~tag[i];
    for (uint32_t a=0;a<ST_META;a+=ST_BLOCK) {
        // Check the physical sectors too, even on an interrupted restore.
        if (backup_range(a) && (ldr_fread(a,actual,ST_BLOCK) ||
            pending(actual+0xf00) || ((a==0xe7000 || a==0xe8000) &&
            ota_rd32(actual)==0x55aaaa55))) return -4;
        if (backup_range(a) ? receive(a,target,ST_BLOCK) : ldr_fread(a,target,ST_BLOCK)) return -3;
        if (!backup_check(a,target)) return -4;
        if (a>=0x4000 && (a==0x4000 || a-0x4000<end)) {
            uint32_t off=a-0x4000;
            if (!off && (ota_rd16(target)==0xffff || !ota_rd16(target))) return -5;
            ldr_sfc(target,ST_BLOCK,off,key);
            if (!off) {
                end=ota_rd32(target+8);
                sum=ota_rd16(target+2);
                if (end<0x120 || end>0x9f000 || ota_rd16(target)!=ota_crc16(target+2,30,0) ||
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
    if (ldr_fread(0x4000,actual,32)) return -7;
    ldr_sfc(actual,32,0,key);
    if (ota_rd16(actual)==ota_crc16(actual+2,30,0)) {
        if (ldr_prog(0x4000,zero,2) || ldr_fread(0x4000,actual,32)) return -7;
        ldr_sfc(actual,32,0,key);
        if (ota_rd16(actual)==ota_crc16(actual+2,30,0)) return -7;
    }
    if (ldr_erase(0x4000) || ldr_fread(0x4000,actual,ST_BLOCK) || !erased(actual,ST_BLOCK)) return -7;
    for (uint32_t a=0x5000;a<ST_META;a+=ST_BLOCK) {
        if (backup_range(a)) {
            int rc=install_sector(a);
            if (rc) return rc;
        }
    }
    for (uint32_t a=0;a<ST_META;a+=ST_BLOCK) {
        if (a==0x4000) continue;
        if (ldr_fread(a,actual,ST_BLOCK) || !backup_check(a,actual)) return -10;
        ldr_progress(a,ST_META);
    }
    if (ldr_fread(BACKUP_TAG,actual,64) || !ota_memeq(actual,tag,64)) return -10;
    int rc=install_sector(0x4000);
    if (rc) return rc;
    if (ldr_prog(OTA_RES,zero,2) || ldr_fread(OTA_RES,actual,2) || ota_rd16(actual)) return -11;
    ldr_record_clear();
    (void)ota_read(0xf0000000u,target,8);
    return 0;
}
