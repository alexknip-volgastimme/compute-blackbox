// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

#define BT_ACTIVE_COOKIE 0x424c4506u
extern volatile uint32_t bt_active_cookie;

enum { BT_OFF, BT_PERIPHERAL, BT_CENTRAL };
enum { BT_OK, BT_NO_TRIMS, BT_VM_IO, BT_VM_CRC, BT_CLOCK, BT_BBP, BT_SPI, BT_PROGRAM,
       BT_DMA_LAYOUT, BT_PLL, BT_BASE, BT_END, BT_ENGINE, BT_RESET, BT_AUDIO, BT_STALLED, BT_CAL_TIMER };
typedef struct {
    uint32_t step, group, op, address, vm_base, vm_mask, expected, observed;
    // Page 1 flag 1024 repurposes the retired fixed-divider probe words.
    // Keep the old count zero and the retained layout stable across updates.
    uint32_t vco_steps, rf_filter, rf_lo, rf_rx;
    uint32_t samples, pll_target, base_target, end_target, end_written;
    uint32_t pll_final, base_final, end_final, guard_head, guard_tail;
    uint32_t t34_final, rf_status, rf_us;
    uint32_t rf[7]; // Filter, TX LO, TX IQ and RX DC times, DEM reads, C08, C10.
} BtDiagnostic;
typedef struct {
    uint32_t zero_end, adv_starts, adv_events, event_irq, rx_irq, conn_events;
    uint32_t guard_samples, head, middle, tail, fault;
    uint32_t calibration, probes, coarse_bank, rows, divider, bank, lut_words, elapsed_us, lut_source;
    uint8_t thresholds[48];
} BtRunDiagnostic;
// All wire pages consist of little-endian 32-bit words. Capture on request only.
typedef struct {
    uint32_t bank, divider, comparator, reject, irq, state, connected, ready;
    uint32_t conn_irq, max_ticks, pending, group_pending, last_stop, good_guards, substep;
} BtTrace;
typedef struct {
    uint32_t valid, reason, owned, stage, group, op, address, samples;
    uint32_t starts, adv, event_irq, rx_irq, events, guards, head, middle, tail, fault;
    uint32_t lut, rows, probes, zero_end, expected, observed, pll, base, end, written;
    uint32_t pll_target, base_target, end_target, t34, vm_base, vm_mask;
} BtCrash;
typedef struct {
    uint32_t valid, ownership, boot_head, boot_middle, boot_tail;
    uint32_t after_ownership, after_head, after_middle, after_tail;
} BtRollback;
// Op 58, page 29. Current and preceding peripheral links. No key material.
typedef struct {
    uint8_t session, first_op, first_handle, deferred, auth, admitted, drained, pairing;
    uint8_t failed, encrypted, new_bond, reused, missing, subscribed, restored, reason;
} BtLinkDiagnostic;
// Op 58, page 32. Current and previous peripheral connection, metadata only.
typedef struct {
    uint16_t elapsed_10ms;
    uint8_t session, origin, reason, rx, tx, local, remote, queued, handed, acked, event_tx, att;
} BtProcedure;
// Op 58, page 33. Latest peripheral link up to first observed TX release.
// Sample bits: 0 TXTOG, 1..2 free buffers, 3..4 driver records (before service).
// first only: 7 = early version queued, 5..6 = recorded buffers after setup.
// Bit 5 alone (bit 7 clear) means setup found a busy or unstable slot.
typedef struct {
    uint16_t events, rx_seen, evt_only, irq45, calls, busy, blocked, toggles, repeats, errors;
    uint8_t first, last, len0, len1, rx_header, rx_status, stopped, session;
} BtController;
// Op 58, page 31. Only control metadata, never request/response payloads.
typedef struct {
    uint16_t first, last;
    uint8_t op, size, reply, length, error, flags;
} BtAttRecord;
typedef struct {
    uint8_t session, next, mtu, origin, ll_rx, ll_tx, tx_octets, rx_octets;
    uint16_t interval, cid, have, need;
    uint8_t rejected, lost, handed, acked, stage, reason;
    BtAttRecord requests[8];
    BtProcedure proc[2];
    BtController controller;
    // Op 58, page 34. CONNECT_IND and the first post-sync WINCNTL0/1
    // setting in us (zero until applied), retained through disconnect.
    struct {
        uint16_t interval, timeout, us;
        uint8_t sca, session;
    } window;
} BtDiscovery;
extern BtDiscovery bt_discovery;
void bt_radio_run_diagnostic(BtRunDiagnostic *out,BtDiagnostic *startup,BtTrace *live,BtCrash *crash,
                             BtTrace *prior,BtRollback *rollback,BtLinkDiagnostic links[2],BtDiscovery *discovery);
typedef struct {
    uint32_t wall, audio, timer, own_max, vector, state;
} BtIrqTiming;
void bt_irq_timing_read(BtIrqTiming *out);
unsigned bt_active_vector(void);
void bt_cpu_checkpoint(void);
int bt_cpu_available(void);
void bt_cpu_fault_snapshot(void);
void bt_rollback_started(void);
unsigned bt_radio_health(void);
void bt_radio_latch(unsigned error);
unsigned bt_radio_boot(int interrupted);
void bt_radio_diagnostic(BtDiagnostic *out);

int bt_radio_prepare(unsigned role,int (*read_flash)(uint32_t,void *,uint32_t));
int bt_radio_activate(void);
int bt_radio_start(unsigned role, int (*read_flash)(uint32_t, void *, uint32_t));
int bt_radio_memory_ok(void);
void bt_radio_stop(void);
void bt_radio_drop(void);
void bt_radio_scan(void);
void bt_radio_end_scan(void);
typedef struct {
    uint8_t addr[6], random, valid;
    char name[17];
} BtDevice;
void bt_radio_connect(const BtDevice *device,unsigned reconnect);
void bt_radio_auto(unsigned reconnect);
void bt_radio_forget(void);
int bt_radio_choice(unsigned index,BtDevice *device);
enum BtConnection { BT_DISCONNECTED, BT_ADVERTISING, BT_SCANNING, BT_CONNECTING,
                    BT_PAIRING, BT_CONNECTED, BT_DISCONNECTING, BT_FAILED };
enum BtConnection bt_radio_state(void);
const char *bt_radio_failure(void);
const char *bt_radio_local_name(void);
void bt_radio_poll(uint32_t now);
unsigned bt_radio_count(void);
const char *bt_radio_name(unsigned index, char address[13]);
int bt_radio_ready(void);
unsigned bt_radio_epoch(void);
uint32_t bt_radio_passkey(void);
int bt_radio_receive(uint32_t *packet, uint32_t *ms, uint32_t *frame);
int bt_radio_send(const uint8_t *bytes, unsigned n, uint32_t now);
enum { BT_EDITOR_REQUEST=80, BT_EDITOR_REPLY=140 };
int bt_editor_access(void);
int bt_editor_owns(uint32_t generation);
uint32_t bt_editor_prompt(void);
typedef struct {
    uint8_t rand[8], ltk[16];
    uint16_t ediv;
} BtEditorKey;
int bt_editor_decide(uint32_t generation,int allow,BtEditorKey *save);
void bt_editor_restore(const BtEditorKey *key);
int bt_editor_trusted(void);
void bt_editor_revoke(void);
void bt_editor_status(uint8_t *out);
unsigned bt_editor_value_size(void);
unsigned bt_editor_take(uint8_t *request,uint32_t *generation,int *authorized);
void bt_editor_finish(uint32_t generation,const uint8_t *reply,unsigned n);
int bt_editor_event(uint32_t generation,const uint8_t *body,unsigned n);
uint32_t bt_receipt_ms(void);
uint32_t bt_receipt_frame(void);
