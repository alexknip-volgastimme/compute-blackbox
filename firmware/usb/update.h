// SPDX-License-Identifier: GPL-3.0-only
// Adapted from OpenPocket px_usb.h for the Black Box M-UPGRADE transport.
#define FELUCCA_OTA 1
#define FELUCCA_CDC 0
#if !COMPUTE_M3
#define FELUCCA_USB_PRODUCT "COMPUTE"
#define FELUCCA_USB_MANUFACTURER "COMPUTE"
#endif
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
#if COMPUTE_M6
#include "../core/m6_layout.h"
#if COMPUTE_M7
#if COMPUTE_LIB6
#define FL_LLP_OK(off,n) FL_IN(off,n,LLP_WORK_LO,LLP_WORK_HI)
#else
#define FL_LLP_OK(off,n) (FL_IN(off,n,LLP_LO,LLP_HI) || FL_IN(off,n,LLP_EXT_LO,LLP_EXT_HI) || FL_IN(off,n,LLP_WORK_LO,LLP_WORK_HI))
#endif
#define FL_PREFS_OK(off,n) FL_IN(off,n,PANEL_PREFS_LO,PANEL_PREFS_HI)
#else
#define FL_LLP_OK(off,n) 0
#define FL_PREFS_OK(off,n) 0
#endif
#if COMPUTE_UNIFIED
#if COMPUTE_LIB6 && COMPUTE_NOR_DUMP
#define OTA_RECOVERY 1
#endif
#if OTA_RECOVERY
// This predicate also covers automatic journals and BLE. Keep the one
// retirement write scoped to a verified request in USB foreground.
static uint8_t ota_hold, ota_retiring;
#define FL_RANGE_OK(a,n) (UNIFIED_WRITE_OK(a,n) && (!ota_hold || \
    (ota_retiring && (a)==0xe4f00u && (n)==2)))
#else
#define FL_RANGE_OK(a,n) UNIFIED_WRITE_OK(a,n)
#endif
#else
#define FL_RANGE_OK(off, n) (FL_IN(off, n, FL_OTA_LO, FL_OTA_HI) || STORE_RANGE(off,n) || FL_LLP_OK(off,n) || FL_PREFS_OK(off,n))
#endif
#else
#define FL_RANGE_OK(off, n) FL_IN(off, n, FL_OTA_LO, FL_OTA_HI)
#endif
static const volatile char product[32] __attribute__((used, aligned(4))) =
#if COMPUTE_MODERN
    "OP-PRODUCT:BlackBox_977";
#elif COMPUTE_UNIFIED
    "OP-PRODUCT:BlackBox_976";
#elif COMPUTE_M6
    "OP-PRODUCT:BlackBox_972";
#else
    "OP-PRODUCT:BlackBox_970";
#endif
#if COMPUTE_DUAL
static const volatile char modern_product[32] __attribute__((used,aligned(4)))="OP-PRODUCT:BlackBox_977";
#define FELUCCA_ID_PTR ((const char *)(compute_modern ? modern_product : product) + 11)
#else
#define FELUCCA_ID_PTR ((const char *)product + 11)
#endif
#include "fm1_timer.h"
#if COMPUTE_LIB6
#define COMPUTE_HINT_UID 1
#define FL_UID 1
#endif
#include "fm1_flash.h"
static volatile uint32_t usb_ms;
#define MIDI_RX_MS usb_ms
#include "usb.c"
#if COMPUTE_UNIFIED
// ota_stage runs only in the terminal session below. The foreground
// transfer service has returned, BLE and CPU1 are stopped, and even an
// aborted session reboots before another LLFX request can use this buffer.
// USB interrupts continue using their own SysEx rings.
_Static_assert(sizeof fx_transfer >= 0x400 + 512, "OTA header and block");
#define OTA_SCRATCH fx_transfer
#endif
#include "ota.c"
#if COMPUTE_M7
#include "midi_transport.h"
#endif
static int flash_ok;
#if COMPUTE_NOR_DUMP
static uint32_t nor_jedec;
#endif
#if OTA_RECOVERY
#include "../core/m6_image.h"
#include "ota_recovery.h"
#endif

#if COMPUTE_M5
#include "m5_service.h"
#endif

#if COMPUTE_TRACE || COMPUTE_M3
static volatile uint32_t usb_irq_count, usb_irq_max;
static volatile uint64_t usb_irq_ticks;
#endif

// Poll USB every 500 us. M8 arms TIMER5 only for ticks that have work.
enum { USB_POLL_DIV = COMPUTE_M7 ? 1 : 5, TIMER5_PERIOD = 3000 / USB_POLL_DIV };

void fm1_timer5_irq(void)
{
#if COMPUTE_M5
    CpuStamp begin = cpu_audio_stamp();
#elif COMPUTE_TRACE || COMPUTE_M3
    uint32_t begin = fm1_ticks();
#endif
    static unsigned sub;
    fm1_timer5_ack();
    if (++sub == USB_POLL_DIV) usb_poll();
    if (sub == 2 * USB_POLL_DIV) {
        sub = 0;
        ++usb_ms;
#if COMPUTE_M3
        panel_encoder_tick();
#endif
        usb_poll();
    }
#if COMPUTE_TRACE || COMPUTE_M3
#if COMPUTE_M5
    CpuStamp end = cpu_audio_stamp();
    uint32_t elapsed = end.tick - begin.tick;
    uint32_t nested = end.interrupts - begin.interrupts;
    cpu_timer_ticks += elapsed - nested;
#else
    uint32_t elapsed = fm1_ticks() - begin;
#endif
    ++usb_irq_count;
    usb_irq_ticks += elapsed;
    if (elapsed > usb_irq_max) usb_irq_max = elapsed;
#endif
}
extern void isr_timer5(void);

static uint32_t ota_now_ms(void) { return usb_ms; }
static void ota_idle(void) { fm1_wdt_feed(); }
static int ota_erase(uint32_t off)
{
    uint32_t ticks;
#if COMPUTE_M6
    if (!FL_IN(off, 0x1000u, FL_OTA_LO, FL_OTA_HI)) return -1;
#endif
    return fl_erase4k(off, &ticks);
}
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
#if COMPUTE_M6
    if (!FL_IN(off, n, FL_OTA_LO, FL_OTA_HI)) return -1;
#endif
    return fl_write(off, p, n);
}
static int ota_fread(uint32_t off, void *p, uint32_t n)
{
    uint8_t *dest = p;
    while (n) {
        uint32_t count = n > 256 ? 256 : n;
        uint32_t flags = irq_save();
        int error = FL_FAR(fl_read_ram)(off, dest, count);
        irq_restore(flags);
        if (error) return error;
        off += count;
        dest += count;
        n -= count;
    }
    return 0;
}
#if COMPUTE_M6
#if COMPUTE_M7
static int prefs_read(uint32_t *word) { return ota_fread(PANEL_PREFS_LO,word,sizeof *word); }
// The final 256 bytes are outside the Bluetooth journal. Keep the legacy
// Global word at its original address and retain both journals on compaction.
enum { MASTER_EQ_FLASH_FIRST = PANEL_PREFS_HI-256, MASTER_EQ_TAG = 0x3251454d, MIDI_TAG_OLD=0x3144494d, MIDI_TAG=0x3244494d };
typedef struct {
    uint32_t tag;
    // Legacy MIDI records have zero-filled padding. Keep their size and CRC.
    union { MasterEqPrefs prefs; struct { MidiGlobal midi; uint8_t fsw, recall, view, reserved[3]; }; };
    uint32_t crc;
} MasterEqRecord;
_Static_assert(sizeof(MasterEqRecord)==24, "Global EQ record layout");
static unsigned master_eq_flash_next;

static uint32_t master_eq_crc(const MasterEqRecord *record)
{
    return fx_crc32((const uint8_t *)record, __builtin_offsetof(MasterEqRecord,crc));
}

static void master_eq_prefs_read(void)
{
    live_numbers=live_fsw=recall_last=0;
    midi_global=midi_defaults;
    midi_saved=0;
    master_eq_saved=master_eq_defaults;
    master_eq_flash_next=MASTER_EQ_FLASH_FIRST;
    if (!store_supported) return;
    for (unsigned off=MASTER_EQ_FLASH_FIRST; off+sizeof(MasterEqRecord)<=PANEL_PREFS_HI;
         off+=sizeof(MasterEqRecord)) {
        MasterEqRecord record;
        if (ota_fread(off,&record,sizeof record)) {
            midi_saved=2; // unreadable journal: never auto-migrate or compact
            master_eq_flash_next=PANEL_PREFS_HI;
            return;
        }
        const uint8_t *raw=(const uint8_t *)&record;
        unsigned written=0;
        for (unsigned i=0;i<sizeof record;++i) written|=raw[i]^255u;
        if (written) master_eq_flash_next=off+sizeof record;
        if (record.tag==MIDI_TAG_OLD && record.crc==master_eq_crc(&record)) {
            uint8_t *old=(uint8_t *)&record;
            unsigned fsw=old[12],recall=old[16];
            record.midi.value[8]=record.midi.value[9]=MIDI_OFF;
            record.fsw=fsw;
            record.recall=recall;
            record.view=0; // MID1 stored recall at this offset
            record.tag=MIDI_TAG;
            record.crc=master_eq_crc(&record);
        }
        if (record.tag==MIDI_TAG && record.crc==master_eq_crc(&record) && midi_valid(&record.midi)) {
            midi_global=record.midi;
            live_fsw=record.fsw<=3 ? record.fsw : 0;
            recall_last=record.recall==1;
            live_numbers=record.view==1;
            midi_saved=1;
        }
        if (record.tag==MASTER_EQ_TAG && master_eq_valid(&record.prefs) &&
            record.crc==master_eq_crc(&record)) master_eq_saved=record.prefs;
    }
}

static int master_eq_program(const MasterEqPrefs *prefs)
{
    MasterEqRecord record={.tag=prefs ? MASTER_EQ_TAG : MIDI_TAG}, check;
    if (prefs) record.prefs=*prefs;
    else {record.midi=midi_global; record.fsw=live_fsw; record.recall=recall_last; record.view=live_numbers;}
    record.crc=master_eq_crc(&record);
    unsigned off=master_eq_flash_next;
    master_eq_flash_next+=sizeof record;
    return fl_write(off,(const uint8_t *)&record,sizeof record) ||
           ota_fread(off,&check,sizeof check) || memcmp(&check,&record,sizeof check);
}

#if COMPUTE_BLE
#include "ble_journal.h"
#endif

static __attribute__((section(".xip_cold"))) int prefs_rewrite(uint32_t marker,const MasterEqPrefs *eq
#if COMPUTE_BLE
                         ,const BtSettings *settings
#endif
                         )
{
    uint32_t ticks;
    if (eq && midi_saved==2) return -1;
#if COMPUTE_BLE
    if (eq && bt_journal_error) return -1;
#endif
    if (fl_erase4k(PANEL_PREFS_LO,&ticks)) return -1;
    master_eq_flash_next=MASTER_EQ_FLASH_FIRST;
#if COMPUTE_BLE
    bt.flash_next=BT_FLASH_FIRST;
    bt_bond_offset=bt_journal_error=0;
    // If rebuilding another setting fails after erase, never restore
    // an orphaned key from RAM on the next radio restart.
    BtBond prior=bt_bond;
    bt_bond=(BtBond){0};
#endif
    if (marker!=UINT32_MAX && fl_write(PANEL_PREFS_LO,(const uint8_t *)&marker,sizeof marker)) return -1;
    // A reset may be followed by a preset import before the next boot.
    // Mark the factory map as saved so it cannot look like pre-MIDI storage.
    if (!eq) {midi_global=midi_defaults; live_numbers=live_fsw=recall_last=0;}
    if ((!eq || midi_saved) && master_eq_program(NULL)) return -1;
    if (eq && memcmp(eq,&master_eq_defaults,sizeof *eq) && master_eq_program(eq)) return -1;
#if COMPUTE_BLE
    if (settings) {
        bt.flash_next+=sizeof(*settings);
        if (bt_settings_program(BT_FLASH_FIRST,settings)) return -1;
    }
    if (eq && prior.tag==BT_BOND_TAG && bt_bond_append(&prior)) return -1;
#endif
    return 0;
}

#if COMPUTE_BLE
static int bt_journal_compact(void)
{
    uint32_t marker;
    return prefs_read(&marker) || prefs_rewrite(marker,&master_eq_saved,
        bt_settings_valid(&bt.saved) ? &bt.saved : NULL);
}

static int bt_settings_dirty(void)
{
    bt.settings.tag=BT_SETTINGS_TAG;
    bt.settings.crc=bt_settings_crc(&bt.settings);
    return memcmp(&bt.settings,&bt.saved,sizeof bt.saved)!=0;
}

// Caller owns a drained audio epoch with CPU1 idle.
static __attribute__((section(".xip_cold"))) int bt_settings_write_paused(void)
{
    int rc;
    if (bt_journal_error) return -1;
    if (bt.flash_next+sizeof bt.settings<=BT_FLASH_END) {
        unsigned offset=bt.flash_next;
        bt.flash_next+=sizeof bt.settings;
        rc=bt_settings_program(offset,&bt.settings);
    } else {
        uint32_t marker;
        rc=prefs_read(&marker) || prefs_rewrite(marker,&master_eq_saved,&bt.settings);
    }
    if (!rc) bt.saved=bt.settings;
    return rc;
}

static int bt_settings_save_paused(void)
{
    if (!bt_settings_dirty()) return 0;
    return store_supported ? bt_settings_write_paused() : -1;
}

static int bt_settings_save(void)
{
    if (!bt_settings_dirty()) return 0;
    int mode=llp_pause();
    if (mode==-2) return -1;
    int rc=bt_settings_write_paused();
    return store_resume_audio(mode) ? rc : -1;
}

static void bt_boot(void)
{
    if (bt.failure) {
        if (bt.settings.enabled) {
            bt.settings.enabled=0;
            bt_settings_save();
        }
    } else if (bt.settings.enabled) {
        bt_open_role();
        if (!bt.settings.enabled) bt_settings_save();
    }
}

static int bt_factory_reset(void)
{
    bt_stop();
    if (prefs_rewrite(UINT32_MAX,0,0)) return -1;
    memset(&bt.saved,0,sizeof bt.saved);
    bt.settings=bt_defaults;
    bt_radio_latch(0);
    bt.failure=0;
    return 0;
}
#endif

static int prefs_write_eq(uint32_t marker,const MasterEqPrefs *eq)
{
#if COMPUTE_BLE
    return prefs_rewrite(marker,eq,bt_settings_valid(&bt.saved) ? &bt.saved : 0);
#else
    return prefs_rewrite(marker,eq);
#endif
}

static int prefs_write(uint32_t marker)
{
    return prefs_write_eq(marker,&master_eq_saved);
}

// Global saves own the usual drained audio epoch. Append in the reserved
// tail while there is room, then use the same sector rewrite as other prefs.
static int midi_save(void)
{
    if (midi_saved==2) return -1;
    int mode=llp_pause();
    if (mode==-2) return -1;
    int rc;
    uint32_t marker;
    if (master_eq_flash_next+sizeof(MasterEqRecord)<=PANEL_PREFS_HI) rc=master_eq_program(NULL);
    else {
        unsigned was=midi_saved;
        midi_saved=1;
        rc=prefs_read(&marker) || prefs_write(marker);
        if (rc) midi_saved=was;
    }
    if (!rc) midi_saved=1;
    return store_resume_audio(mode) ? rc : -1;
}

static int master_eq_prefs_write(void)
{
    if (master_eq_flash_next+sizeof(MasterEqRecord)<=PANEL_PREFS_HI)
        return master_eq_program(&master_eq_prefs);
    uint32_t marker;
    return prefs_read(&marker) || prefs_write_eq(marker,&master_eq_prefs);
}

static int llp_read(unsigned addr, void *p, unsigned n)
{
    return FL_LLP_OK(addr,n) ? ota_fread(addr,p,n) : -1;
}
static int llp_program(unsigned addr, const void *p, unsigned n)
{
    return FL_LLP_OK(addr,n) ? fl_write(addr,p,n) : -1;
}
static int llp_erase(unsigned addr)
{
    uint32_t ticks;
    return FL_LLP_OK(addr,M6_SECTOR) ? fl_erase4k(addr,&ticks) : -1;
}
#endif
static int store_read(uint32_t addr, void *p, unsigned n)
{
    if (!STORE_RANGE(addr,n)) return -1;
    return ota_fread(addr, p, n);
}
static int store_program(uint32_t addr, const void *p, unsigned n)
{
    if (!STORE_RANGE(addr,n)) return -1;
    return fl_write(addr, p, n);
}
static int store_erase(uint32_t addr)
{
    if (!STORE_RANGE(addr,M6_SECTOR)) return -1;
    uint32_t ticks;
    fm1_wdt_feed();
    return fl_erase4k(addr, &ticks);
}
#endif
#include "../hardware/ota_display.h"
static void ota_commit(const uint8_t *parm)
{
    guard.pending = 0;
    guard.failed = 0;
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_update(parm);
}

static void recovery(void)
{
#if COMPUTE_BLE
    bt_stop();
#endif
    mute_hardware();
    guard.pending = 0;
    guard.failed = 0;
    lcd_rect(8, 218, 224, LCD_FONT_HEIGHT, BLK);
    lcd_text(8, 218, "USB ROM recovery", WHT, BLK, 1);
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_uboot();
}
#if COMPUTE_M6 && !OTA_RECOVERY
#include "../core/m6_image.h"
#endif
static void update_init(void)
{
    uint32_t id = FL_FAR(fl_jedec_ram)();
#if COMPUTE_NOR_DUMP
    nor_jedec=id;
#endif
    flash_ok = (id & 0xff) == 0x14;
#if COMPUTE_LIB6
    // Interrupts are still off. A missing UID just disables persistence.
    uint8_t uid[16];
    if (flash_ok && !FL_FAR(fl_uid_ram)(uid)) {
        uint32_t part=fx_u32(uid);
#if OTA_RECOVERY
        if (part && part!=UINT32_MAX)
            ota_device=preset_hash(0x55465331,uid,sizeof uid);
#endif
        if (part && part!=UINT32_MAX)
            hint_log.scope=preset_hash(fm1_cpu1_bar.build ^ M6_APP_LO,uid,sizeof uid);
    }
#if OTA_RECOVERY
    ota_hold=flash_ok ? ota_inspect() : OTA_IO;
    if (!ota_hold && ota_boot_cleanup()<0) ota_hold=OTA_IO;
    if (ota_hold) hint_log.scope=0;
#else
    if (flash_ok && ota_boot_cleanup()<0) flash_ok=0;
#endif
#else
    if (flash_ok) ota_boot_cleanup();
#endif
#if COMPUTE_M6
    store_supported = flash_ok && store_image_layout(fm1_xip_ptr(M6_APP_LO));
#if OTA_RECOVERY
    if (ota_hold && ota_hold!=OTA_PENDING) store_supported=0;
#endif
#endif
    fm1_irq_off();
    usb_start();
    fm1_timer5_start(isr_timer5, 2, TIMER5_PERIOD);
}
static void update_service(void)
{
#if COMPUTE_HWDSP
    if (hd_isolated() && !usb.ota_req && !usb.uboot_req) {
        usb_retry(usb_ms);
        fx_service();
        return;
    }
#endif
#if COMPUTE_M7
#if COMPUTE_BLE
    if (bt.mode) bt_service();
#endif
    usb_music_service();
#else
    mi_r = mi_w;
#endif
    usb_retry(usb_ms);
    if (usb.uboot_req) recovery();
#if COMPUTE_M5
    fx_service();
#if COMPUTE_HWDSP
    if (hd_isolated() && !usb.ota_req && !usb.uboot_req) return;
#endif
#if COMPUTE_BLE
    if (bt.mode==BT_PERIPHERAL && !usb.ota_req && !usb.uboot_req) wireless_editor_service();
#endif
#if COMPUTE_M7
    int transfer_busy=usb.ota_req || usb.uboot_req;
#if COMPUTE_BLE
    transfer_busy |= transfer_active();
    editor_events_service(transfer_busy,bt.mode==BT_PERIPHERAL && bt_editor_trusted(),usb_ms);
#else
    editor_events_service(transfer_busy,0,usb_ms);
#endif
#endif
#else
    ota_service();
#endif
    if (usb.ota_req) {
        usb.ota_req = 0;
        if (flash_ok
#if OTA_RECOVERY
            && !ota_hold
#endif
        ) {
#if COMPUTE_BLE
            bt_stop();
#endif
#if COMPUTE_FAST_ALNK
            // Stop the Legacy pair at a TX edge before handing off to the loader.
            if (!compute_modern) stop_audio();
            else
#endif
            mute_hardware();
#if COMPUTE_WET
            fm1_cpu1_stop();
            fm1_cpu1_on = 0;
#endif
            ota_session();
            guard.pending = 0;
            fm1_reboot();
        }
    }
}
