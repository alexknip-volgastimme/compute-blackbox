/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
 * Modified for OpenPocket (Donner Pocket X / M-VAVE BlackBox): its identity and USB name, the Pocket X flash
 * layout (app area [0x4000, 0xA3000), records up to 0xFF000), no screen (the Pocket X panel is wired differently
 * from the FM-1's), felucca-bsp's chip/ under firmware/bsp/. */
/* Felucca update loader (device side). Runs from RAM, started by the SPL from
 * an update record, with interrupts off: USB is polled from the main loop.
 * It is a USB-MIDI device "Felucca Update" (1209:0002) that answers the
 * M-UPGRADE update protocol as "ota-FM-1_900" (hosts look for "ota-"), and
 * writes the app area only (ldr_core.c). The UBOOT soft key works here too.
 * Single compilation unit. */
#include <stdint.h>
#define FELUCCA_LOADER 1
#define FELUCCA_CDC 0
#define FELUCCA_OTA 1
#define FELUCCA_OTA_DRYRUN 0
#define FELUCCA_USB_PID 0x0002
#define FELUCCA_USB_PRODUCT "OpenPocket Update"
#define FELUCCA_USB_MANUFACTURER "OpenPocket"
#if COMPUTE_SERVICE_LIB6
#if FROM_V20
#if FACTORY_015
#define FELUCCA_ID "ota-COMPUTE-Factory_015"
#else
#define FELUCCA_ID "ota-COMPUTE-Factory_014"
#endif
#elif !COMPUTE_BACKUP
#if COMPUTE_MODERN
#define FELUCCA_ID "ota-COMPUTE-Stock6_004"
#else
#define FELUCCA_ID "ota-COMPUTE-Stock6_003"
#endif
#elif FROM_LIB6
#if COMPUTE_MODERN
#define FELUCCA_ID "ota-COMPUTE-Down6_004"
#else
#define FELUCCA_ID "ota-COMPUTE-Down6_003"
#endif
#elif COMPUTE_MODERN
#define FELUCCA_ID "ota-COMPUTE-Up6_004"
#else
#define FELUCCA_ID "ota-COMPUTE-Up6_003"
#endif
#elif COMPUTE_LAYOUT && FROM_V20
#define FELUCCA_ID "ota-COMPUTE-Factory_012"
#elif COMPUTE_LAYOUT && COMPUTE_MODERN
#define FELUCCA_ID "ota-COMPUTE-Modern_009"
#elif COMPUTE_LAYOUT
#define FELUCCA_ID "ota-COMPUTE-Legacy_009"
#elif COMPUTE_SERVICE_LIB5 && FROM_V20
#define FELUCCA_ID "ota-COMPUTE-Factory_011"
#elif COMPUTE_SERVICE_LIB5 && COMPUTE_MODERN && COMPUTE_BACKUP
#define FELUCCA_ID "ota-COMPUTE-Backup_009"
#elif COMPUTE_SERVICE_LIB5 && COMPUTE_BACKUP
#define FELUCCA_ID "ota-COMPUTE-Backup_008"
#elif COMPUTE_SERVICE_LIB5 && COMPUTE_MODERN
#define FELUCCA_ID "ota-COMPUTE-V23_007"
#elif COMPUTE_SERVICE_LIB5
#define FELUCCA_ID "ota-COMPUTE-V20_007"
#elif COMPUTE_MODERN && FROM_V20
#define FELUCCA_ID "ota-COMPUTE-Factory_013"
#elif COMPUTE_MODERN && COMPUTE_BACKUP
#define FELUCCA_ID "ota-COMPUTE-Backup_011"
#elif COMPUTE_MODERN && COMPUTE_STOCK
#define FELUCCA_ID "ota-COMPUTE-V23_008"
#elif COMPUTE_LIB6 && COMPUTE_MODERN
#define FELUCCA_ID "ota-OpenPocket_907"
#elif COMPUTE_LIB6
#define FELUCCA_ID "ota-OpenPocket_906"
#elif COMPUTE_MODERN
#define FELUCCA_ID "ota-OpenPocket_905"
#elif COMPUTE_SERVICE_V4 && FROM_V20
#define FELUCCA_ID "ota-COMPUTE-Factory_004"
#elif COMPUTE_SERVICE_V4 && COMPUTE_BACKUP
#define FELUCCA_ID "ota-COMPUTE-Backup_010"
#elif COMPUTE_SERVICE_V4 && COMPUTE_SERVICE_V3
#define FELUCCA_ID "ota-COMPUTE-V20_008"
#elif COMPUTE_SERVICE_V4
#define FELUCCA_ID "ota-COMPUTE-USB_005"
#elif FROM_V20
#define FELUCCA_ID "ota-COMPUTE-From20_003"
#elif COMPUTE_SERVICE_V3 && COMPUTE_BACKUP
#define FELUCCA_ID "ota-COMPUTE-Backup_003"
#elif COMPUTE_SERVICE_V3
#define FELUCCA_ID "ota-COMPUTE-V20_003"
#elif COMPUTE_BACKUP
#define FELUCCA_ID "ota-COMPUTE-Backup_002"
#elif COMPUTE_STOCK == 2
#define FELUCCA_ID "ota-COMPUTE-V20_002"
#elif COMPUTE_STOCK
#define FELUCCA_ID "ota-COMPUTE-Stock_020"
#elif COMPUTE_UNIFIED
#define FELUCCA_ID "ota-OpenPocket_904"
#elif COMPUTE_M6
#define FELUCCA_ID "ota-OpenPocket_902"
#else
#define FELUCCA_ID "ota-OpenPocket_900"   /* hosts look for "ota-" */
#endif
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#include "fm1_time.h"
#include "fm1_sys.h"
/* the loader may write the app area and erase update records (above the app area); never the head [0, 0x4000)
 * nor the key_mac sector 0xFF000 */
#if COMPUTE_SERVICE_V3
// The V20 entry service is staged by the factory app in BA..BC.
// Other services must never write the protected end of the factory VM.
#define LIB4_VM(o,n) (FL_IN(o,n,0xa4000u,0xa5000u) || FL_IN(o,n,0xa6000u,0xba000u))
#if COMPUTE_MODERN && !FROM_V20 && !COMPUTE_BACKUP
#define FL_RANGE_OK(o,n) (FL_IN(o,n,0x6000u,0xa3000u) || LIB4_VM(o,n) || FL_IN(o,n,0xbf000u,0xfd000u))
#elif COMPUTE_MODERN && COMPUTE_BACKUP && !FROM_V20
#define FL_RANGE_OK(o,n) (FL_IN(o,n,0x6000u,0xa3000u) || LIB4_VM(o,n) || FL_IN(o,n,0xbf000u,0xe0000u) || FL_IN(o,n,0xe5000u,0xfd000u) || FL_IN(o,n,0xe3d00u,0xe3d40u) || FL_IN(o,n,0xe4f00u,0xe4f02u))
#elif FROM_V20 && COMPUTE_SERVICE_V4
// Cancellation may program the authenticated VM origin at A3 as well.
// backup_range still excludes A3 and A5. Neither sector may be erased.
#define FL_RANGE_OK(o,n) (FL_IN(o,n,0x4000u,0xbd000u) || FL_IN(o,n,0xbf000u,0xfd000u))
#elif FROM_V20
#define FL_RANGE_OK(o,n) (FL_IN(o,n,0x4000u,0xa3000u) || LIB4_VM(o,n) || FL_IN(o,n,0xa5000u,0xa6000u) || FL_IN(o,n,0xba000u,0xbd000u) || FL_IN(o,n,0xbf000u,0xfd000u))
#elif COMPUTE_BACKUP
#define FL_RANGE_OK(o,n) (FL_IN(o,n,0x4000u,0xa3000u) || LIB4_VM(o,n) || FL_IN(o,n,0xbf000u,0xe0000u) || FL_IN(o,n,0xe5000u,0xfd000u) || FL_IN(o,n,0xe3d00u,0xe3d40u) || FL_IN(o,n,0xe4f00u,0xe4f02u))
#else
#define FL_RANGE_OK(o,n) (FL_IN(o,n,0x4000u,0xa6000u) || FL_IN(o,n,0xa6000u,0xba000u) || FL_IN(o,n,0xbf000u,0xfd000u))
#endif
#elif COMPUTE_BACKUP
#define FL_RANGE_OK(o,n) (FL_IN(o,n,0x4000u,0xa3000u) || FL_IN(o,n,0xbf000u,0xe0000u) || FL_IN(o,n,0xe5000u,0xfd000u) || FL_IN(o,n,0xe3d00u,0xe3d40u) || FL_IN(o,n,0xe4f00u,0xe4f02u))
#elif COMPUTE_STOCK
// Only the separate stock service uses this window. The temporary copy
// requires four erased sectors and is retired before leaving the service.
#if COMPUTE_STOCK == 2
#define STOCK_APP_END 0xa5000u
#else
#define STOCK_APP_END 0xa3000u
#endif
#define FL_RANGE_OK(o,n) (FL_IN(o,n,0x4000u,STOCK_APP_END) || FL_IN(o,n,0xa5000u,0xa6000u) || FL_IN(o,n,0xb5000u,0xb9000u) || FL_IN(o,n,0xbf000u,0xfd000u))
#elif COMPUTE_M6
#include "../core/m6_layout.h"
#define FL_RANGE_OK(off, n) (FL_IN(off, n, M6_APP_LO, M6_STORE_LO) || FL_IN(off, n, 0xe4000u, 0xe5000u))
#else
#define FL_RANGE_OK(off, n) (FL_IN(off, n, 0x4000u, 0xA3000u) || FL_IN(off, n, 0xA3000u, 0xFF000u))
#endif
#if COMPUTE_MODERN && FROM_V20
static uint32_t factory_base;
#undef FL_RANGE_OK
#define FL_RANGE_OK(o,n) ((factory_base==0x4000u || factory_base==0x6000u) && (FL_IN(o,n,factory_base,0xbd000u) || FL_IN(o,n,0xbf000u,0xfd000u)))
#endif
#if COMPUTE_LAYOUT
// Only the separately built migration service can publish a verified head.
// No write, including a partial page, may touch BD/BE or FD through FF.
#undef FL_RANGE_OK
#define FL_RANGE_OK(o,n) (FL_IN(o,n,0,0xbd000u) || FL_IN(o,n,0xbf000u,0xfd000u))
#endif
#if COMPUTE_LIB6 && !COMPUTE_STOCK
#define FL_UID 1
#endif
#include "fm1_flash.h"
#include "libc.c"
#include "usb.c"

static uint32_t ldr_ms(void)   /* monotonic ms; survives the TIMER4 wrap (178.9 s) */
{
    static uint32_t last, acc, ms;
    uint32_t now = fm1_ticks();
    acc += now - last;
    last = now;
    ms += acc / (1000u * FM1_TICKS_PER_US);
    acc %= 1000u * FM1_TICKS_PER_US;
    return ms;
}

static void ldr_poll(void)                          /* USB at ~2 kHz, watchdog */
{
    static uint32_t last;
    uint32_t now = fm1_ticks();
    fm1_wdt_feed();
    if (now - last >= 500u * FM1_TICKS_PER_US) {
        last = now;
        usb_poll();
    }
}

/* ---- ota.c hooks (the SysEx frame hooks are in usb.c) ---- */
static uint32_t ota_now_ms(void) { return ldr_ms(); }
static void ota_idle(void) { ldr_poll(); }
/* step-1 hooks of ota.c: not used by the loader */
static int ota_erase(uint32_t off) { (void)off; return -1; }
static int ota_prog(uint32_t off, const void *p, uint32_t n) { (void)off; (void)p; (void)n; return -1; }
static int ota_fread(uint32_t off, void *p, uint32_t n) { return fl_read_ram(off, p, n); }
static void ota_show(uint32_t step, int32_t code) { (void)step; (void)code; }
static void ota_commit(const uint8_t *parm) { (void)parm; }
#include "ota.c"

/* ---- ldr_core.c hooks: interrupts are off for the whole loader ---- */
static int ldr_fread(uint32_t off, void *p, uint32_t n) { return fl_read_ram(off, p, n); }
static int ldr_erase(uint32_t off)
{
#if COMPUTE_STOCK && !COMPUTE_LAYOUT
#if FROM_V20 && COMPUTE_SERVICE_V4
    if (off==0xa3000u) return -1;
#endif
    if (off==0xa5000u) return -1; // one-way local VM copy only
#endif
    uint32_t took;
    return fl_erase4k_ram(off, &took);
}
static int ldr_prog(uint32_t off, const void *p, uint32_t n)
{
    uint32_t took;
    return fl_prog_ram(off, p, n, &took);
}
static void ldr_record_clear(void)
{
    fm1_updata_parm_clear();                        /* CRC 0: the SPL ignores it on a warm reset */
}
static void ldr_progress(uint32_t done, uint32_t total) { (void)done; (void)total; ldr_poll(); }
#include "ldr_core.c"
#if COMPUTE_LIB6 && !COMPUTE_STOCK
#define compute_modern COMPUTE_MODERN
#include "../usb/ota_recovery.h"
#undef compute_modern
// Only the idle loop answers. A timeout during erase/program can never
// stand in for this reply. No caller-supplied address or write command.
static void recovery_status(unsigned n)
{
    const uint8_t *p=ota_dec+6;
    if (n!=14 || ota_dec[2]!=0x48 || p[0]!=9 || !ota_rd32(p+1) || ota_rd16(p+5)!=0x4f54) return;
    uint8_t r[28]={0}, uid[16];
    memcpy(r,p,7);
    r[8]=ota_inspect();
    r[9]=1;
    if (!fl_uid_ram(uid) && ota_rd32(uid) && ota_rd32(uid)!=UINT32_MAX) {
        uint32_t h=0x55465331;
        for (unsigned i=0;i<16;++i) h=(h^uid[i])*16777619u;
        ota_wr32(r+10,h);
    }
    ota_wr16(r+14,ota_body);
    memcpy(r+16,BUILD_ID,sizeof BUILD_ID>12 ? 12 : sizeof BUILD_ID-1);
    ota_send_msg(0x49,r,sizeof r);
}
#endif
#if COMPUTE_STOCK
#include "stock.c"
#if COMPUTE_STOCK == 2
#if COMPUTE_BACKUP
#include "backup.h"
#endif
#include "stock_usb.h"
#endif
#endif

extern uint32_t _bss_start[], _bss_end[];

void ldr_main(void)
{
    fm1_wdt_arm(0x0D);                              /* ~8 s, fed by ldr_poll */
    fm1_time_init();
    usb_start();
    for (;;) {
        ldr_poll();
        usb_retry(ldr_ms());
        if (usb.uboot_req) {                        /* soft key: mask-ROM UBOOT, as in Felucca */
            usb_detach();
            fm1_delay_ms(30);
            fm1_enter_uboot();
        }
#if COMPUTE_STOCK == 2
        if (stock_usb(ota_service())) {
            uint32_t start=ldr_ms();
            while (ldr_ms()-start<200) ldr_poll();
            usb_detach();
            fm1_delay_ms(30);
            fm1_core_reset();
        }
#else
#if COMPUTE_LIB6 && !COMPUTE_STOCK
        recovery_status(ota_service());
#else
        ota_service();                              /* handshake */
#endif
#endif
        if (usb.ota_req) {
            int rc;
            usb.ota_req = 0;
#if COMPUTE_STOCK
#if COMPUTE_BACKUP
            rc = backup_session();
#else
            rc = stock_session();
#endif
            if (rc) {
                uint8_t reason[8];
                (void)ota_read(0xF1000000u + (uint32_t)-rc, reason, 8);
                continue;
            }
#else
#if COMPUTE_LIB6
            if (ota_inspect()!=OTA_PENDING) continue;
#endif
            rc = ldr_session();
#endif
            if (rc == 0 || rc <= LDR_REFUSED) {     /* written; or (1b) the device's head refused, nothing written */
                fm1_delay_ms(200);                  /* the "success" reply (or the refusal's read) leaves */
                usb_detach();
                fm1_delay_ms(30);
                fm1_core_reset();                   /* the SPL boots the new app (refused: the device's own) */
            }
        }
    }
}

void ldr_cstart(void)
{
    uint32_t *p;
    ldr_record_clear();                             /* first thing: a crash below cannot loop through a
                                                     * warm reset; resume after power loss uses the flash record */
    for (p = _bss_start; p < _bss_end; p++)
        *p = 0;
    ldr_main();
}
