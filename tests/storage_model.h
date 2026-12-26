// SPDX-License-Identifier: GPL-3.0-only
// Run the installer's actual commands through the firmware dispatcher and NOR model.
#define BUILD_ID "abcdef123456"
static uint8_t storage_ack[144];
static unsigned storage_ack_size;
static void ota_wr32(uint8_t *p,uint32_t v) { memcpy(p,&v,4); }
static int ota_send_msg(unsigned cmd,const uint8_t *p,unsigned n)
{
    assert(cmd==FX_REPLY && n<=sizeof storage_ack);
    storage_ack_size=n;
    memcpy(storage_ack,p,n);
    return 0;
}
enum { SXQ=64 };
static unsigned so_r,so_w;
#include "../firmware/usb/m6_service.h"
#undef BUILD_ID

static int storage_model(void)
{
    memset(nor,0xff,sizeof nor);
    store_supported=require_drained=1;
#if COMPUTE_LIB6
    provision();
#elif COMPUTE_UNIFIED
    StoreDirectory dir={.revision=1};
    assert(!store_commit(&dir));
#endif
    assert(!llp_boot() && !store_mount());
    LlpPreset preset=llp_edit;
    preset.slot[3].id=0xdeadbeef; // missing module with a preserved scene assignment
    preset.slot[3].reserved[0]='W';
    preset.slot[3].reserved[1]='4';
    preset.extra[3][0]=17;
    preset.midi[0]=(LlpMapping){1,30,3,2};
    preset.enabled[2]=8;
    preset.long_tap_unmuted=1;
    assert(!llp_write(39,2,&preset));
    assert(!prefs_write(LIVE_LOGO_OFF));
    assert(!fx_publish(&fx_live));
    assert(!llp_apply(39));
    uint8_t p[640];
    uint16_t n;
    while (fread(&n,sizeof n,1,stdin)==1) {
        assert(n>=7 && n<=sizeof p && fread(p,1,n,stdin)==n);
        if (!store_service(p,n+7)) {
            memcpy(storage_ack,p,7);
            storage_ack[7]=fx_request(p,n);
            storage_ack_size=8;
        }
        n=storage_ack_size;
        assert(fwrite(&n,sizeof n,1,stdout)==1 && fwrite(storage_ack,1,n,stdout)==n);
        fflush(stdout);
    }
    return 0;
}
