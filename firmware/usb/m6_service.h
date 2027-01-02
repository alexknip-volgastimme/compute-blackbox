// SPDX-License-Identifier: GPL-3.0-only
#if COMPUTE_M7
#include "storage_management.h"
#include "editor_events.h"
#endif
#if COMPUTE_LIB6
#include "maintenance_mute.h"
#endif
#if COMPUTE_BLE
#if COMPUTE_SCALE_TRACE
#define BT_SCALE_PAGE 1
#else
#define BT_SCALE_PAGE 0
#endif
#include "ble_diagnostics.h"
#endif
enum { STORE_REPLY_BYTES=8+33*4 };
static uint8_t last_activation[17];
static __attribute__((minsize)) unsigned store_dispatch(const uint8_t *p,unsigned length,uint8_t *reply)
{
    if (p[0]!=FX_ACTIVATE && p[0]!=FX_LIST) last_activation[0]=0;
    memcpy(reply, p, 7);
    unsigned n = 8;
#if COMPUTE_M7
#if COMPUTE_LIB6
    if (p[0]==ED_BANK || p[0]==ED_BANK_IMPORT) {
        unsigned size=0;
        reply[7]=bank_exchange(p,length,reply+8,&size);
        return 8+size;
    }
#endif
    if ((p[0]>=STORAGE_INFO && p[0]<=STORAGE_PREFS && p[0]!=STORAGE_CHECK_FILE) || p[0]==STORAGE_WORK_INFO || p[0]==STORAGE_WORK_READ || p[0]==STORAGE_WORK_LOAD) {
        unsigned size=0;
        reply[7]=p[0]==STORAGE_PRESET ? llp_exchange(p,length,reply+8,&size) :
                             storage_exchange(p,length,reply+8,&size);
        return 8+size;
    }

#if FX_SPL2
    if (p[0]==SPL_STATS && length==7 && fx_u32(p+1) && fx_u16(p+5)==1) {
        DmaMinimum min=dma_minimum(&fx_live,adaptive_services);
        reply[n++]=active_mode>=0 ? modes[active_mode].frames : 0;
        reply[n++]=min.frames;
        ota_wr32(reply+n,min.owner ? fx_u32(min.owner->image+12) : 0);
        reply[7]=FX_OK;
        return n+4;
    }
#endif
    if (p[0]==SPL_STATS && length==7 && fx_u32(p+1) && !fx_u16(p+5)) {
        fm1_irq_off();
        unsigned stats[]={spl.peak/FM1_TICKS_PER_US,spl.overruns,spl.misses,spl.drops,
                          spl.long_on,spl.bound,spl.due_ticks/FM1_TICKS_PER_US,
                          dma_meter.peak/FM1_TICKS_PER_US,active_mode>=0 ? dma.stats->faults : 0};
        fm1_irq_on();
        reply[7]=FX_OK;
        for (unsigned i=0;i<sizeof stats/sizeof stats[0];++i,n+=4) ota_wr32(reply+n,stats[i]);
        return n;
    }
    if ((p[0]>=ED_STATE && p[0]<=CP_ACTION) || (p[0]==ED_MICRO || p[0]==ED_NAM_MODELS)) {
        unsigned size=0;
        reply[7]=editor_exchange(p,length,reply+8,&size);
        return 8+size;
    }
    if (p[0]>=LLP_INFO && p[0]<=LLP_PUT) {
        unsigned size=0;
        reply[7]=llp_exchange(p,length,reply+8,&size);
        return 8+size;
    }
#endif
#if COMPUTE_ADAPTIVE
#if FX_SPL2
    // Keep the two-byte execution page intact for existing clients.
    if (p[0]==FX_SLOT_COUNT && length==7 && fx_u32(p+1) && fx_u16(p+5)==3) {
        reply[7]=FX_OK;
        reply[n++]=1; // extension revision
#if COMPUTE_LIB6
        reply[n++]=1|2|4|64
#if OTA_RECOVERY
            |8|(ota_hold ? 16 : 0)|(ota_hold && !store_supported ? 32 : 0)
#endif
            ; // UI 3 references, Smart Gate, maintenance mute, OTA status, 16 colors
#else
        reply[n++]=1|2|64;
#endif
        return n;
    }
    // Independent execution and presentation extensions, revision 1.
    if (p[0]==FX_SLOT_COUNT && length==7 && fx_u32(p+1) && fx_u16(p+5)==2) {
        reply[7]=FX_OK;
        reply[n++]=1;
        // SPL2, minimum DMA, UI 2, extended SETUP, FFT2048, async DUCK, FFT256, NAM models/EQ
        reply[n++]=143 | (FX_HARDWARE_FFT ? 16|64 : 0) | (FX_WET_ENVELOPE ? 32 : 0);
        return n;
    }
#endif
#if COMPUTE_UNIFIED
    // Index zero stays seven bytes for older USB and wireless clients.
    // Index one is read-only and needs neither a Flash mount nor an audio pause.
    if (p[0]==FX_SLOT_COUNT && length==7 && fx_u32(p+1) && fx_u16(p+5)==1) {
        static const char identity[]="COMPUTE|" COMPUTE_VERSION
#if COMPUTE_MODERN
            "|Modern"
#else
            "|Legacy"
#endif
#if COMPUTE_LIB6
            "|LIB6|" COMPUTE_LLFX_ABI "|" BUILD_ID;
#else
            "|LIB5|1.5|" BUILD_ID;
#endif
        _Static_assert(sizeof identity-1<=STORE_REPLY_BYTES-8,"firmware identity reply");
        reply[7]=FX_OK;
#if COMPUTE_DUAL
        static const char other[]="COMPUTE|" COMPUTE_VERSION "|Modern|LIB6|" COMPUTE_LLFX_ABI "|" BUILD_ID;
        _Static_assert(sizeof other==sizeof identity,"profile width");
        memcpy(reply+n,compute_modern ? other : identity,sizeof identity-1);
#else
        memcpy(reply+n,identity,sizeof identity-1);
#endif
        return n+sizeof identity-1;
    }
#endif
    if (p[0] == FX_SLOT_COUNT && length == 7 && fx_u32(p+1) && !fx_u16(p+5)) {
        reply[7] = FX_OK;
        reply[n++] = FX_SLOTS;
#if COMPUTE_WET
        reply[n++] = COMPUTE_M7 ? 255 : 1; // wet, split IR, packed and host controls, IR removal, preset colors, Copilot, dry/wet levels
#if COMPUTE_M7
        reply[n++] = 1; // live editor protocol
        reply[n++] = 255; // tails, overclock, pitch, clock, attack retrig, sequence bank
        reply[n++] = 255; // managed MIDI voice, long tap mute, micro presets, descriptor metadata, raw input, snapshot32, working preset, MIDI I/O
#if COMPUTE_BLE
        reply[n++] = 255; // headroom audio, module UI, SPL1 RAW INPUT, AUX resources, MIDI clock source and thru, installed replacement, preset Scene CC
#if COMPUTE_NOR_DUMP
        reply[n++] = 127 | (COMPUTE_UNIFIED ? 128 : 0); // NOR reader, firmware identity
#else
        reply[n++] = 63 | (COMPUTE_UNIFIED ? 128 : 0);
#endif
#else
        reply[n++] = 235; // headroom audio, module UI, SPL1 RAW INPUT, AUX resources, replace from installed library, preset Scene CC and dirty state in editor / Copilot
        reply[n++] = 59 | (COMPUTE_UNIFIED ? 128 : 0); // Editor events, sequence UI, shared tables, Master Range, retained bypass state.
#endif
#endif
#endif
    } else if (p[0] == FX_CLEAR_SLOT && length == 7 && fx_u32(p+1)) {
        unsigned slot = fx_u16(p+5);
        reply[7] = FX_BOUNDS;
        if (slot < FX_SLOTS) {
#if COMPUTE_M7
            reply[7]=chain_remove(slot);
#else
            FxSetup next = fx_live;
            next.slot[slot] = 0;
            next.enabled &= ~(1u << slot);
            reply[7] = fx_live.slot[slot] ? fx_publish(&next) : FX_OK;
            if (!reply[7]) {
                panel_select_remaining();
            }
#endif
        }
    } else
#endif
    if ((p[0] == FX_LIST || (COMPUTE_M7 && p[0]==IR_LIST)) && length == 7 && fx_u32(p+1)) {
        reply[7] = store_ready ? FX_OK : FX_IO;
        if (store_ready) {
            unsigned skip = fx_u16(p+5);
            for (unsigned i = 0; i < STORE_SLOTS && n + 33 <= STORE_REPLY_BYTES; ++i) {
                const StoreEntry *e = &library.entries[i];
                if (!e->id || e->kind!=(p[0]==IR_LIST ? STORE_IR : STORE_FX)) continue;
                if (skip) { --skip; continue; }
                ota_wr32(reply+n, p[0]==IR_LIST ? e->id-1 : e->id);
                ota_wr32(reply+n+4, e->version);
                ota_wr32(reply+n+8, e->generation);
                reply[n+12] = store_damaged[i];
                memcpy(reply+n+13, STORE_NAME(e), 20);
                n += 33;
            }
        }
#if COMPUTE_M7
    } else if (p[0] == IR_REMOVE && length == 15 && fx_u32(p+1) && !fx_u16(p+5)) {
        reply[7] = store_edit_ir(fx_u32(p+7), NULL, 0, fx_u32(p+11));
#endif
    } else if (p[0] == FX_REMOVE && length == 15 && fx_u32(p+1) && !fx_u16(p+5)) {
        uint32_t id = fx_u32(p+7), generation = fx_u32(p+11);
        reply[7] = store_edit(id, 0, 0, generation);
    } else if (p[0] == FX_ACTIVATE && length == 17 && fx_u32(p+1) && !fx_u16(p+5)) {
        if (p[15] >= FX_SLOTS || p[16] > 1) reply[7] = FX_BOUNDS;
        else if (!memcmp(last_activation, p, sizeof last_activation)) reply[7] = FX_OK;
        else {
            fx_upload.id = 0; // The foreground transfer buffer is reused for the flash read.
            reply[7] = store_activate(fx_u32(p+7), fx_u32(p+11), p[15], p[16]);
            if (!reply[7]) memcpy(last_activation, p, sizeof last_activation);
        }
    } else if (p[0]==FX_BEGIN || p[0]==FX_WRITE || p[0]==FX_PERSIST || p[0]==IR_PERSIST) {
        reply[7]=fx_request(p,length);
    } else return 0;
    return n;
}

#if COMPUTE_M7
// Keep existing ACKs byte-compatible. A client can read the failure of its
// own transaction even if foreground diagnostics have since changed.
static __attribute__((noinline,minsize)) unsigned store_result(const uint8_t *p,unsigned length,uint8_t *reply)
{
    static const char *reason;
    static uint32_t token;
    if (length==7 && p[0]==ED_STATE && fx_u16(p+5)==7) {
        memcpy(reply,p,7);
        reply[7]=FX_ORDER;
        if (!reason || token!=fx_u32(p+1)) return 8;
        unsigned n=0;
        while (n<STORE_REPLY_BYTES-8 && reason[n]) ++n;
        memcpy(reply+8,reason,n);
        reply[7]=FX_OK;
        return 8+n;
    }
    unsigned n=store_dispatch(p,length,reply);
    if (n && reply[7]==FX_MODE) {
        token=fx_u32(p+1);
        reason=module_result(FX_MODE);
    }
    return n;
}
#else
#define store_result store_dispatch
#endif

#if COMPUTE_M7
// FX_LIST with a one-byte format selector reads the shared directory only.
// This is safe while audio or a library transfer is active on either link.
static __attribute__((noinline,minsize,section(".xip_cold"))) unsigned store_usage(unsigned index,uint8_t *reply,unsigned packed)
{
#if !COMPUTE_UNIFIED
    (void)packed;
#endif
    enum { USAGE_HEADER=7, USAGE_ENTRY=37 };
    unsigned n=8;
    reply[7]=store_ready ? FX_BOUNDS : FX_IO;
    if (!store_ready || index>=STORE_SLOTS) return n;
    reply[7]=FX_OK;
    memcpy(reply+n,&library.revision,4);
    unsigned used=0, free=0;
    unsigned limit=directory_bank<0 ? (0x80000-M6_STORE_LO)/M6_SECTOR : STORE_SECTORS;
    for (unsigned s=2; s<STORE_SECTORS; ++s) {
        if (library.owner[s]) ++used;
        else if (s<limit) ++free;
    }
    reply[n+4]=used+free;
    reply[n+5]=free;
    n+=USAGE_HEADER;
    for (; index<STORE_SLOTS; ++index) {
        const StoreEntry *e=&library.entries[index];
        if (!e->id) continue;
        if (n+USAGE_ENTRY>STORE_REPLY_BYTES) break;
#if COMPUTE_UNIFIED
        unsigned allocation=packed ? e->tail_sector : (e->size+STORE_PAYLOAD-1)/STORE_PAYLOAD;
#else
        unsigned allocation=0;
        for (unsigned s=2; s<STORE_SECTORS; ++s)
            if (library.owner[s]==index+1) ++allocation;
#endif
        uint32_t id=e->id-(e->kind==STORE_IR);
        memcpy(reply+n,&id,4);
        memcpy(reply+n+4,&e->version,4);
        ota_wr32(reply+n+8,e->generation);
        reply[n+12]=e->kind;
        reply[n+13]=store_damaged[index];
        reply[n+14]=allocation;
        reply[n+15]=e->size;
        reply[n+16]=e->size>>8;
        memcpy(reply+n+17,STORE_NAME(e),20);
        n+=USAGE_ENTRY;
    }
    reply[14]=index<STORE_SLOTS ? index : 0;
    return n;
}

static __attribute__((noinline,minsize,section(".xip_cold"))) unsigned store_catalog_result(const uint8_t *p,unsigned length,uint8_t *reply)
{
    if (p[0]==FX_LIST && length==8 && fx_u32(p+1) &&
        (p[7]==1 || (COMPUTE_UNIFIED && p[7]==2))) {
        memcpy(reply,p,7);
        return store_usage(fx_u16(p+5),reply,p[7]==2);
    }
    return store_result(p,length,reply);
}
#else
#define store_catalog_result store_result
#endif

static __attribute__((noinline,minsize)) int store_service(const uint8_t *p,unsigned decoded)
{
#if COMPUTE_M7
    if (p[0]==ED_EVENTS) {
        uint8_t reply[20]; memcpy(reply,p,7);
        unsigned n=editor_events_request(&usb_events,p,decoded-7,reply,usb_ms,0);
        if (!n) {reply[7]=FX_FORMAT; n=8;}
        ota_send_msg(FX_REPLY,reply,n);
        return 1;
    }
    if (p[0]==ED_EDIT && (p[6]&0x80)) {
        uint8_t reply[8]; memcpy(reply,p,7); reply[7]=FX_FORMAT;
        ota_send_msg(FX_REPLY,reply,sizeof reply);
        return 1;
    }
#endif
#if COMPUTE_M7
#if COMPUTE_BLE
    if (p[0]==58 && decoded==14 && fx_u32(p+1)) {
        unsigned page=fx_u16(p+5);
        if (page<=13+2*EX_SLOTS+BT_SCALE_PAGE || (page>=27 && page<=34+9*DMA_EVIDENCE))
            return bt_diagnostic_exchange(p);
    }
#endif
    if (p[0]>=CP_STATE && p[0]<=CP_ACTION) {
        // Reserve a complete worst-case ACK before executing a gesture. Only
        // foreground enqueues here and the USB IRQ can only free more space.
        enum { wire_bytes=2+((7+8+CP_PLAY_BYTES+1)*8+6)/7, packets=(wire_bytes+2)/3 };
        if (!usb.config || so_w-so_r>SXQ-packets) return 1;
    }
#endif
    uint8_t reply[STORE_REPLY_BYTES];
#if COMPUTE_LIB6
    if (p[0]==ED_MAINTENANCE) {
        memcpy(reply,p,7);
        reply[7]=maintenance_exchange(p,decoded-7,MAINTENANCE_USB,usb.resets);
        ota_send_msg(FX_REPLY,reply,8);
        return 1;
    }
#endif
    unsigned n=store_catalog_result(p,decoded-7,reply);
#if COMPUTE_LIB6
    if (n && maintenance.token) maintenance_reply(p,decoded-7,MAINTENANCE_USB,usb.resets,reply[7]);
#endif
    if (n) ota_send_msg(FX_REPLY,reply,n);
    return n!=0;
}
