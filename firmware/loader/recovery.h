// SPDX-License-Identifier: GPL-3.0-only
// Only linked into the temporary USB service, never the app or regular OTA.
static int recovery_record(void)
{
    uint8_t r[80];
    return !ldr_fread(OTA_RES,r,sizeof r) && ota_rd16(r) && ota_rd16(r)==ota_crc16(r+2,78,0) &&
        ota_rd16(r+6)==0x5441 && ota_rd32(r+72)==OTA_AREA;
}

#if RECOVERY_CAPTURE
// Two sequential passes with the same framing as nor_dump.h. Before page 0
// remove only the temporary service from scratch. The app is still intact.
static int recovery_capture(unsigned n)
{
    static uint32_t owner, next, ready;
    uint8_t reply[136];
    if (n!=14 || ota_dec[2]!=0x48 || ota_dec[6]!=61) return 0;
    uint32_t token=ota_rd32(ota_dec+7), page=ota_rd16(ota_dec+11);
    unsigned count=8;
    memcpy(reply,ota_dec+6,7);
    reply[7]=5;
    if (token && page==65535) {
        uint32_t id=fl_jedec_ram();
        if ((id&255)!=20 || ldr_head_ok()) return -1;
        if (!ready) {
            if (!recovery_record()) return -1;
            for (unsigned end=OTA_AREA+OTA_AREA_LEN; end>OTA_AREA; end-=4096) {
                if (ldr_erase(end-4096)) return -1;
                ldr_progress(0,0);
            }
            ready=1;
        }
        owner=token;
        next=0;
        ota_wr32(reply+8,id);
        ota_wr32(reply+12,0x100000);
        reply[7]=0;
        count=16;
    } else if (token && token==owner) {
        if (page==65534) reply[7]=0;
        else if (page<16384 && (page==next || page+1==next)) {
            if (ldr_fread((page%8192)*128,reply+8,128)) return -1;
            next=page+1;
            reply[7]=0;
            count=136;
        }
    }
    ota_send_msg(0x49,reply,count);
    return page==65534 && !reply[7];
}
#else
// The same host-pull protocol as OTA. The 4 KiB prefix contains checksums,
// never keys. Only the audited target windows are addressable by this service.
static uint32_t recovery_crc(const uint8_t *p, unsigned n)
{
    uint32_t c=~0u;
    while (n--) {
        c^=*p++;
        for (unsigned j=0;j<8;j++) c=(c>>1)^((0u-(c&1u))&0xedb88320u);
    }
    return ~c;
}

static int recovery_vm(unsigned i)
{
    return i==0xa4 || (i>=0xa6 && i<0xba);
}

static int recovery_sector(unsigned i,int expanded)
{
    if (expanded && (recovery_vm(i) || i==0xe5 || (i>=0xf0 && i<0xf6) || i==0xfb || i==0xfc)) return 1;
    return (i>=4 && i<0xa3) || (i>=0xbf && i<0xdf) || (i>=0xe7 && i<0xee) || (i>=0xf6 && i<0xfb);
}

static int recovery_fetch(unsigned i,uint8_t *buf,uint32_t expected)
{
    for (unsigned off=0;off<4096;off+=512)
        if (ota_read((i+1)*4096+off,buf+off,512)) return -1;
    return recovery_crc(buf,4096)!=expected;
}

enum { RECOVERY_PIN_LEN=40 }; // target digest + sector table CRC + layout flags
static int recovery_lib4(const uint8_t *d)
{
    return ota_rd32(d)==0x3442494c && ota_rd32(d+4)==~ota_rd32(d+8) &&
        ota_crc16(d+4,3036,0)==ota_rd32(d+3040);
}

static int recovery_session(void)
{
    static uint8_t plan[4096], buf[4096], old[4096], changed[256];
    uint32_t key, id=fl_jedec_ram();
    if (!recovery_record() || ldr_head_ok() || ldr_chip_key(&key) || key!=0x980f || (id&255)!=20) return 1;
    for (unsigned off=0;off<4096;off+=512)
        if (ota_read(off,plan+off,512)) return 2;
    if (!ota_memeq(plan,(const uint8_t*)"CNORUSB1",8) || ota_rd32(plan+8)!=id ||
        recovery_crc(plan+64,1024)!=ota_rd32(plan+44) ||
        recovery_crc(plan,4092)!=ota_rd32(plan+4092)) return 3;
    // Bit 0/1: source/destination already uses the additional sectors.
    unsigned flags=ota_rd32(plan+48);
    if (flags>3 || (flags && id!=0x856014)) return 3;
    // Pin the transaction in the unused page immediately before the OTA
    // record. The service build must fit below that page.
    const unsigned pin=OTA_RES-256;
    if (ldr_fread(pin,old,RECOVERY_PIN_LEN)) return 4;
    int resume=ota_memeq(plan+12,old,RECOVERY_PIN_LEN);
    // Loss of power during the pin write can leave only some zero bits.
    // Finish that same pin only after checking every original sector again.
    for (unsigned j=0;j<RECOVERY_PIN_LEN;j++) if ((old[j]&plan[12+j])!=plan[12+j]) return 5;
    unsigned layouts=0;
    for (unsigned i=0;i<256;i++) {
        changed[i]=0;
        if (i>=0xe0 && i<0xe5) continue;
        if (ldr_fread(i*4096,old,4096)) return 4;
        ldr_progress(i,256);
        uint32_t want=ota_rd32(plan+64+4*i);
        if (flags && i<4) {
            // Physical Black Box SPL only. Exclude head and per-device cfg.
            static const uint32_t spl_crc[]={0x4901f098,0xad33c114,0xaa160f5e,0xb83bcea1};
            unsigned start=i ? 0 : 160;
            if (recovery_crc(old+start,(i==3 ? 0x8d0 : 4096)-start)!=spl_crc[i]) return 6;
        }
        if (!recovery_sector(i,flags)) {
            if (recovery_crc(old,4096)!=want) return 6;
            continue;
        }
        if ((recovery_vm(i) || i==0xe7 || i==0xe8) && ota_rd32(old)==0x55aaaa55u) return 6;
        if (!resume && recovery_crc(old,4096)!=ota_rd32(plan+1088+4*i)) return 7;
        if (recovery_fetch(i,buf,want)) return 8;
        changed[i]=!ota_memeq(old,buf,4096);
        if (i==4) {
            ldr_sfc(buf,96,0,key);
            if (ota_crc16(buf+2,30,0)!=ota_rd16(buf) || ota_rd32(buf+4)!=0x02000120 ||
                !ota_memeq(buf+16,(const uint8_t*)"app_area_head",14) || ota_rd32(buf+36)!=0x120 ||
                (ota_rd32(buf+40)!=0x3a740 && ota_rd32(buf+40)!=0x3b740 && ota_rd32(buf+40)!=0x43740)) return 9;
        }
        if (i==0xbf || i==0xc0) {
            if (recovery_lib4(old)) layouts|=1;
            if (recovery_lib4(buf)) layouts|=2;
        }
        if (recovery_vm(i)) {
            for (unsigned j=0;j<4096;j++) {
                if (!resume && (!(flags&1) || j>=3840) && old[j]!=255) return 6;
                if ((!(flags&2) || j>=3840) && buf[j]!=255) return 9;
            }
        }
        if (i>=0xa3 && ota_rd16(buf+0xf06)==0x5441 && ota_rd16(buf+0xf00) &&
            ota_crc16(buf+0xf02,78,0)==ota_rd16(buf+0xf00)) return 9;
        if ((recovery_vm(i) || i==0xe7 || i==0xe8) && ota_rd32(buf)==0x55aaaa55u) return 9;
    }
    // A resumed migration can already have replaced both source copies.
    if (((layouts^flags)&(resume ? 2 : 3))!=0) return 6;
    if (!resume && (ldr_prog(pin,plan+12,RECOVERY_PIN_LEN) || ldr_fread(pin,old,RECOVERY_PIN_LEN) || !ota_memeq(plan+12,old,RECOVERY_PIN_LEN))) return 10;
    for (unsigned i=256;i-- >4;) {
        if (!changed[i] || !recovery_sector(i,flags)) continue;
        if (recovery_fetch(i,buf,ota_rd32(plan+64+4*i))) return 8;
        if (ldr_erase(i*4096)) return 11;
        for (unsigned j=0;j<4096;j+=256)
            if (ldr_prog(i*4096+j,buf+j,256)) return 12;
        if (ldr_fread(i*4096,old,4096) || !ota_memeq(buf,old,4096)) return 13;
        ldr_progress(256-i,256);
    }
    for (unsigned i=0;i<256;i++) {
        if (i>=0xe0 && i<0xe5) continue;
        if (ldr_fread(i*4096,old,4096) || recovery_crc(old,4096)!=ota_rd32(plan+64+4*i)) return 14;
        ldr_progress(i,256);
    }
    // Invalidate the verified service record before erasing the sector
    // containing its transaction pin. A torn erase cannot lose a live pin.
    memset(buf,0,8);
    if (ldr_prog(OTA_RES,buf,8) || ldr_fread(OTA_RES,old,8) || !ota_memeq(old,buf,8)) return 15;
    if (ldr_erase(OTA_RES&~4095u) || ldr_fread(OTA_RES,old,80) || ota_rd16(old)!=65535) return 15;
    ldr_record_clear();
    ota_read(0xf0000000,old,8);
    return 0;
}
#endif
