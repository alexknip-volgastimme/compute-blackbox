// SPDX-License-Identifier: GPL-3.0-only
#include "../ble/radio.h"

BtDiscovery bt_discovery; // Main BSS, survives radio resets until next peripheral connection.
// The snapshot is filled before the transaction token is published.
BtDiscovery bt_discovery_copy __attribute__((section(".ble.report")));

typedef struct {
    uint32_t tag;
    uint8_t enabled, role, reconnect, reserved;
    BtDevice device;
    uint32_t crc;
} BtSettings;

// Another 40-byte journal entry. Older firmware skips unknown tags.
typedef struct {
    uint32_t tag;
    BtEditorKey key;
    uint8_t reserved[6];
    uint32_t crc;
} BtBond;
enum { BT_SETTINGS_TAG=0x39544542u, BT_BOND_TAG=0x31444e42u };
enum { BT_ROOT, BT_DEVICE_MENU, BT_HOST_MENU, BT_SCAN_MENU };
static BtBond bt_bond;
static unsigned bt_bond_offset;
static uint8_t bt_journal_error;
static const BtSettings bt_defaults={.role=BT_PERIPHERAL,.reconnect=1};

static struct {
    unsigned epoch, menu, section, cursor[4], flash_next, refused_epoch;
    unsigned refused_slot_plus_one;
    char device_name[17];
    BtSettings settings, saved;
    BtDevice shown_device, target;
    uint32_t redraw_at, prompt;
    uint8_t allow;
    uint8_t mode, sending, sx_size, failure;
    uint8_t sx[LLFX_MIDI_MAX_BYTES];
} bt __attribute__((section(".ble.core")));
#if COMPUTE_UNIFIED && COMPUTE_BLE
static unsigned dma_radio_mode(void) { return bt.mode; }
#endif
static int external_midi_ready(void)
{
    // Radio stack RAM is initialized only when a role starts.
    return bt.mode && bt_radio_ready();
}
volatile uint32_t bt_active_cookie __attribute__((section(".noinit")));
#ifndef BT_COOKIE_SYNC
#define BT_COOKIE_SYNC() __asm__ volatile("csync" ::: "memory")
#endif
#define BT_ROLLBACK_COOKIE 0x42524206u
void bt_rollback_started(void) { bt_active_cookie=BT_ROLLBACK_COOKIE; BT_COOKIE_SYNC(); }
#if COMPUTE_WET
int bt_cpu_available(void) { return worker_online() && !fm1_cpu1_barred(); }
#include "ble_cpu.h"
#define BT_PHASE(value) do { bt_cpu.phase=(value); bt_cpu_checkpoint(); } while (0)
#endif

static int ota_fread(uint32_t off, void *p, uint32_t n);
static void bt_settings_load(void);
static int bt_settings_save(void);
static int bt_settings_save_paused(void);
static int bt_factory_reset(void);
static int bt_bond_save(BtBond *next);
static const char *llp_message;
static int editor_prompt_turn(void)
{
    if (!bt.prompt) return 0;
    bt.allow^=1;
    panel_dirty=1;
    return 1;
}
static int editor_prompt_buttons(unsigned keys,unsigned up)
{
    uint32_t prompt=bt.mode==BT_PERIPHERAL ? bt_editor_prompt() : 0;
    if (bt.prompt!=prompt) {
        if (prompt && (keys || up)) return 0; // let a prior gesture finish before opening
        bt.prompt=prompt; bt.allow=1; panel_dirty=1;
    }
    if (!bt.prompt) return 0;
    if (up & (KEY_PUSH|KEY_HOME)) {
        BtBond next={.tag=BT_BOND_TAG};
        if (bt_editor_decide(bt.prompt,(up&KEY_PUSH) && bt.allow,&next.key) &&
            bt_bond_save(&next)) llp_message="Pairing save failed";
        bt.prompt=0;
        panel_dirty=1;
    }
    return 1;
}
static void bt_menu_turn(int step);
static void bt_menu_apply(void);

uint32_t bt_receipt_ms(void) { return usb_ms; }
uint32_t bt_receipt_frame(void) { return clock_frame; }

static int bt_send(const uint8_t *bytes,unsigned n)
{
    return bt_radio_send(bytes,n,midi_now);
}

static void bt_reset_stream(void)
{
    midi_register(LLFX_MIDI_BLE,0);
    midi_disconnect(LLFX_MIDI_BLE);
    bt.sending=0;
    bt.sx_size=0;
}

static void bt_close_stream(void)
{
    if (!bt.mode) return;
    bt_radio_stop();
    bt_reset_stream();
    bt.mode=BT_OFF;
    bt.shown_device.valid=bt.target.valid=0;
}

static void bt_stop(void)
{
    bt_close_stream();
    bt_active_cookie=0;
}

static void bt_set(unsigned mode)
{
    if (mode==bt.mode) return;
    bt.failure=0;
    bt_cpu_begin();
#if COMPUTE_SCALE_TRACE
    if (mode && bt_active_cookie!=BT_ACTIVE_COOKIE) scale_trace_begin(exception_log.boot);
#endif
#if COMPUTE_BLE
    if (mode && bt_active_cookie!=BT_ACTIVE_COOKIE) {
        fm1_irq_off();
        dma_diag_begin();
        fm1_irq_on();
    }
#endif
    bt_active_cookie=BT_ACTIVE_COOKIE;
    BT_COOKIE_SYNC();
    bt_cpu_checkpoint();
    int previous=store_pause_audio();
    if (previous==-2) {
        bt.failure=BT_AUDIO;
        if (!bt.mode) bt_active_cookie=0;
        bt_radio_latch(BT_AUDIO);
        return;
    }
    BT_PHASE(BT_HOLD);
    int responsive=bt_cpu_handshake();
    if (bt.mode) {
        BT_PHASE(BT_RELEASE);
        bt_close_stream();
    }
    if (mode && responsive) {
        // Persist the requested role in the existing audio pause, before RF
        // acquires hardware. The retained session cookie already covers reset.
        bt.settings.enabled=1;
        if (bt_settings_save_paused()) llp_message="Bluetooth save failed";
    }
    BT_PHASE(BT_RF);
    int result=BT_OK;
    if (mode) result=responsive ? bt_radio_prepare(mode,ota_fread) : BT_AUDIO;
    int started=mode && !result;
    if (started && mode==BT_PERIPHERAL && bt_bond.tag==BT_BOND_TAG)
        bt_editor_restore(&bt_bond.key);
    BT_PHASE(BT_WAKE);
    if (responsive && !bt_cpu_handshake()) result=BT_AUDIO;
    BT_PHASE(BT_RESUME);
#if COMPUTE_UNIFIED && COMPUTE_BLE
    // Do not attribute callbacks during RF activation to the prior role.
    budget_changed|=1;
#endif
    if (!store_resume_audio(previous)) result=BT_AUDIO;
    bt_cpu_checkpoint();
    if (result || !mode) {
        if (started) bt_radio_stop();
        bt_radio_latch(result);
        bt_active_cookie=0;
        bt.failure=result;
        return;
    }
    BT_PHASE(BT_ARM);
    result=bt_radio_activate();
    if (result) {
        bt_radio_stop();
        bt_radio_latch(result);
        bt_active_cookie=0;
        bt.failure=result;
        return;
    }
    BT_PHASE(BT_RUNNING);
    bt.mode=mode;
    const char *name=bt_radio_local_name();
    unsigned n=0;
    for (;n+1<sizeof bt.device_name && name[n];++n) bt.device_name[n]=name[n];
    bt.device_name[n]=0;
    bt.epoch=bt_radio_epoch();
}

static const char *bt_error_text(void)
{
    static const char *const errors[]={
        "OFF","E01 VM trims","E02 VM read","E03 VM187 CRC","E04 RF clock",
        "E05 BBP timeout","E06 RF SPI timeout","E07 RF opcode","E08 DMA memory",
        "E09 PLL pointer","E10 BB base","E11 BB end","E12 BB enable",
        "E13 radio reset","E14 audio transition","E15 radio stalled","E16 RF timer"
    };
    return bt.failure<sizeof errors/sizeof *errors ? errors[bt.failure] : "Unknown RF code";
}

static const char *bt_status(void)
{
    static const char *const labels[]={
        "Disconnected","Advertising","Scanning","Connecting",
        "Pairing","Connected","Disconnecting","Failed"
    };
    return bt.mode ? labels[bt_radio_state()] : bt.failure ? "Failed" : "OFF";
}

static void bt_midi_input(uint32_t packet,uint32_t ms,uint32_t frame)
{
    unsigned cin=packet&15, status=packet>>8&255;
    LlfxMidiEvent event={.frame=frame,.source=LLFX_MIDI_BLE,.port=0};
    if (cin>=4 && cin<=7 && status!=0xf6) {
        unsigned n=cin==4 ? 3 : cin-4;
        if (status==0xf0) bt.sx_size=0;
        else if (!bt.sx_size) return;
        if (bt.sx_size+n>sizeof bt.sx) {
            bt.sx_size=0;
            return;
        }
        for (unsigned i=0;i<n;++i) bt.sx[bt.sx_size++]=(uint8_t)(packet>>(8+8*i));
        if (cin==4) return;
        event.length=bt.sx_size;
        memcpy(event.bytes,bt.sx,bt.sx_size);
        bt.sx_size=0;
    } else {
        event.length=midi_message_size(status);
        if (!event.length) return;
        for (unsigned i=0;i<event.length;++i) event.bytes[i]=(uint8_t)(packet>>(8+8*i));
    }
    midi_ingest(&event,ms,usb_ms);
}

static void bt_sync_stream(void)
{
    unsigned epoch=bt_radio_epoch();
    if (epoch!=bt.epoch) {
        bt_reset_stream();
        bt.epoch=epoch;
    }
    int ready=bt_radio_ready();
    if (ready!=bt.sending) {
        midi_register(LLFX_MIDI_BLE,ready ? bt_send : 0);
        bt.sending=ready;
    }
}

static void bt_service(void)
{
    unsigned fault=bt_radio_health();
    if (fault) {
        bt_set(BT_OFF);
        // The hardware is already quiesced even if audio failed to drain.
        if (bt.mode) bt_stop();
        bt_active_cookie=0;
        bt_radio_latch(fault);
        bt.failure=fault;
        bt.settings.enabled=0;
        bt_settings_save();
        panel_dirty=1;
        return;
    }
    if (bt.section==BT_SCAN_MENU && page!=BT_VIEW) bt_radio_end_scan();
    bt_radio_poll(usb_ms);
    bt_sync_stream();
    for (unsigned i=0;i<16;++i) {
        uint32_t packet,ms,frame;
        int have=bt_radio_receive(&packet,&ms,&frame);
        bt_sync_stream();
        if (!have) break;
        bt_midi_input(packet,ms,frame);
    }
    if (bt.mode==BT_CENTRAL && bt.target.valid && bt_radio_ready()) {
        bt.settings.device=bt.target;
        bt.target.valid=0;
        bt_radio_auto(bt.settings.reconnect);
        if (bt_settings_save() && page==BT_VIEW) llp_message="Bluetooth save failed";
        panel_dirty=1;
    }
    if (page==BT_VIEW && usb_ms-bt.redraw_at>=250) {
        bt.redraw_at=usb_ms;
        panel_dirty=1;
    }
}

enum { BT_SWITCH, BT_MODE, BT_SETTINGS, BT_NAME, BT_STATUS, BT_SCAN, BT_CONNECT,
       BT_CANCEL, BT_DISCONNECT, BT_AUTO, BT_FORGET, BT_RETRY, BT_EDITOR_ACCESS, BT_FORGET_PAIR, BT_MENU_MAX=5 };

// One selector entry per supported role. Dual can be added when the radio supports it.
static const struct { unsigned role; const char *label; } bt_roles[]={
    {BT_PERIPHERAL,"Device"}, {BT_CENTRAL,"Host"}
};
enum { BT_ROLE_COUNT=sizeof bt_roles/sizeof *bt_roles };

static unsigned bt_role_index(void)
{
    for (unsigned i=0;i<BT_ROLE_COUNT;++i)
        if (bt_roles[i].role==bt.settings.role) return i;
    return 0;
}

static unsigned bt_same_device(const BtDevice *a,const BtDevice *b)
{
    return a->valid && b->valid && a->random==b->random && !memcmp(a->addr,b->addr,sizeof a->addr);
}

static unsigned bt_menu_items(uint8_t rows[BT_MENU_MAX])
{
    unsigned n=0;
    if (bt.section==BT_ROOT) {
        rows[n++]=BT_SWITCH;
        rows[n++]=BT_MODE;
        rows[n++]=BT_SETTINGS;
    } else if (bt.section==BT_DEVICE_MENU) {
        rows[n++]=BT_NAME;
        rows[n++]=BT_STATUS;
        if (bt.mode==BT_PERIPHERAL && bt_editor_trusted()) rows[n++]=BT_EDITOR_ACCESS;
        if (bt.mode==BT_PERIPHERAL && (bt_radio_state()==BT_CONNECTED || bt_radio_state()==BT_CONNECTING))
            rows[n++]=BT_DISCONNECT;
        if (bt_bond_offset) rows[n++]=BT_FORGET_PAIR;
    } else {
        if (bt.mode==BT_CENTRAL) {
            switch (bt_radio_state()) {
            case BT_CONNECTED: rows[n++]=BT_DISCONNECT; break;
            case BT_CONNECTING: case BT_PAIRING: rows[n++]=BT_CANCEL; break;
            case BT_DISCONNECTING: break;
            default:
                rows[n++]=BT_SCAN;
                if (bt.settings.device.valid) rows[n++]=BT_CONNECT;
                if (bt.target.valid && !bt_same_device(&bt.target,&bt.settings.device)) rows[n++]=BT_RETRY;
                break;
            }
        }
        rows[n++]=BT_AUTO;
        if (bt.settings.device.valid) rows[n++]=BT_FORGET;
    }
    return n;
}

static const char *bt_menu_label(unsigned item)
{
    static const char *const labels[]={"Bluetooth","Mode","Settings >","Device name","Connection status",
        "Scan devices >","Connect","Cancel","Disconnect","Auto reconnect","Forget device","Retry","Forget editor","Forget pairing"};
    return labels[item];
}

static const char *bt_menu_value(unsigned item)
{
    switch (item) {
    case BT_SWITCH: return bt.mode ? "ON" : "OFF";
    case BT_MODE: return bt_roles[bt_role_index()].label;
    case BT_NAME: return bt.device_name[0] ? bt.device_name : "--";
    case BT_AUTO: return bt.settings.reconnect ? "ON" : "OFF";
    case BT_STATUS: return bt_status();
    default: return "";
    }
}

// Keep the cursor on the same action as other menu entries appear or disappear.
static unsigned bt_menu_focus(const uint8_t *rows,unsigned count)
{
    for (unsigned i=0;i<count;++i)
        if (rows[i]==bt.cursor[bt.section]) return i;
    return bt.menu<count ? bt.menu : count-1;
}

static unsigned bt_scan_focus(unsigned count)
{
    if (!count) return 0;
    if (bt.shown_device.valid) {
        BtDevice candidate;
        for (unsigned i=0;i<count;++i)
            if (bt_radio_choice(i,&candidate) && bt_same_device(&candidate,&bt.shown_device)) return i;
    }
    return bt.menu<count ? bt.menu : count-1;
}

static void bt_scan_pick(unsigned index)
{
    bt.menu=index;
    bt.shown_device.valid=0;
    bt_radio_choice(index,&bt.shown_device);
}

static const char *bt_passkey(char address[13])
{
    if (bt.mode!=BT_CENTRAL) return "";
    uint32_t key=bt_radio_passkey();
    if (key>999999) return "";
    memcpy(address,"PIN ",4);
    address[10]=0;
    for (unsigned i=10;i>4;key/=10) address[--i]='0'+key%10;
    return address;
}

static void bt_open_role(void)
{
    bt_set(bt.settings.role);
    bt.settings.enabled=bt.mode!=BT_OFF;
    if (!bt.failure && bt.mode==BT_CENTRAL && bt.settings.reconnect)
        bt_radio_connect(&bt.settings.device,1);
}

static void bt_menu_turn(int step)
{
    if (bt.section==BT_SCAN_MENU) {
        unsigned count=bt.mode==BT_CENTRAL ? bt_radio_count() : 0;
        if (count) bt_scan_pick(wrapped(bt_scan_focus(count),step,count));
    } else {
        uint8_t rows[BT_MENU_MAX];
        unsigned count=bt_menu_items(rows);
        bt.menu=wrapped(bt_menu_focus(rows,count),step,count);
        bt.cursor[bt.section]=rows[bt.menu];
    }
    panel_dirty=1;
}

static void bt_menu_enter(unsigned section)
{
    bt.section=section;
    bt.menu=0;
    bt.shown_device.valid=0;
    if (section!=BT_SCAN_MENU) {
        uint8_t rows[BT_MENU_MAX];
        unsigned count=bt_menu_items(rows);
        bt.menu=bt_menu_focus(rows,count);
        bt.cursor[section]=rows[bt.menu];
    }
}

static void bt_rescan(void)
{
    if (bt.section!=BT_SCAN_MENU || bt.mode!=BT_CENTRAL) return;
    llp_message=0;
    bt.target.valid=0;
    bt_radio_scan();
    bt_scan_pick(0);
    panel_dirty=1;
}

static void bt_menu_back(void)
{
    llp_message=0;
    if (bt.section==BT_SCAN_MENU) {
        if (bt.mode==BT_CENTRAL) bt_radio_end_scan();
        bt_menu_enter(BT_HOST_MENU);
    } else if (bt.section) bt_menu_enter(BT_ROOT);
    else page=SETTINGS_HUB;
    panel_dirty=1;
}

static void bt_save_menu(void)
{
    if (bt_settings_save()) llp_message="Bluetooth save failed";
}

static void bt_mode_open(unsigned index);

static void bt_mode_apply(unsigned index)
{
    unsigned role=bt_roles[index].role;
    if (bt.settings.role==role) return;
    bt.settings.role=role;
    if (bt.mode) {
        bt_open_role();
        // An audio pause failure can leave the original role running.
        if (bt.mode) bt.settings.role=bt.mode;
    }
    if (!bt.mode) bt_save_menu();
}

static void bt_start_connection(const BtDevice *device)
{
    bt.target=*device;
    // A user attempt finishes with a result. Auto reconnect is armed after
    // MIDI is ready, so a failed scan selection can be retried explicitly.
    bt_radio_connect(&bt.target,0);
}

static void bt_menu_apply(void)
{
    llp_message=0;
    panel_dirty=1;
    if (bt.section==BT_SCAN_MENU) {
        if (bt.mode==BT_CENTRAL && bt.shown_device.valid) {
            BtDevice device=bt.shown_device;
            bt_menu_back();
            bt_start_connection(&device);
        }
        return;
    }
    uint8_t rows[BT_MENU_MAX];
    unsigned count=bt_menu_items(rows), item=bt.cursor[bt.section];
    if (rows[bt_menu_focus(rows,count)]!=item) return;
    int save=0;
    switch (item) {
    case BT_EDITOR_ACCESS: bt_editor_revoke(); break;
    case BT_FORGET_PAIR:
        // Stop the live link and discard RAM keys before deleting the record.
        if (bt.mode) bt_set(BT_OFF);
        if (bt.mode || bt_bond_save(NULL)) {llp_message="Forget failed";break;}
        bt.settings.enabled=0;
        save=1;
        break;
    case BT_SETTINGS:
        bt_menu_enter(bt.settings.role==BT_CENTRAL ? BT_HOST_MENU : BT_DEVICE_MENU);
        break;
    case BT_SWITCH:
        if (bt.mode) bt_set(BT_OFF);
        else bt_open_role();
        bt.settings.enabled=bt.mode!=BT_OFF;
        save=!bt.mode && bt.saved.enabled;
        break;
    case BT_MODE: bt_mode_open(bt_role_index()); break;
    case BT_SCAN:
        bt_menu_enter(BT_SCAN_MENU);
        bt_rescan();
        break;
    case BT_CANCEL: case BT_DISCONNECT:
        bt.target.valid=0;
        bt_radio_drop();
        break;
    case BT_CONNECT: bt_start_connection(&bt.settings.device); break;
    case BT_RETRY: bt_start_connection(&bt.target); break;
    case BT_AUTO:
        bt.settings.reconnect^=1;
        if (bt.mode==BT_CENTRAL && !bt.target.valid) bt_radio_auto(bt.settings.reconnect);
        save=1;
        break;
    case BT_FORGET:
        if (bt.mode==BT_CENTRAL) bt_radio_forget();
        bt.target.valid=0;
        memset(&bt.settings.device,0,sizeof bt.settings.device);
        save=1;
        break;
    }
    if (save) bt_save_menu();
}

static void bt_open_menu(void)
{
    bt_menu_enter(BT_ROOT);
    llp_message=0;
    page=BT_VIEW;
}
