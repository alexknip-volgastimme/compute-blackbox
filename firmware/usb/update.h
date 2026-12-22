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
#define FL_LLP_OK(off,n) (FL_IN(off,n,LLP_LO,LLP_HI) || FL_IN(off,n,LLP_EXT_LO,LLP_EXT_HI) || FL_IN(off,n,LLP_WORK_LO,LLP_WORK_HI))
#define FL_PREFS_OK(off,n) FL_IN(off,n,PANEL_PREFS_LO,PANEL_PREFS_HI)
#else
#define FL_LLP_OK(off,n) 0
#define FL_PREFS_OK(off,n) 0
#endif
#if COMPUTE_UNIFIED
#define FL_RANGE_OK(a,n) UNIFIED_WRITE_OK(a,n)
#else
#define FL_RANGE_OK(off, n) (FL_IN(off, n, FL_OTA_LO, FL_OTA_HI) || STORE_RANGE(off,n) || FL_LLP_OK(off,n) || FL_PREFS_OK(off,n))
#endif
#else
#define FL_RANGE_OK(off, n) FL_IN(off, n, FL_OTA_LO, FL_OTA_HI)
#endif
static const volatile char product[32] __attribute__((used, aligned(4))) =
#if COMPUTE_MODERN
    "OP-PRODUCT:BlackBox_975";
#elif COMPUTE_UNIFIED
    "OP-PRODUCT:BlackBox_974";
#elif COMPUTE_M6
    "OP-PRODUCT:BlackBox_972";
#else
    "OP-PRODUCT:BlackBox_970";
#endif
#define FELUCCA_ID_PTR ((const char *)product + 11)
#include "fm1_timer.h"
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
enum { MASTER_EQ_FLASH_FIRST = PANEL_PREFS_HI-256, MASTER_EQ_TAG = 0x3151454d, MIDI_TAG=0x3144494d };
typedef struct {
    uint32_t tag;
    // Legacy MIDI records have zero-filled padding. Keep their size and CRC.
    union { MasterEqPrefs prefs; struct { MidiGlobal midi; uint32_t fsw, recall; }; };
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
    live_fsw=recall_last=0;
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
        if (record.tag==MIDI_TAG && record.crc==master_eq_crc(&record) && midi_valid(&record.midi)) {
            midi_global=record.midi;
            live_fsw=record.fsw<=3 ? record.fsw : 0;
            recall_last=record.recall==1;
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
    else {record.midi=midi_global; record.fsw=live_fsw; record.recall=recall_last;}
    record.crc=master_eq_crc(&record);
    unsigned off=master_eq_flash_next;
    master_eq_flash_next+=sizeof record;
    return fl_write(off,(const uint8_t *)&record,sizeof record) ||
           ota_fread(off,&check,sizeof check) || memcmp(&check,&record,sizeof check);
}

#if COMPUTE_BLE
enum { BT_FLASH_FIRST=PANEL_PREFS_LO+4, BT_FLASH_END=MASTER_EQ_FLASH_FIRST };
_Static_assert(sizeof(BtSettings)==40,"Bluetooth settings record");

static uint32_t bt_settings_crc(const BtSettings *record)
{
    return fx_crc32((const uint8_t *)record,__builtin_offsetof(BtSettings,crc));
}

static int bt_settings_valid(const BtSettings *record)
{
    return record->tag==BT_SETTINGS_TAG && record->enabled<=1 && record->reconnect<=1 &&
           (record->role==BT_PERIPHERAL || record->role==BT_CENTRAL) &&
           record->device.valid<=1 && record->device.random<=1 &&
           !record->device.name[sizeof record->device.name-1] &&
           record->crc==bt_settings_crc(record);
}

static void bt_settings_load(void)
{
    bt.settings=bt_defaults;
    bt.flash_next=BT_FLASH_FIRST;
    if (!store_supported) return;
    for (;bt.flash_next+sizeof(BtSettings)<=BT_FLASH_END;bt.flash_next+=sizeof(BtSettings)) {
        BtSettings record;
        if (ota_fread(bt.flash_next,&record,sizeof record)) return;
        const uint8_t *raw=(const uint8_t *)&record;
        unsigned written=0;
        for (unsigned i=0;i<sizeof record;++i) written|=raw[i]^255u;
        if (!written) break;
        if (bt_settings_valid(&record)) bt.settings=bt.saved=record;
    }
}

static int bt_settings_program(unsigned offset,const BtSettings *settings)
{
    BtSettings check;
    return fl_write(offset,(const uint8_t *)settings,sizeof *settings) ||
           ota_fread(offset,&check,sizeof check) || memcmp(&check,settings,sizeof check);
}

#endif

static int prefs_rewrite(uint32_t marker,const MasterEqPrefs *eq
#if COMPUTE_BLE
                         ,const BtSettings *settings
#endif
                         )
{
    uint32_t ticks;
    if (eq && midi_saved==2) return -1;
    if (fl_erase4k(PANEL_PREFS_LO,&ticks)) return -1;
    master_eq_flash_next=MASTER_EQ_FLASH_FIRST;
#if COMPUTE_BLE
    bt.flash_next=BT_FLASH_FIRST;
#endif
    if (marker!=UINT32_MAX && fl_write(PANEL_PREFS_LO,(const uint8_t *)&marker,sizeof marker)) return -1;
    // A reset may be followed by a preset import before the next boot.
    // Mark the factory map as saved so it cannot look like pre-MIDI storage.
    if (!eq) {midi_global=midi_defaults; live_fsw=recall_last=0;}
    if ((!eq || midi_saved) && master_eq_program(NULL)) return -1;
    if (eq && memcmp(eq,&master_eq_defaults,sizeof *eq) && master_eq_program(eq)) return -1;
#if COMPUTE_BLE
    if (settings) {
        bt.flash_next+=sizeof(*settings);
        if (bt_settings_program(BT_FLASH_FIRST,settings)) return -1;
    }
#endif
    return 0;
}

#if COMPUTE_BLE
static int bt_settings_dirty(void)
{
    bt.settings.tag=BT_SETTINGS_TAG;
    bt.settings.crc=bt_settings_crc(&bt.settings);
    return memcmp(&bt.settings,&bt.saved,sizeof bt.saved)!=0;
}

// Caller owns a drained audio epoch with CPU1 idle.
static int bt_settings_write_paused(void)
{
    int rc;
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
static void ota_show(uint32_t step, int32_t code)
{
    lcd_rect(0, 0, 240, 240, BLK);
    const char *stage=step==1 ? "Checking package" : step==2 ? "Checking image" :
        step==3 ? "Preparing loader" : step==4 ? "Awaiting installer" : "Continue in installer";
    if (step>=9) {
        char detail[24]="Error ";
        char *end=detail+6;
        if (code<0) *end++='-';
        number(end,code<0 ? 0u-(unsigned)code : (unsigned)code);
        lcd_text(8,32,code==1?"Dry run complete":"Update failed",YEL,BLK,1);
        if (code!=1) lcd_text(8,80,detail,WHT,BLK,1);
    } else {
        lcd_text(8,32,stage,YEL,BLK,1);
        lcd_text(8,80,"Keep power connected",WHT,BLK,1);
    }
}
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
#if COMPUTE_M6
#include "../core/m6_image.h"
#endif
static void update_init(void)
{
    uint32_t id = FL_FAR(fl_jedec_ram)();
#if COMPUTE_NOR_DUMP
    nor_jedec=id;
#endif
    flash_ok = (id & 0xff) == 0x14;
    if (flash_ok) ota_boot_cleanup();
#if COMPUTE_M6
    store_supported = flash_ok && store_image_layout(fm1_xip_ptr(M6_APP_LO));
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
        if (flash_ok) {
#if COMPUTE_BLE
            bt_stop();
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
