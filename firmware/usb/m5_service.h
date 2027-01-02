// SPDX-License-Identifier: GPL-3.0-only
#if COMPUTE_M6
#include "m6_service.h"
#endif
#if COMPUTE_BLE
#include "library_transfer.h"
_Static_assert(BT_EDITOR_REPLY >= STORE_REPLY_BYTES && BT_EDITOR_REQUEST >= 13+sizeof(MicroRecord),
               "BLE editor envelope");
static __attribute__((noinline,minsize)) void wireless_editor_service(void)
{
    uint8_t p[BT_EDITOR_REQUEST],reply[BT_EDITOR_REPLY];
    uint32_t generation;
    int authorized;
    unsigned n=bt_editor_take(p,&generation,&authorized);
    if (!n) return;
    unsigned size=1;
    reply[0]=FX_FORMAT;
    if (n==1 && !p[0]) {
        unsigned len=0;
        while (len<sizeof(product)-12 && FELUCCA_ID_PTR[len]) ++len;
        reply[0]=0;
        reply[1]=bt_editor_value_size();
        memcpy(reply+2,FELUCCA_ID_PTR,len);
        size=2+len;
    } else if (n==1 && p[0]==1) {
        // Also works when the central cached the original write/notify declaration.
        bt_editor_status(reply);
        size=6;
    } else if (n>=7) {
        memcpy(reply,p,7);
        size=8;
        unsigned op=p[0];
        int edit=op==ED_EDIT || op==CP_ACTION || (op==ED_MICRO && n>=13 && p[11]>=MP_LOAD);
        int upload=library_upload_op(op);
        int library_edit=op==FX_REMOVE || op==IR_REMOVE || op==FX_ACTIVATE;
        int allowed=op==FX_LIST || op==IR_LIST || op==FX_SLOT_COUNT ||
                    (op>=ED_STATE && op<=CP_ACTION) || op==ED_MICRO || op==ED_NAM_MODELS || op==ED_EVENTS ||
                    library_edit || upload;
#if COMPUTE_LIB6
        if (op==ED_BANK) { allowed=1; edit=1; }
#endif
#if COMPUTE_LIB6
        if (op==ED_MAINTENANCE) {
            reply[7]=authorized && bt_editor_owns(generation) ?
                maintenance_exchange(p,n,MAINTENANCE_BLE,generation) : 18;
        } else
#endif
        if (!allowed) reply[7]=19; // requires USB
        else if (upload || library_edit) reply[7]=wireless_library_request(p,n,generation,authorized);
        else if ((edit || op==ED_EVENTS) && !authorized) reply[7]=18;
        else if ((edit || op==ED_MICRO) && transfer_active()) reply[7]=20;
        else if (op==ED_EVENTS) {
            unsigned bytes=editor_events_request(&ble_events,p,n,reply,usb_ms,generation);
            if (bytes) size=bytes;
            else reply[7]=FX_FORMAT;
        } else {
            unsigned bytes=store_catalog_result(p,n,reply);
            if (bytes) size=bytes;
            else reply[7]=FX_FORMAT;
        }
#if COMPUTE_LIB6
        if (maintenance.token) maintenance_reply(p,n,MAINTENANCE_BLE,generation,reply[7]);
#endif
    }
    unsigned skip=n>=7 && p[0]==ED_EDIT && (p[6]&0x80) ? 7 : 0;
    bt_editor_finish(generation,reply+skip,size-skip);
}
#endif
#if COMPUTE_NOR_DUMP
#include "nor_dump.h"
#if OTA_RECOVERY
// USB only. No raw address, arbitrary data or erase primitive.
static __attribute__((noinline)) void ota_recovery_request(const uint8_t *p,unsigned n)
{
    uint8_t r[16];
    memcpy(r,p,7);
    r[7]=FX_FORMAT;
    if (fx_u16(p+5)==0x4f54 && n==7) {
        r[7]=FX_OK;
        r[8]=ota_hold;
        r[9]=flash_ok | (store_supported<<1) | ((store_ready && llp_ready)<<2);
        ota_wr32(r+10,ota_device);
        ota_wr16(r+14,ota_body);
        ota_send_msg(FX_REPLY,r,16);
        return;
    }
    if (fx_u16(p+5)==0x4f43 && n==13 && ota_hold==OTA_PENDING &&
        ota_device && fx_u32(p+7)==ota_device && fx_u16(p+11)==ota_body &&
        store_ready && llp_ready && store_supported && !maintenance.token && !transfer_active() &&
        !uac.alt && !uo.alt && !usb.ota_req && !usb.uboot_req && active_mode>=0) {
        unsigned generation=usb.resets;
        int mode=store_pause_audio();
        r[7]=FX_AUDIO_BUSY;
        if (mode>=0) {
            r[7]=FX_IO;
            ota_hold=ota_inspect();
            if (!ota_hold) ota_hold=OTA_UNKNOWN;
            if (ota_hold==OTA_PENDING && ota_body==fx_u16(p+11) &&
                directory_bank>=0 && !store_read(store_addr(directory_bank),OTA_SCRATCH,sizeof library) &&
                !memcmp(OTA_SCRATCH,&library,sizeof library) && store_valid(&library) &&
                generation==usb.resets && usb.config && !usb.suspended &&
                !uac.alt && !uo.alt && !usb.ota_req && !usb.uboot_req) {
                uint8_t zero[2]={0}, back[2];
                ota_retiring=1;
                int error=ota_prog(OTA_RES,zero,2);
                ota_retiring=0;
                ota_hold=OTA_IO;
                if (!error && !ota_fread(OTA_RES,back,2) && !ota_rd16(back)) {
                    ota_hold=0;
                    ota_body=0;
                    r[7]=FX_OK;
                }
            }
            if (!store_resume_audio(mode)) r[7]=FX_MODE;
        }
    }
    ota_send_msg(FX_REPLY,r,8);
}
#endif
#endif
static __attribute__((noinline)) void fx_service(void)
{
    // The IRQ keeps the packed frame until ota_take_into releases it.
    // Only this foreground request (including a NOR session) needs the copy.
    uint8_t ota_dec[OTA_FRAME_MAX];
    unsigned decoded = ota_service_into(ota_dec);
    if (decoded >= 14 && ota_dec[2] == FX_COMMAND) {
#if COMPUTE_M6
#if COMPUTE_BLE
        const uint8_t *p=ota_dec+6;
#if COMPUTE_HWDSP
        if (p[0]==HD_OP || hd_isolated()) {
            uint8_t reply[8+14*4];
            unsigned n;
            if (p[0]==HD_OP) n=hd_exchange(p,decoded-7,reply);
            else { memcpy(reply,p,7); reply[7]=FX_AUDIO_BUSY; n=8; }
            ota_send_msg(FX_REPLY,reply,n);
            return;
        }
#endif
#if COMPUTE_NOR_DUMP
        if (p[0]==NOR_DUMP) { nor_request(ota_dec,decoded-7); return; }
#if OTA_RECOVERY
        if (p[0]==FX_SLOT_COUNT && fx_u32(p+1) &&
            (fx_u16(p+5)==0x4f54 || fx_u16(p+5)==0x4f43)) {
            ota_recovery_request(p,decoded-7);
            return;
        }
#endif
#endif
#if COMPUTE_LIB6
        // Release never borrows the buffer. A concurrent BLE upload must
        // not block a USB editor from giving the output back.
        if (p[0]==ED_MAINTENANCE && decoded==14 && p[5]==1 && !p[6]) {
            store_service(p,decoded);
            return;
        }
#endif
        unsigned status=usb_transfer_request(p);
        if (status) {
            uint8_t reply[8];
            memcpy(reply,p,7);
            reply[7]=status;
#if COMPUTE_LIB6
            if (maintenance.token) maintenance_reply(p,decoded-7,MAINTENANCE_USB,usb.resets,status);
#endif
            ota_send_msg(FX_REPLY,reply,sizeof reply);
            return;
        }
#endif
        if (store_service(ota_dec+6, decoded)) return;
#endif
        uint8_t reply[8];
        memcpy(reply, ota_dec+6, 7);
        reply[7] = fx_request(ota_dec+6, decoded-7);
        ota_send_msg(FX_REPLY, reply, sizeof reply);
    }
}
