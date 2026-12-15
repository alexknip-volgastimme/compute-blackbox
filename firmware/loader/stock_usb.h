/* SPDX-License-Identifier: GPL-3.0-only
 * The stock service runs with audio stopped. Use the negotiated USB NOR
 * protocol. No host-selected write address, data or erase command.
 */
#ifndef FROM_V20
#define FROM_V20 0
#endif
static int stock_leave(void)
{
    // Cancel only an intact first stage. Once the app directory has been
    // invalidated the only possible operation is to resume the restore.
#if FROM_V20
    const uint32_t record=BACKUP_RECORD, base=0xba000;
#if COMPUTE_SERVICE_V4
#define FACTORY_PREFIX "ota-BlackBox_"
#else
#define FACTORY_PREFIX "ota-BlackBox_020"
#endif
#else
    const uint32_t record=OTA_RES, base=OTA_AREA;
#define FACTORY_PREFIX "ota-FM-1_015"
#endif
    const char *id=FACTORY_PREFIX;
    uint32_t key;
    if (ldr_head_ok() || ldr_chip_key(&key) || (fl_jedec_ram()&255)!=20 ||
        ldr_fread(record,actual,80) || !pending(actual) || !ota_rd16(actual) ||
        ota_rd32(actual+72)!=base || !ota_memeq(actual+8,(const uint8_t *)id,sizeof FACTORY_PREFIX-1) ||
        ldr_fread(base,actual,32) || ota_rd32(actual+4)!=base ||
        ota_rd16(actual)!=ota_crc16(actual+2,30,0) ||
        !ota_memeq(actual+16,(const uint8_t *)"LOADER.BIN",11) ||
        ldr_fread(LDR_APP_LO,actual,32)) return 0;
    ldr_sfc(actual,32,0,key);
    uint32_t end=ota_rd32(actual+8), sum=ota_rd16(actual+2), crc=0;
    if (ota_rd16(actual)!=ota_crc16(actual+2,30,0) || end<0x120 || end>(FROM_V20 ? 0xa5000 : 0xa3000)-LDR_APP_LO ||
        !ota_memeq(actual+16,(const uint8_t *)"app_area_head",14)) return 0;
    for (uint32_t i=32;i<end;) {
        unsigned n=end-i>ST_BLOCK ? ST_BLOCK : end-i;
        if (ldr_fread(LDR_APP_LO+i,actual,n)) return 0;
        ldr_sfc(actual,n,i,key);
        crc=ota_crc16(actual,n,crc);
        i+=n;
        ldr_progress(i,end);
    }
    uint8_t zero[2]={0,0};
    if (crc!=sum) return 0;
#if FROM_V20
#if COMPUTE_SERVICE_V4
    // The local application, never the host, specifies its VM origin.
    if (ldr_fread(LDR_APP_LO+96,actual,32)) return 0;
    ldr_sfc(actual,32,96,key);
    uint32_t vm=ota_rd32(actual+4);
    if (ota_rd16(actual)!=ota_crc16(actual+2,30,0) || !ota_memeq(actual+16,(const uint8_t *)"VM",3) ||
        vm<0x9f000 || vm>ST_VM || vm%ST_BLOCK || end>vm-LDR_APP_LO ||
        ota_rd32(actual+8)!=0xbe000-vm) return 0;
#else
    const uint32_t vm=ST_VM;
#endif
    // Undo the factory OTA VM move locally. A retry may complete a
    // partially programmed copy, but cannot replace an unrelated journal.
    if (ldr_fread(ST_SAVED,target,ST_BLOCK) || ota_rd32(target)!=0x55aaaa55 ||
        ldr_fread(vm,actual,ST_BLOCK)) return 0;
    for (unsigned i=0;i<ST_BLOCK;i++)
        if ((actual[i]&target[i])!=target[i]) return 0;
    for (unsigned end=ST_BLOCK;end;end-=256)
        if (ldr_prog(vm+end-256,target+end-256,256)) return 0;
    if (!matches(vm,target)) return 0;
#endif
    return !ldr_prog(record,zero,2) && !ldr_fread(record,actual,2) && !ota_rd16(actual);
}

static int stock_usb(unsigned decoded)
{
    static uint32_t owner;
#if !COMPUTE_SERVICE_V4
    static uint32_t next;
#endif
    if (decoded!=14 || ota_dec[2]!=0x48) return 0;
    const uint8_t *p=ota_dec+6;
    unsigned op=p[0], page=ota_rd16(p+5), count=8;
    uint32_t token=ota_rd32(p+1);
    if (!token || (op!=9 && op!=61 && op!=62)) return 0;
#if COMPUTE_SERVICE_V4
    uint8_t reply[OTA_REPLY_MAX]={0};
#else
    uint8_t reply[136]={0};
#endif
    for (unsigned i=0;i<7;i++) reply[i]=p[i];
    int leave=0;
    if (op==9 && !page) {
        reply[8]=16;
        reply[14]=64;
        count=15;
    } else if (op==62 && page==0x5354) {
#if COMPUTE_LAYOUT && !FROM_V20
        if (!ldr_fread(PRIMARY_PIN,actual,64) && erased(actual,64) &&
            !ldr_fread(BACKUP_RECORD,actual,80) && !pending(actual))
#elif COMPUTE_LAYOUT
        if (!ldr_fread(LAYOUT_PIN,actual,64) && erased(actual,64))
#elif COMPUTE_SERVICE_V3 && !COMPUTE_BACKUP
        if (!ldr_fread(STOCK_PIN,actual,64) && erased(actual,64))
#endif
#if COMPUTE_BACKUP
        // Once a restore is bound, the only way out is verified completion.
        if (!ldr_fread(BACKUP_TAG,actual,64) && erased(actual,64))
#endif
            leave=stock_leave();
        reply[7]=leave ? 0 : 5;
    } else if (op!=61) return 0;
    else if (page==65535) {
        owner=token;
#if !COMPUTE_SERVICE_V4
        next=0;
#endif
        ota_wr32(reply+8,fl_jedec_ram());
        ota_wr32(reply+12,ST_META);
#if COMPUTE_SERVICE_V4
        reply[16]=4; // 512 byte pages and an independent physical CRC32 per sector
        count=17;
#else
        count=16;
#endif
    } else if (page==65534 && token==owner) owner=0;
#if COMPUTE_SERVICE_V4
    else if (owner==token && page<2048) {
        if (ldr_fread(page*512,reply+8,512)) reply[7]=8;
        else count+=512;
    } else if (owner==token && page<2304) {
        if (ldr_fread((page-2048)*ST_BLOCK,actual,ST_BLOCK)) reply[7]=8;
        else { ota_wr32(reply+8,stock_crc(0,actual,ST_BLOCK)); count+=4; }
#else
    else if (owner==token && page<16384 && (page==next || page+1==next)) {
        if (ldr_fread((page%8192)*128,reply+8,128)) reply[7]=8;
        else { count+=128; next=page+1; }
#endif
    } else reply[7]=5;
    ota_send_msg(0x49,reply,count);
    return leave;
}
