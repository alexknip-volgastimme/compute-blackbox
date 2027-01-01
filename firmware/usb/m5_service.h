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
