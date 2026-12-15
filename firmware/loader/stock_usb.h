/* SPDX-License-Identifier: GPL-3.0-only
 * The stock service runs with audio stopped. Reuse the two-pass USB NOR
 * protocol. No host-selected write address, data or erase command.
 */
static int stock_leave(void)
{
    // Cancel only an intact first stage. Once the app directory has been
    // invalidated the only possible operation is to resume the restore.
    uint32_t key;
    if (ldr_head_ok() || ldr_chip_key(&key) || (fl_jedec_ram()&255)!=20 ||
        ldr_fread(OTA_RES,actual,80) || !pending(actual) || !ota_rd16(actual) ||
        ota_rd32(actual+72)!=OTA_AREA || !ota_memeq(actual+8,(const uint8_t *)"ota-FM-1_015",12) ||
        ldr_fread(OTA_AREA,actual,32) || ota_rd32(actual+4)!=OTA_AREA ||
        ota_rd16(actual)!=ota_crc16(actual+2,30,0) ||
        !ota_memeq(actual+16,(const uint8_t *)"LOADER.BIN",11) ||
        ldr_fread(0x4000,actual,32)) return 0;
    ldr_sfc(actual,32,0,key);
    uint32_t end=ota_rd32(actual+8), sum=ota_rd16(actual+2), crc=0;
    if (ota_rd16(actual)!=ota_crc16(actual+2,30,0) || end<0x120 || end>0x9f000 ||
        !ota_memeq(actual+16,(const uint8_t *)"app_area_head",14)) return 0;
    for (uint32_t i=32;i<end;) {
        unsigned n=end-i>ST_BLOCK ? ST_BLOCK : end-i;
        if (ldr_fread(0x4000+i,actual,n)) return 0;
        ldr_sfc(actual,n,i,key);
        crc=ota_crc16(actual,n,crc);
        i+=n;
        ldr_progress(i,end);
    }
    uint8_t zero[2]={0,0};
    return crc==sum && !ldr_prog(OTA_RES,zero,2) && !ldr_fread(OTA_RES,actual,2) && !ota_rd16(actual);
}

static int stock_usb(unsigned decoded)
{
    static uint32_t owner, next;
    if (decoded!=14 || ota_dec[2]!=0x48) return 0;
    const uint8_t *p=ota_dec+6;
    unsigned op=p[0], page=ota_rd16(p+5), count=8;
    uint32_t token=ota_rd32(p+1);
    if (!token || (op!=9 && op!=61 && op!=62)) return 0;
    uint8_t reply[136]={0};
    for (unsigned i=0;i<7;i++) reply[i]=p[i];
    int leave=0;
    if (op==9 && !page) {
        reply[8]=16;
        reply[14]=64;
        count=15;
    } else if (op==62 && page==0x5354) {
#if COMPUTE_BACKUP
        // Once a restore is bound, the only way out is verified completion.
        if (!ldr_fread(BACKUP_TAG,actual,64) && erased(actual,64))
#endif
            leave=stock_leave();
        reply[7]=leave ? 0 : 5;
    } else if (op!=61) return 0;
    else if (page==65535) {
        owner=token;
        next=0;
        ota_wr32(reply+8,fl_jedec_ram());
        ota_wr32(reply+12,ST_META);
        count=16;
    } else if (page==65534 && token==owner) owner=0;
    else if (owner==token && page<16384 && (page==next || page+1==next)) {
        if (ldr_fread((page%8192)*128,reply+8,128)) reply[7]=8;
        else { count+=128; next=page+1; }
    } else reply[7]=5;
    ota_send_msg(0x49,reply,count);
    return leave;
}
