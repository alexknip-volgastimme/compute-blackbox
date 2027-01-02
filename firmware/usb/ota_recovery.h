// SPDX-License-Identifier: GPL-3.0-only
// Foreground only. The inactive transfer buffer is available at boot and
// under the same exclusive pause as a NOR snapshot.
enum { OTA_PENDING=1, OTA_UNKNOWN, OTA_IO, OTA_PARTIAL };
#ifndef FELUCCA_LOADER
static uint32_t ota_device;
#endif
static uint16_t ota_body;

static int ota_blank(const uint8_t *p,unsigned n)
{
    while (n--) if (*p++!=255) return 0;
    return 1;
}

#ifndef FELUCCA_LOADER
// The relocated outer header no longer contains the package checksum.
// Validate the inner image exactly as packed by mkloader, one independent
// block at a time, before treating even a retired loader as disposable.
static int ota_payload(unsigned size,unsigned length,unsigned sum)
{
    uint8_t *p=OTA_SCRATCH, *out=p+4096;
    unsigned crc=0;
    for (unsigned pos=64;pos<size;) {
        if (size-pos<8 || ota_fread(OTA_AREA+pos,p,8)) return 0;
        unsigned n=ota_rd32(p), raw=ota_rd32(p+4), i=0, w=0;
        pos+=8;
        if (!n || n>4096 || n>size-pos || !raw || raw>4096 || raw>length ||
            ota_fread(OTA_AREA+pos,p,n)) return 0;
        while (i<n) {
            unsigned tag=p[i++], off=0;
            for (unsigned match=0;match<2;++match) {
                unsigned len=match ? tag&15 : tag>>4;
                if (match) {
                    if (i==n) break;
                    if (n-i<2) return 0;
                    off=ota_rd16(p+i);
                    if (!off || off>w) return 0;
                    i+=2;
                }
                if (len==15) {
                    do {
                        if (i==n) return 0;
                        len+=p[i++];
                    } while (p[i-1]==255);
                }
                if (match) len+=4;
                if (len>raw-w || (!match && len>n-i)) return 0;
                while (len--) {
                    out[w]=match ? out[w-off] : p[i++];
                    ++w;
                }
            }
        }
        if (w!=raw) return 0;
        crc=ota_crc16(out,w,crc);
        length-=w;
        pos+=n;
    }
    return !length && crc==sum;
}

// Check the published directory, entire code slot (including padding),
// tool and nested configuration. A readable identity cannot authorize a write.
static int ota_complete(void)
{
    const uint8_t *a=fm1_xip_ptr(M6_APP_LO);
    if (!store_image_layout(a)) return 0;
    unsigned end=ota_rd32(a+8), cfg=ota_rd32(a+end+8);
    if (end+cfg<=M6_STORE_LO-M6_APP_LO-256 ||
        ota_crc16(a+32,end-32,0)!=ota_rd16(a+2) ||
        ota_crc16(a+288,M6_APP_SLOT,0)!=ota_rd16(a+34) ||
        ota_crc16(a+end+32,cfg-32,0)!=ota_rd16(a+end+2)) return 0;
    // Reread through SPI independently of the XIP cache.
    for (unsigned i=0;i<end+cfg;i+=256) {
        uint8_t *p=OTA_SCRATCH;
        if (ota_fread(M6_APP_LO+i,p,256)) return 0;
        for (unsigned j=0;j<256;j+=32)
            ota_jl_enc_k(p+j,32,0x980f^((i+j)>>2));
        unsigned left=end+cfg-i;
        if (memcmp(p,a+i,left<256 ? left : 256)) return 0;
        if (left<256) {
            for (unsigned j=0;j<256;j+=32)
                ota_jl_enc_k(p+j,32,0x980f^((i+j)>>2));
            if (!ota_blank(p+left,256-left)) return 0;
        }
        fm1_wdt_feed();
    }
    return 1;
}
#endif

static int ota_inspect(void)
{
    uint8_t *p=OTA_SCRATCH;
    if (ota_fread(0xbcd00,p,64)) return OTA_IO;
    if (!ota_blank(p,64)) return OTA_UNKNOWN;
    for (unsigned i=0x1f00;i<0xff000;i+=4096) {
        if (i==OTA_RES) continue;
        if (ota_fread(i,p,80)) return OTA_IO;
        if (ota_rd16(p+6)==0x5441 && ota_rd16(p)==ota_crc16(p+2,78,0)) return OTA_UNKNOWN;
    }
    if (ota_fread(OTA_RES,p,256)) return OTA_IO;
    int blank=ota_blank(p,256), live=!blank && ota_rd16(p);
    if (!blank) {
        if ((live && ota_rd16(p)!=ota_crc16(p+2,78,0)) ||
            ota_rd32(p+2)!=0x5a015a0d || ota_rd16(p+6)!=0x5441 ||
            memcmp(p+8,"ota-FM-1_015",12) || ota_rd32(p+72)!=OTA_AREA ||
            !ota_blank(p+112,144)) return OTA_UNKNOWN;
        for (unsigned i=20;i<112;++i)
            if ((i<72 || i>=76) && p[i]) return OTA_UNKNOWN;
    }
    if (ota_fread(OTA_AREA,p,136)) return OTA_IO;
    if (blank && ota_blank(p,136)) {
        for (unsigned i=0;i<OTA_AREA_LEN;i+=256) {
            if (ota_fread(OTA_AREA+i,p,256)) return OTA_IO;
            if (!ota_blank(p,256)) return OTA_UNKNOWN;
        }
        return 0;
    }
    unsigned size=ota_rd32(p+8);
    if (size<136 || size>0x3d00 || ota_rd16(p)!=ota_crc16(p+2,30,0) ||
        ota_rd16(p+2)!=65535 || ota_rd32(p+4)!=OTA_AREA ||
        ota_rd32(p+12)!=0xffffff41 || memcmp(p+16,"LOADER.BIN",11) ||
        ota_rd16(p+32)!=ota_crc16(p+34,30,0) || ota_rd32(p+40)!=0x1c0a800 ||
        ota_rd32(p+36)>0x14000 || memcmp(p+48,"usb_hid_ota.bin",16)) return OTA_UNKNOWN;
    unsigned i=72;
    int service=0;
    for (;i+20<=136;++i) {
        if (!memcmp(p+i,compute_modern ? "FELUCCA-LOADER-1UFS8" : "FELUCCA-LOADER-1UFS7",20)) break;
        // A completed native restore leaves a zero CRC and its paired
        // digest. Never reinterpret an active migration as ordinary OTA.
        if (!blank && !live && (!memcmp(p+i,compute_modern ? "FELUCCA-LOADER-1RFS8" : "FELUCCA-LOADER-1RFS7",20) ||
            !memcmp(p+i,compute_modern ? "FELUCCA-LOADER-1RFS5" : "FELUCCA-LOADER-1RFS2",20))) {
            service=1;
            break;
        }
    }
    if (i+20>136) return OTA_UNKNOWN;
#ifndef FELUCCA_LOADER
    if (!ota_payload(size,ota_rd32(p+36),ota_rd16(p+34))) return OTA_UNKNOWN;
#endif
    unsigned crc=0;
    for (i=32;i<OTA_RES-OTA_AREA;) {
        unsigned n=OTA_RES-OTA_AREA-i;
        if (n>256) n=256;
        if (i<0x3d00 && i+n>0x3d00) n=0x3d00-i;
        if (ota_fread(OTA_AREA+i,p,n)) return OTA_IO;
        unsigned data=i>=size ? 0 : size-i<n ? size-i : n;
        crc=ota_crc16(p,data,crc);
        if (service && i==0x3d00 && !ota_blank(p,64)) {
            for (unsigned j=0;j<32;++j)
                if ((p[j]^p[j+32])!=255) return OTA_UNKNOWN;
            data=64;
        }
        if (!ota_blank(p+data,n-data)) return OTA_UNKNOWN;
        i+=n;
    }
    if (!live) return 0;
    ota_body=crc;
#ifdef FELUCCA_LOADER
    return OTA_PENDING;
#else
    return ota_complete() ? OTA_PENDING : OTA_PARTIAL;
#endif
}
