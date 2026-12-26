// SPDX-License-Identifier: GPL-3.0-only
#include "radio.h"

#ifndef BT_EXPERIMENT_ZERO_END
#define BT_EXPERIMENT_ZERO_END 0
#endif
#ifndef BT_EXPERIMENT_WIFI_DMA_OFF
#define BT_EXPERIMENT_WIFI_DMA_OFF 0
#endif

#define BLE_DEVICE_NAME "COMPUTE"
#define BLE_NAME_HEX 0
#define BLE_CENTRAL 1
#define BLE_ADV_INTERVAL 400u
#define BLE_SCAN_INTERVAL 160u
#define BLE_SCAN_WINDOW 16u
#define BLE_CENTRAL_INTERVAL 24u
#define BLE_CONN_MIN 12u
#define BLE_CONN_MAX 24u
#define BLE_HW_IRQ_PRIO 1u
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")
static void bt_end_written(void);
static uint32_t bt_rf_apply(unsigned addr,unsigned window,uint32_t v,const uint8_t *factory);
static void bt_rf_complete(void);
static uint32_t bt_rf_c08(void);
static uint32_t bt_rf_c10(void);
// BlackBox_023 le_hw_init writes 0x0901 to 0x28034 before BASE and END.
#define FM1_BLE_T34_VALUE 0x0901u
#define FM1_BB_END_WRITTEN() bt_end_written()
static int bt_before_arm(void);
static void bt_irq_enter(unsigned event);
#define BLE_IRQ_BEFORE_ACK(event) bt_irq_enter(event)
static int bt_irq_event(unsigned event);
extern volatile uint32_t cpu_audio_ticks, cpu_timer_ticks;
typedef struct { uint32_t tick, audio, timer; } BtIrqStamp;
static BtIrqStamp bt_irq_stamp(void);
static uint32_t bt_irq_elapsed(BtIrqStamp begin);
#define BLE_ISR_STAMP BtIrqStamp
#define BLE_ISR_NOW() bt_irq_stamp()
#define BLE_ISR_ELAPSED(begin) bt_irq_elapsed(begin)
static void bt_quiesce(unsigned error);
static void bt_freeze(unsigned reason);
static void bt_calibrate(void);
static uint32_t bt_lut_word(unsigned entry,unsigned cmd,uint32_t word);
static int bt_cal_wait(unsigned us);
static void bt_adv_started(void);
#define BLE_ADV_STARTED() bt_adv_started()
#define BLE_CHECK_ARM() bt_before_arm()
#define BLE_IRQ_ENTER(event) bt_irq_event(event)
#define BLE_STOP_TIMEOUT() bt_quiesce(BT_STALLED)
#define FM1_LUT_WORD(entry,cmd,data) bt_lut_word(entry,cmd,data)
static BtLinkDiagnostic security[2] __attribute__((section(".ble.report")));
static uint32_t auth_end, response_end;
enum { BT_QUEUED=1, BT_DRIVER=2, BT_BUSY=4, BT_LOST=8 };
static BtAttRecord *bt_last_request(void)
{
    return &bt_discovery.requests[(bt_discovery.next-1u)&7u];
}
static void editor_key_used(int bonded);
static void editor_encrypted(void);
static void editor_disconnected(uint8_t reason);
#define COMPUTE_LINK_DOWN(reason) editor_disconnected(reason)
#define COMPUTE_PAIR_REQUEST() (++security[0].pairing)
#define COMPUTE_PAIR_FAILED(code) (security[0].failed=(code))
#define COMPUTE_KEY_MISSING() (++security[0].missing)
#define COMPUTE_ENCRYPTED() editor_encrypted()
#define COMPUTE_EDITOR_KEY_USED(bonded) editor_key_used(bonded)
static void controller_tx(unsigned s);
#define COMPUTE_EDITOR_GATT 1
#define BLE_CCM_CACHE_ROUNDS 1
#include "ble_stack.c"
#include "editor_transport.h"

// Only the observed initial 60 ms interval, regardless of peer OS.
// Put one legal LL_VERSION_IND in the first TX slot before the engine
// claims it for an empty PDU (Core Vol 6 B 5.1.5). Never reclaim a slot.
static void __attribute__((section(".xip_cold"),noinline)) peripheral_start(void)
{
    if (drv.state!=HW_CONN || drv.master) return;
    bt_discovery.window.session=bt_discovery.session;
    bt_discovery.window.interval=bll.interval;
    bt_discovery.window.timeout=bll.timeout;
    bt_discovery.window.sca=drv.sca;
    if (bll.interval!=48) return;
    unsigned s=hw_tx_read();
    if ((s&6u)!=6u || hw_tx_read()!=s) {
        bt_discovery.controller.first=0x20u; // Already busy or changing.
        return;
    }
    if (!ll_version_send()) return;
    bll.lproc=P_VER;
    bll.lproc_t=ble_hw_time_us();
    hw_tx_service(); // Fresh ownership snapshot and the normal handoff.
    bt_discovery.controller.first |= 0x80u | (drv.tx_rec[0]<<5) | (drv.tx_rec[1]<<6);
}

// Read only the driver's existing decision and header lengths. No extra
// controller polling. Freeze on release even if the 8-bit ACK counter wraps.
static void __attribute__((section(".xip_cold"),noinline)) controller_tx(unsigned s)
{
    BtController *c=&bt_discovery.controller;
    unsigned recorded=drv.tx_rec[0] | (drv.tx_rec[1]<<1);
    unsigned sample=s | (recorded<<3);
    if (!c->calls) c->first|=sample;
    else if ((c->last^sample)&1u) ++c->toggles;
    c->last=sample;
    c->len0=CB->txdhdr[0]>>8;
    c->len1=CB->txdhdr[1]>>8;
    if (!(s&6u)) {
        ++c->busy;
        if (ble_ll_hw_tx_pending()) ++c->blocked;
    }
    if (++c->calls==65535) c->stopped=2;
    if ((s>>1)&recorded) c->stopped=1;
}

static uint8_t trusted_editor; // Names and BLE addresses do not identify a trusted editor.
static void editor_key_used(int bonded)
{
    ed.bonded=bonded;
    // A matching key identifier alone is not proof of encryption.
    batt.ccc_editor=ed.subscribed=ed.decision=0;
}
static void editor_encrypted(void)
{
    int bonded=ed.bonded;
    ++security[0].encrypted;
    if (bonded) ++security[0].reused;
    // Windows can keep its CCCD registration when reconnecting with the same LTK.
    // All editor data paths still require an encrypted connection.
    batt.ccc_editor=ed.subscribed=bonded ? bonded_editor_ccc : 0;
    security[0].restored=ed.subscribed;
    ed.decision=bonded && trusted_editor ? 1 : 0;
}
// Keep the TX helpers after the audio tables. Leave discovery_snapshot in
// normal text for the DMA8 XIP cache layout on both profiles.
// Sample the TX cursor only at disconnect or USB capture. P_TERM discards
// queued frames. Drained means handed to the driver, not peer confirmation.
static void __attribute__((section(".xip_cold"))) editor_tx_snapshot(void)
{
    if (security[0].admitted && bll.lproc!=P_TERM && (int32_t)(bll.rd-auth_end)>=0)
        security[0].drained=1;
}
static void discovery_snapshot(void)
{
    BtProcedure *p=&bt_discovery.proc[0];
    p->elapsed_10ms=ble_min((hwd.us-bll.t_start)/10000u,65535u);
    p->session=bt_discovery.session;
    p->rx=bt_discovery.ll_rx;
    p->tx=bt_discovery.ll_tx;
    p->local=bll.lproc;
    p->remote=bll.rproc;
    p->queued=bll.ctrl_n ? bll.ctrl[bll.ctrl_rd][0] : 255;
    p->handed=bll.handed;
    p->acked=bll.acked;
    p->att=bt_discovery.requests[0].size!=0;
    bt_discovery.interval=bll.interval;
    bt_discovery.tx_octets=bll.max_tx;
    bt_discovery.rx_octets=bll.max_rx;
    bt_discovery.handed=bll.handed;
    bt_discovery.acked=bll.acked;
    bt_discovery.have=bhs.have;
    bt_discovery.need=bhs.need;
    if (bhs.have>=4) bt_discovery.cid=ble_rd16(bhs.rx+2);
}
static void editor_disconnected(uint8_t reason)
{
    if (bll.central) return;
    editor_tx_snapshot();
    security[0].reason=reason;
    discovery_snapshot();
    bt_discovery.proc[0].reason=bt_discovery.reason=reason;
    bt_discovery.proc[0].origin=bt_discovery.origin=bll.term_rx ? 1 : bll.lproc==P_TERM ? 2 : 3;
    BtAttRecord *record=bt_last_request();
    if (record->size && !(record->flags & (BT_DRIVER|BT_LOST))) {
        record->flags|=BT_LOST;
        ++bt_discovery.lost;
    }
}
void bt_editor_status(uint8_t *out)
{
    out[0]=2; out[1]=ed.decision;
    for (unsigned i=0;i<4;++i) out[2+i]=ed.current>>(8*i);
}
#include "ble_vm.c"

enum { BT_QUEUE = 64, BT_RETRY_MS=1500, BT_INIT_TIMEOUT_MS=12000 };
struct BtRx {
    uint32_t packet, ms, frame;
};
struct BtTx {
    uint32_t packet, ms;
};
static struct {
    struct BtRx rx[BT_QUEUE];
    struct BtTx tx[BT_QUEUE];
    volatile uint32_t rx_write, rx_read, tx_write, tx_read;
    volatile unsigned epoch;
    volatile uint8_t connected, ready, overflow, closing;
    uint8_t role, selected, retry, reconnect, user_scan, attempted, established, timed_out;
    struct ble_scan_tab nearby;
    uint8_t listed[BLE_SCAN_N];
    unsigned count;
    struct ble_peer peer;
    struct ble_keys keys;
    uint32_t retry_at, age_at;
    uint32_t remote_ms, offset, arrival;
    uint16_t timestamp;
    uint8_t time_valid;
} link;

// Outside the resettable stack arena. A watchdog can interrupt any acquisition.
static volatile struct {
    uint32_t owned, clk, enable, analog, wf[6], c40, c78, c7c, brcon, agc, fault;
    BtDiagnostic diag;
    BtRunDiagnostic run;
} radio __attribute__((section(".noinit.bt_saved")));
static const uint32_t wf_regs[]={0x14040,0x14044,0x14048,0x1404c,0x14050,0x1405c};
static volatile BtTrace trace __attribute__((section(".noinit.bt_saved")));
static volatile struct {
    BtCrash crash;
    BtTrace trace;
    BtRollback boot;
} history __attribute__((section(".noinit.bt_saved")));
enum { BT_FAULT_TAG=0x42390600u, BT_HISTORY=0x42540601u };
enum { RADIO_CLOCK=1, RADIO_FRONTEND, RADIO_BASEBAND };
enum { BT_STEP_VM=16, BT_STEP_MEMORY, BT_STEP_CLOCK, BT_STEP_VERIFY };

static volatile uint32_t dma_head __attribute__((section(".ble.dma.head")));
static volatile uint32_t dma_middle __attribute__((section(".ble.dma.middle")));
static volatile uint32_t dma_tail __attribute__((section(".ble.dma.tail")));
enum { BT_DMA_GUARD=0x94bde712u };

static void bt_end_written(void)
{
    fm1_ble_sync();
    radio.diag.end_written=FM1_BT_BB_END;
    radio.diag.samples|=1u;
}

int bt_radio_memory_ok(void)
{
    return dma_head==BT_DMA_GUARD && dma_middle==BT_DMA_GUARD && dma_tail==~BT_DMA_GUARD;
}

static struct {
    uint32_t check_at, progress_at, events, irq_window, irq_count;
    unsigned state;
} watch;

static void bt_sample_guards(void)
{
    radio.run.head=dma_head;
    radio.run.middle=dma_middle;
    radio.run.tail=dma_tail;
    ++radio.run.guard_samples;
    if (radio.run.head==BT_DMA_GUARD && radio.run.middle==BT_DMA_GUARD && radio.run.tail==~BT_DMA_GUARD)
        trace.good_guards=radio.run.guard_samples;
}

static void bt_quiesce(unsigned error)
{
    if (radio.run.fault) return;
    radio.run.fault=error;
    bt_sample_guards();
    fm1_ble_irqs_hold(1);
    FM1_BLE_IEN=0;
    FM1_BLE_G2EN=0;
    FM1_BLE_CON=0;
    FM1_BT_BLE_EN&=~1u;
    fm1_ble_sync();
    bt_freeze(error);
    bt_cpu_fault_snapshot();
}

static int bt_match(uint32_t actual,uint32_t target,unsigned error)
{
    if (actual==target) return 1;
    radio.diag.expected=target;
    radio.diag.observed=actual;
    bt_quiesce(error);
    return 0;
}

static int bt_check_window(void)
{
    if (radio.run.fault) return 0;
    if (!bt_radio_memory_ok()) { bt_quiesce(BT_DMA_LAYOUT); return 0; }
    if (!bt_match(FM1_BT_PLL_TBL,radio.diag.pll_target,BT_PLL) ||
        !bt_match(FM1_BT_BB_BASE,radio.diag.base_target,BT_BASE)) return 0;
    uint32_t end=FM1_BT_BB_END;
    if (!end && radio.run.zero_end) return 1;
    return bt_match(end,radio.diag.end_target,BT_END);
}

static int bt_before_arm(void)
{
    if (!bt_check_window()) return 0;
    for (unsigned i=0;i<8;i++) {
        unsigned target=i==HW_LINK ? 0x8000u|BB_OFF(CB) : 0;
        if (!bt_match(bb.inst[i],target,BT_DMA_LAYOUT)) return 0;
    }
    for (unsigned i=0;i<2;i++) {
        if (!bt_match(CB->rxptr[i],BB_OFF(bb.rx[i].buf+HW_SWHDR),BT_DMA_LAYOUT) ||
            !bt_match(CB->txptr[i],BB_OFF(bb.tx[i].buf+HW_SWHDR),BT_DMA_LAYOUT)) return 0;
    }
    return bt_match(CB->rxmaxbuf,255,BT_DMA_LAYOUT);
}

static void bt_adv_started(void) { ++radio.run.adv_starts; }

static unsigned irq_state;
static void bt_irq_enter(unsigned event)
{
    irq_state=drv.state;
    trace.irq=256u+(event ? 45 : 29); // If the ACK stalls, retain which write was attempted.
}

static int bt_irq_event(unsigned event)
{
    trace.irq=event ? 45 : 29;
    // At 1M PHY even the interframe spacing is 150 us. 64 interrupts per
    // millisecond cannot be RX and event completions on this one link.
    uint32_t ticks=fm1_ticks();
    if (ticks-watch.irq_window>=1000u*FM1_TICKS_PER_US) {
        watch.irq_window=ticks;
        watch.irq_count=0;
    }
    if (++watch.irq_count>64) bt_quiesce(BT_STALLED);
    trace.state=drv.state;
    if (event && drv.state==HW_CONN) ++trace.conn_irq;
    if (!bt_radio_memory_ok()) bt_quiesce(BT_DMA_LAYOUT);
    if (radio.run.fault) return 0;
    if (event) {
        ++radio.run.event_irq;
        if (drv.state==HW_ADV) ++radio.run.adv_events;
    } else ++radio.run.rx_irq;
    return 1;
}

static BtIrqTiming irq_timing __attribute__((section(".ble.report")));

static BtIrqStamp bt_irq_stamp(void)
{
    BtIrqStamp s;
    do {
        s.audio=cpu_audio_ticks;
        s.timer=cpu_timer_ticks;
        s.tick=fm1_ticks();
    } while (s.audio!=cpu_audio_ticks || s.timer!=cpu_timer_ticks);
    return s;
}

unsigned bt_active_vector(void)
{
    return radio.owned==RADIO_BASEBAND && !radio.run.fault ? trace.irq & 255u : 0;
}

void bt_irq_timing_read(BtIrqTiming *out)
{
    int active=radio.owned==RADIO_BASEBAND && !radio.run.fault;
    if (active) fm1_ble_irqs_hold(1);
    *out=irq_timing;
    if (active && !radio.run.fault) fm1_ble_irqs_hold(0);
}

static uint32_t bt_irq_elapsed(BtIrqStamp begin)
{
    BtIrqStamp end=bt_irq_stamp();
    uint32_t duration=end.tick-begin.tick;
    uint32_t audio=end.audio-begin.audio, timer=end.timer-begin.timer;
    uint32_t own=duration-audio-timer;
    if (own>irq_timing.own_max) irq_timing.own_max=own;
    if (duration>irq_timing.wall) {
        irq_timing.wall=duration; irq_timing.audio=audio; irq_timing.timer=timer;
        irq_timing.vector=bt_active_vector(); irq_timing.state=irq_state;
    }
    trace.state=drv.state;
    radio.run.conn_events=ble_hw_stat.events;
    if (trace.max_ticks<duration) trace.max_ticks=duration;
    trace.irq=0;
    return duration;
}

static void bt_radio_history(BtTrace *live,BtCrash *crash,BtTrace *prior,BtRollback *rollback)
{
    *live=trace;
    if (radio.owned) { live->last_stop=fm1_ble_bc.stop; live->substep=fm1_ble_bc.gop; }
    if (history.crash.valid==BT_HISTORY) {
        *crash=history.crash;
        *prior=history.trace;
        *rollback=history.boot;
    } else {
        *crash=(BtCrash){0};
        *prior=(BtTrace){0};
        *rollback=(BtRollback){0};
    }
}

void bt_radio_run_diagnostic(BtRunDiagnostic *out,BtDiagnostic *startup,BtTrace *live,BtCrash *crash,
                             BtTrace *prior,BtRollback *rollback,BtLinkDiagnostic links[2],BtDiscovery *discovery)
{
    int active=radio.owned==RADIO_BASEBAND && !radio.run.fault;
    if (active) {
        fm1_ble_irqs_hold(1);
        radio.run.conn_events=ble_hw_stat.events;
    }
    if (active && ble_connected() && !ble_ll_central()) {
        editor_tx_snapshot();
        discovery_snapshot();
    }
    *discovery=bt_discovery;
    links[0]=security[0];
    links[1]=security[1];
    *startup=radio.diag;
    *out=radio.run;
    bt_radio_history(live,crash,prior,rollback);
    if (active && !radio.run.fault) fm1_ble_irqs_hold(0);
}

unsigned bt_radio_health(void)
{
    if (!bt_radio_memory_ok()) bt_quiesce(BT_DMA_LAYOUT);
    // TIMER5 advances this millisecond counter even with USB disconnected.
    uint32_t now=bt_receipt_ms();
    if (!radio.run.fault && now-watch.check_at>=20) {
        watch.check_at=now;
        bt_cpu_checkpoint();
        fm1_ble_irqs_hold(1);
        if (!bt_cpu_available()) bt_quiesce(BT_AUDIO);
        if (drv.state==HW_OFF ? bt_check_window() : bt_before_arm()) {
            bt_sample_guards();
            uint32_t regs[5];
            fm1_ble_irq_regs(regs);
            trace.pending=regs[1];
            trace.group_pending=regs[3];
            unsigned progress=drv.state==HW_CONN ? ble_hw_stat.events : radio.run.event_irq;
            if (drv.state==HW_OFF || watch.state!=drv.state || watch.events!=progress) {
                watch.state=drv.state;
                watch.progress_at=now;
                watch.events=progress;
            } else {
                // Three negotiated connection intervals, or four advertising periods.
                uint32_t limit=drv.state==HW_CONN ? (15u*drv.interval+3u)/4u+500u : 1100u;
                if (now-watch.progress_at>limit) bt_quiesce(BT_STALLED);
            }
        }
        if (!radio.run.fault) fm1_ble_irqs_hold(0);
    }
    return radio.run.fault;
}

#include "rf_calibration.h"

static void bt_clear_stack(void)
{
    extern uint8_t _ble_radio_start[], _ble_radio_end[];
    ble_zero(_ble_radio_start,(uintptr_t)_ble_radio_end-(uintptr_t)_ble_radio_start);
}

static void bt_capture(void)
{
    if (fm1_ble_bc.now>>24!=0xb1) return;
    radio.diag.step=fm1_ble_bc.now>>16&255;
#if !COMPUTE_UNIFIED || COMPUTE_SCALE_TRACE
    radio.diag.group=fm1_ble_bc.now&255;
    radio.diag.op=fm1_ble_bc.op;
    radio.diag.address=fm1_ble_bc.addr;
#endif
}

void bt_radio_latch(unsigned error)
{
    radio.fault=error ? BT_FAULT_TAG|error : 0;
    fm1_ble_sync();
}

void bt_radio_diagnostic(BtDiagnostic *out) { *out=radio.diag; }

// Separate CPU-side address checks from the engine register readback.
static int bt_in_arena(uintptr_t addr,unsigned size)
{
    uintptr_t begin=(uintptr_t)&dma_head+sizeof dma_head, end=(uintptr_t)&dma_tail;
    return !(addr&3) && addr>=begin && addr<=end && size<=end-addr;
}
_Static_assert(HW_RXBUF>=264 && HW_TXBUF>=255 && HW_SWHDR>=2,"maximum hardware PDU and header");
_Static_assert(sizeof bb < 0x8000u,"16-bit baseband offsets");

static void bt_stream_reset(void)
{
    link.tx_read=link.tx_write;
    link.rx_read=link.rx_write;
    link.time_valid=0;
    link.overflow=0;
    ++link.epoch;
}

BLE_API void ble_app_state(void)
{
    unsigned connected=ble_connected(), ready=ble_midi_ready();
    if (connected && !link.connected && !ble_ll_central()) {
        security[1]=security[0];
        security[0]=(BtLinkDiagnostic){.session=security[1].session==255 ? 1 : security[1].session+1};
        BtProcedure prior=bt_discovery.proc[0];
        bt_discovery=(BtDiscovery){.session=security[0].session,.mtu=23,.ll_rx=255,.ll_tx=255};
        bt_discovery.proc[1]=prior;
        bt_discovery.controller.session=security[0].session;
        peripheral_start();
        response_end=0;
    }
    if (connected!=link.connected || (link.ready && !ready)) bt_stream_reset();
    trace.connected=connected;
    trace.ready=ready;
    link.connected=connected;
    if (!connected) link.closing=0;
    link.ready=ready && !link.closing;
    if (link.ready) link.established=1;
}

BLE_API void ble_app_bond(const uint8_t rand[8], uint16_t ediv, const uint8_t ltk[16])
{
    // Only a physical Allow on this encrypted link can persist the new bond.
    ++security[0].new_bond;
    ed.bonded=1;
    trusted_editor=ed.decision==1;
    bonded_editor_ccc=ed.subscribed;
    (void)rand; (void)ediv; (void)ltk;
}

BLE_API void ble_app_peer_id(const uint8_t irk[16], const uint8_t addr[6], uint8_t random)
{
    (void)irk; (void)addr; (void)random;
}

BLE_API void ble_app_central_keys(const struct ble_keys *keys)
{
    // A pairing completion after a manual close must not resurrect its bond.
    if (!link.selected || link.closing) return;
    link.keys=*keys;
    if (keys->has&BLE_KEYS_LTK) {
        ble_cpy(link.peer.ltk,keys->ltk,sizeof link.peer.ltk);
        ble_cpy(link.peer.rand,keys->rand,sizeof link.peer.rand);
        link.peer.ediv=keys->ediv;
        link.peer.bonded=1;
        if (keys->has&BLE_KEYS_AUTH) link.peer.sec|=BLE_PEER_AUTH;
    }
}

BLE_API int ble_app_midi_peek(uint32_t *packet, uint32_t *ms)
{
    if (!link.ready || link.tx_read==link.tx_write) return 0;
    BLE_BARRIER();
    struct BtTx event=link.tx[link.tx_read%BT_QUEUE];
    *packet=event.packet;
    *ms=event.ms;
    return 1;
}

BLE_API void ble_app_midi_pop(void)
{
    BLE_BARRIER();
    ++link.tx_read;
}

// Unwrap the peer's 13-bit clock and track the least delayed arrival.
// A burst in a single radio event retains the sender's spacing.
BLE_API void ble_app_midi_in(uint32_t packet, uint16_t ts, uint16_t last_ts)
{
    if (!link.role || link.closing || link.overflow) return;
    if (link.rx_write-link.rx_read==BT_QUEUE) {
        link.overflow=1;
        return;
    }
    uint32_t now=bt_receipt_ms();
    uint32_t age=(last_ts-ts)&8191u, elapsed=now-link.arrival;
    uint32_t delta=(ts-link.timestamp)&8191u;
    if (!link.time_valid || elapsed>=4000 || delta>=4000) {
        link.remote_ms=0;
        link.offset=now-age;
    } else {
        link.remote_ms+=delta;
        uint32_t proposed=now-age-link.remote_ms;
        if ((int32_t)(proposed-link.offset)<0 || (int32_t)(proposed-link.offset)>100)
            link.offset=proposed;
    }
    link.timestamp=ts;
    link.arrival=now;
    link.time_valid=1;
    struct BtRx *entry=&link.rx[link.rx_write%BT_QUEUE];
    *entry=(struct BtRx){packet,link.remote_ms+link.offset,bt_receipt_frame()};
    BLE_BARRIER();
    ++link.rx_write;
}

int bt_radio_receive(uint32_t *packet, uint32_t *ms, uint32_t *frame)
{
    fm1_ble_irqs_hold(1);
    if (link.overflow) bt_stream_reset();
    int have=link.rx_read!=link.rx_write;
    if (have) {
        struct BtRx entry=link.rx[link.rx_read++%BT_QUEUE];
        *packet=entry.packet;
        *ms=entry.ms;
        *frame=entry.frame;
    }
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
    return have;
}

int bt_radio_send(const uint8_t *bytes, unsigned n, uint32_t now)
{
    unsigned status=bytes[0], sysex=status==0xf0;
    unsigned count=sysex ? (n+2)/3 : 1;
    unsigned start=link.tx_write;
    if (!link.ready || count>BT_QUEUE-(start-link.tx_read)) return 0;
    unsigned epoch=link.epoch;
    for (unsigned i=0;i<count;++i) {
        unsigned left=n-3*i, size=left>3 ? 3 : left;
        uint32_t packet=sysex ? (left>3 ? 4 : 4+size) :
                        status<0xf0 ? status>>4 : status>=0xf8 ? 15 : n==1 ? 5 : n;
        for (unsigned j=0;j<size;++j) packet|=(uint32_t)bytes[3*i+j]<<(8*(1+j));
        link.tx[(start+i)%BT_QUEUE]=(struct BtTx){packet,now};
    }
    fm1_ble_irqs_hold(1);
    int sent=link.ready && epoch==link.epoch;
    if (sent) {
        BLE_BARRIER();
        link.tx_write=start+count;
    }
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
    return sent;
}

struct BtVm {
    int (*read)(uint32_t, void *, uint32_t);
    uint32_t base;
    int io_error;
};

static int bt_vm_read(void *context,uint32_t off,uint8_t *out,uint32_t n)
{
    struct BtVm *vm=context;
    if (off<BLE_VM_HW || off>BLE_VM_HW+BLE_VM_HW_SIZE || n>BLE_VM_HW+BLE_VM_HW_SIZE-off) return -1;
    int rc=vm->read(vm->base+(off-BLE_VM_HW),out,n);
    if (rc) vm->io_error=1;
    return rc;
}

// The captured common RF program also enables the Wi-Fi frame transport
// (Optimist WIFI-HW-FACTS section 2; Black Box V23 image offset 0x5eb3e).
// COMPUTE has no Wi-Fi owner or frame buffers. These are NOT the BLE RAM
// engine or ALNK registers. Keep the existing rollback sequence in one place.
static void bt_wifi_dma_stop(void)
{
    FM1_RF_REG(0x30f04u)=0xe00u;
    FM1_RF_REG(0x30f00u)=0;
    FM1_RF_REG(0x30f04u)=0;
    fm1_ble_sync();
}

int bt_radio_prepare(unsigned role,int (*read_flash)(uint32_t,void *,uint32_t))
{
    fm1_ble_irqs_hold(1);
    bt_radio_latch(0);
    fm1_ble_crumb_boot();
    radio.diag=(BtDiagnostic){.samples=1024u};
    radio.run=(BtRunDiagnostic){0};
    trace=(BtTrace){0};
    fm1_ble_step(BT_STEP_VM);
    // Both installers preserve the unit's own log before BTIF. Modern's
    // stock 0x9f000 is repurposed by LIB5. Never read it as factory data.
    const uint32_t vm_areas[]={0xbd000u,
#if !COMPUTE_MODERN
        0xbc000u,0xa3000u,0xa5000u,BLE_VM_HW,BLE_VM_HW2
#endif
    };
    struct ble_rf_trims trims;
    struct ble_vm_info info;
    struct BtVm vm={read_flash,0,0};
    int found=0, error=BT_NO_TRIMS;
    unsigned count=sizeof vm_areas/sizeof *vm_areas;
#if COMPUTE_DUAL
    extern unsigned compute_modern;
    if (compute_modern) count=1;
#endif
    for (unsigned i=0;i<count && !found;++i) {
        vm.base=vm_areas[i];
        vm.io_error=0;
        found=ble_vm_scan(bt_vm_read,&vm,&info,&trims,0,0);
        if (info.area || vm.io_error) {
            radio.diag.vm_base=vm.base;
            radio.diag.vm_mask=info.have;
            error=vm.io_error ? BT_VM_IO : (info.have&8) && !info.ok187 ? BT_VM_CRC : BT_NO_TRIMS;
        }
    }
    if (!found) { bt_capture(); return error; }
    fm1_ble_step(BT_STEP_MEMORY);
    if ((uintptr_t)&bb+sizeof bb>(uintptr_t)&dma_middle ||
        (uintptr_t)fm1_ble_pll_tbl<(uintptr_t)&dma_middle+sizeof dma_middle ||
        !bt_in_arena((uintptr_t)&bb,sizeof bb) ||
        !bt_in_arena((uintptr_t)fm1_ble_pll_tbl,sizeof fm1_ble_pll_tbl)) {
        bt_capture();
        return BT_DMA_LAYOUT;
    }
    uint8_t addr[6];
    uint32_t hash=2166136261u;
    for (unsigned i=0;i<sizeof trims.x187;++i) hash=(hash^trims.x187[i])*16777619u;
    for (unsigned i=0;i<4;++i) addr[i]=hash>>(8*i);
    addr[4]=trims.x106[0];
    addr[5]=0xc0|(trims.x106[1]&63);

    // BLERAM is NOLOAD. Start from known state only when the user
    // enables a role, including after a prior warm reset.
    bt_clear_stack();
    irq_timing=(BtIrqTiming){0};
    dma_head=dma_middle=BT_DMA_GUARD;
    dma_tail=~BT_DMA_GUARD;
    link.role=role;
    fm1_ble_step(FM1_BLE_STEP_STACK_INIT);
    ble_init(addr,1);
    fm1_ble_step(BT_STEP_CLOCK);
    radio.clk=FM1_CLK_CON1_BT;
    radio.owned=RADIO_CLOCK;
    // wf_clk_rst_init releases the shared domain BEFORE the first BBP access.
    FM1_CLK_CON1_BT &= ~(3u<<14);
    fm1_ble_sync();
    uint32_t gated=FM1_CLK_CON1_BT & (3u<<14);
    if (gated) { radio.diag.observed=gated; error=BT_CLOCK; goto failed; }
    radio.enable=FM1_WL_BTEN;
    radio.analog=FM1_RF_REG(FM1_WL_A00);
    for (unsigned i=0;i<6;++i) radio.wf[i]=FM1_RF_REG(wf_regs[i]);
    radio.c40=FM1_BT_C40;
    radio.c78=FM1_BT_C78;
    radio.c7c=FM1_BT_C7C;
    radio.brcon=FM1_BT_BRCON;
    radio.agc=FM1_BT_AGC0;
    radio.owned=RADIO_FRONTEND;
    fm1_ble_step(FM1_BLE_STEP_RF_INIT);
    struct BtCalibration scratch={.start=0};
    cal=&scratch;
    rfs_rf_up(trims.x106,trims.x107,trims.x108,trims.x187);
    cal=0;
    if (radio.run.calibration==BT_CAL_CLOCK) { error=BT_CAL_TIMER; goto failed; }
    if (fm1_ble_rf_stat.bbp_timeouts) { error=BT_BBP; goto failed; }
    if (fm1_ble_rf_stat.spi_timeouts) { error=BT_SPI; goto failed; }
    if (fm1_ble_rf_stat.bad_op) { error=BT_PROGRAM; goto failed; }

    if (radio.run.calibration==BT_CAL_VALID && radio.run.lut_words!=128) { error=BT_PROGRAM; goto failed; }
    if (radio.run.calibration && !fm1_rfc_rn_en()) { error=BT_CAL_TIMER; goto failed; }
    radio.run.lut_source=radio.run.calibration==BT_CAL_VALID ? 2 : 1;
#if BT_EXPERIMENT_WIFI_DMA_OFF
    // Controlled isolation experiment: remove the unused bus master after RF
    // setup, before audio resumes. Keep shared RF clocks and BLE DMA intact.
    bt_wifi_dma_stop();
#endif
    bt_capture();
    return BT_OK;
failed:
    bt_capture();
    bt_radio_stop();
    return error;
}

// Called after the original audio DMA has reopened and completed silent banks.
// RF setup owns no active LE link. Both BLE IRQs remain masked until this returns.
int bt_radio_activate(void)
{
    int error=BT_OK;
    unsigned role=link.role;
    if (radio.owned!=RADIO_FRONTEND || radio.run.fault) return BT_ENGINE;
    radio.owned=RADIO_BASEBAND;
    radio.diag.pll_target=(uint32_t)(uintptr_t)fm1_ble_pll_tbl;
    radio.diag.base_target=(uint32_t)(uintptr_t)&bb;
    radio.diag.end_target=radio.diag.base_target+sizeof bb;
    ble_hw_wl82_baseband_start();
    fm1_ble_sync();
    fm1_ble_step(BT_STEP_VERIFY);
    uint32_t expected[]={radio.diag.pll_target,radio.diag.base_target,radio.diag.end_target};
    uint32_t observed[]={FM1_BT_PLL_TBL,FM1_BT_BB_BASE,FM1_BT_BB_END};
#if !COMPUTE_UNIFIED || COMPUTE_SCALE_TRACE
    radio.diag.pll_final=observed[0];
    radio.diag.base_final=observed[1];
    radio.diag.end_final=observed[2];
    radio.diag.t34_final=FM1_BLE_T34;
    radio.diag.guard_head=dma_head;
    radio.diag.guard_tail=dma_tail;
    radio.diag.samples|=2u;
#endif
    for (unsigned i=0;i<3;++i) {
        if (i==2 && radio.diag.end_written && radio.diag.end_written!=expected[i]) {
            observed[i]=radio.diag.end_written;
        } else if (i==2 && BT_EXPERIMENT_ZERO_END && !observed[i]) {
            radio.run.zero_end=1;
            continue;
        }
        if (expected[i]==observed[i]) continue;
        radio.diag.expected=expected[i];
        radio.diag.observed=observed[i];
        error=BT_PLL+i;
        goto failed;
    }
    if (!bt_radio_memory_ok()) { error=BT_DMA_LAYOUT; goto failed; }
    uint32_t enables=(FM1_BLE_CON&1)|((FM1_BT_BLE_EN&1)<<1);
    if (enables!=3) {
        radio.diag.expected=3;
        radio.diag.observed=enables;
        error=BT_ENGINE;
        goto failed;
    }
    fm1_ble_step(FM1_BLE_STEP_ENABLE);
    ble_ll_scan(role==BT_CENTRAL);
    if (role==BT_PERIPHERAL) {
        ble_enable(1);
        if (radio.run.fault) { error=radio.run.fault; goto failed; }
        if (drv.state!=HW_ADV) { error=BT_ENGINE; goto failed; }
        bt_sample_guards();
    }
    watch.check_at=watch.progress_at=bt_receipt_ms();
    watch.state=drv.state;
    fm1_ble_step(FM1_BLE_STEP_RUNNING);
    bt_capture();
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
    return BT_OK;
failed:
    bt_capture();
    bt_radio_stop();
    return error;
}

// Existing standalone callers can still initialize the complete radio.
int bt_radio_start(unsigned role,int (*read_flash)(uint32_t,void *,uint32_t))
{
    int error=bt_radio_prepare(role,read_flash);
    return error ? error : bt_radio_activate();
}

static void bt_release(int warm)
{
    fm1_ble_irqs_hold(1);
    // Never call a link-layer callback during rollback: it can restart a link.
    if (radio.owned==RADIO_BASEBAND) {
        if (!warm) {
            if (ble_connected() && !bll.central) {
                editor_disconnected(0);
                bt_discovery.proc[0].origin=bt_discovery.origin=radio.run.fault ? 5 : 4;
            }
            radio.run.conn_events=ble_hw_stat.events;
            if (radio.run.adv_starts && !radio.run.fault) bt_sample_guards();
        }
        if (!warm && !radio.run.fault) fm1_ble_link_stop(HW_LINK,HW_STOP_WAIT_US);
        FM1_BLE_IEN=0;
        FM1_BLE_G2EN=0x100u; // clear pending group 2 with link enable down
        FM1_BLE_G2EN=0;
        FM1_BLE_IACK=0x101u;
        FM1_BLE_CON=0;
        FM1_BT_BLE_EN&=~1u;
        fm1_ble_sync();
        FM1_BT_BB_BASE=0;
        FM1_BT_BB_END=0;
    }
    if (radio.owned>=RADIO_FRONTEND) {
        FM1_BT_PLL_TBL=0;
        FM1_BT_AGC0=radio.agc;
        FM1_BT_C7C=radio.c7c;
        FM1_BT_C78=radio.c78;
        FM1_BT_BRCON=radio.brcon;
        FM1_BT_C40=radio.c40;
        // Group 3 of the RF program enables the shared PHY frame DMA. No
        // Wi-Fi owner exists in COMPUTE. Disable it before withdrawing clocks.
        bt_wifi_dma_stop();
        FM1_WL_BTEN=radio.enable;
        for (unsigned i=6;i>0;--i) FM1_RF_REG(wf_regs[i-1])=radio.wf[i-1];
        // Bit 14 belongs to the panel ADC.
        uint32_t adc=FM1_RF_REG(FM1_WL_A00)&(1u<<14);
        FM1_RF_REG(FM1_WL_A00)=(radio.analog&~(1u<<14))|adc;
    }
    if (radio.owned)
        FM1_CLK_CON1_BT=(FM1_CLK_CON1_BT&~(3u<<14))|(radio.clk&(3u<<14));
    fm1_ble_sync();
    radio.owned=0;
    bt_clear_stack(); // queues, timers, keys and reconnect state after DMA stops
}

static void bt_freeze(unsigned reason)
{
    bt_capture();
    history.crash=(BtCrash){
        .reason=reason,.owned=radio.owned,.stage=radio.diag.step,.group=radio.diag.group,
#if !COMPUTE_UNIFIED || COMPUTE_SCALE_TRACE
        .op=radio.diag.op,.address=radio.diag.address,.samples=radio.diag.samples,
#endif
        .starts=radio.run.adv_starts,.adv=radio.run.adv_events,.event_irq=radio.run.event_irq,
        .rx_irq=radio.run.rx_irq,.events=radio.run.conn_events,.guards=radio.run.guard_samples,
        .head=radio.run.head,.middle=radio.run.middle,.tail=radio.run.tail,.fault=radio.run.fault,
        .lut=radio.run.lut_source,.rows=radio.run.rows,.probes=radio.run.probes,.zero_end=radio.run.zero_end,
        .expected=radio.diag.expected,.observed=radio.diag.observed,
#if !COMPUTE_UNIFIED || COMPUTE_SCALE_TRACE
        .pll=radio.diag.pll_final,
        .base=radio.diag.base_final,.end=radio.diag.end_final,.written=radio.diag.end_written,
        .pll_target=radio.diag.pll_target,.base_target=radio.diag.base_target,.end_target=radio.diag.end_target,
        .t34=radio.diag.t34_final,
#endif
        .vm_base=radio.diag.vm_base,.vm_mask=radio.diag.vm_mask};
    trace.substep=fm1_ble_bc.gop;
    trace.last_stop=fm1_ble_bc.stop;
    history.trace=trace;
    history.boot=(BtRollback){0};
    fm1_ble_sync();
    history.crash.valid=BT_HISTORY;
}

void bt_radio_stop(void)
{
    fm1_ble_irqs_hold(1);
    int fault=radio.run.fault!=0;
    bt_release(0);
    if (fault) {
        history.boot.valid=2;
        history.boot.after_ownership=radio.owned;
        history.boot.after_head=dma_head; history.boot.after_middle=dma_middle; history.boot.after_tail=dma_tail;
    }
}

unsigned bt_radio_boot(int interrupted)
{
    security[0]=security[1]=(BtLinkDiagnostic){0};
    irq_timing=(BtIrqTiming){0};
    ble_hw_wl82_attach(); // boot only, install masked vectors before global IRQ enable
    if (interrupted) {
        if (interrupted==1 || history.crash.valid!=BT_HISTORY) {
            bt_freeze(BT_RESET); // SPL may already have reused DMA RAM.
            history.boot=(BtRollback){.valid=1,.ownership=radio.owned,.boot_head=dma_head,
                .boot_middle=dma_middle,.boot_tail=dma_tail};
            bt_rollback_started();
        }
        if (radio.owned<=RADIO_BASEBAND) {
            if (radio.owned>=RADIO_FRONTEND) {
                FM1_CLK_CON1_BT &= ~(3u<<14);
                fm1_ble_sync();
            }
            bt_release(1);
        } else radio.owned=0;
        history.boot.after_ownership=radio.owned;
        history.boot.after_head=dma_head;
        history.boot.after_middle=dma_middle;
        history.boot.after_tail=dma_tail;
        bt_radio_latch(BT_RESET);
    } else {
        radio.owned=0;
        if ((radio.fault&~255u)!=BT_FAULT_TAG || (radio.fault&255u)>BT_CAL_TIMER) {
            radio.diag=(BtDiagnostic){0};
            radio.run=(BtRunDiagnostic){0};
            trace=(BtTrace){0};
            radio.fault=0;
        }
    }
    fm1_ble_crumb_boot();
    return radio.fault&255u;
}

void bt_radio_drop(void)
{
    fm1_ble_irqs_hold(1);
    link.selected=link.retry=link.user_scan=0;
    link.attempted=link.established=link.timed_out=0;
    if (link.connected) {
        link.closing=1;
        link.ready=0;
        bt_stream_reset();
    }
    if (link.role==BT_CENTRAL) ble_central_cancel();
    else if (ble_connected()) ble_ll_disconnect(0x13);
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
}

void bt_radio_scan(void)
{
    bt_radio_drop();
    ble_scan_clear(&link.nearby);
    link.count=0;
    link.user_scan=1;
    fm1_ble_irqs_hold(1);
    ble_enable(1);
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
}

void bt_radio_end_scan(void) { link.user_scan=0; }

static void bt_connect(uint32_t now)
{
    fm1_ble_irqs_hold(1);
    if (link.retry && ble_central_state()==BLE_CS_IDLE &&
        ble_central_fail()==BLE_CF_KEY) link.peer.bonded=0;
    ble_enable(1);
    if (ble_central_connect(&link.peer)) {
        link.retry=1;
        link.timed_out=0;
    }
    link.retry_at=now+BT_RETRY_MS;
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
}

void bt_radio_connect(const BtDevice *device,unsigned reconnect)
{
    if (!device->valid || link.role!=BT_CENTRAL) return;
    int same=link.peer.addr_rand==device->random && ble_eq(link.peer.addr,device->addr,6);
    bt_radio_drop();
    if (!same) {
        ble_zero((uint8_t *)&link.peer,sizeof link.peer);
        ble_zero((uint8_t *)&link.keys,sizeof link.keys);
    }
    ble_cpy(link.peer.addr,device->addr,6);
    link.peer.addr_rand=device->random;
    link.selected=link.attempted=1;
    link.reconnect=reconnect!=0;
    bt_connect(bt_receipt_ms());
}

void bt_radio_auto(unsigned reconnect) { link.reconnect=reconnect!=0; }

void bt_radio_forget(void)
{
    bt_radio_drop();
    fm1_ble_irqs_hold(1);
    ble_zero((uint8_t *)&bhs_key,sizeof bhs_key);
    ble_zero((uint8_t *)&link.peer,sizeof link.peer);
    ble_zero((uint8_t *)&link.keys,sizeof link.keys);
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
}

int bt_radio_choice(unsigned index,BtDevice *device)
{
    if (index>=link.count) return 0;
    *device=(BtDevice){.addr={0}};
    const struct ble_found *found=&link.nearby.e[link.listed[index]];
    ble_cpy(device->addr,found->addr,6);
    device->random=found->addr_rand;
    device->valid=1;
    char address[13];
    const char *name=bt_radio_name(index,address);
    unsigned n=0;
    for (;n<sizeof device->name-1 && name[n];++n) device->name[n]=name[n];
    device->name[n]=0;
    return 1;
}

const char *bt_radio_local_name(void) { return bgap.s; }

static int bt_chocolate(const struct ble_ad *ad)
{
    static const char *const names[]={"FOOTCTRL","CHOCOLATE"};
    for (unsigned n=0;n<2;++n) {
        unsigned size=n ? 9 : 8;
        for (unsigned i=0;i+size<=ad->name_len;++i) {
            unsigned k=0;
            while (k<size && (ad->name[i+k]&~32u)==(unsigned)names[n][k]) ++k;
            if (k==size) return 1;
        }
    }
    return 0;
}

static void bt_scan_report(uint8_t *pdu,unsigned n,uint16_t rssi,uint32_t now)
{
    if (n<8 || n>39 || pdu[1]+2u!=n) return;
    ble_scan_add(&link.nearby,pdu,n,rssi,now);
    struct ble_ad ad;
    ble_ad_parse(pdu+8,n-8,&ad);
    if (!ad.midi && bt_chocolate(&ad)) {
        // Some Chocolate firmware omits the service UUID from advertising.
        // Optimist's ATT discovery still requires the actual MIDI service.
        for (unsigned i=0;i<BLE_SCAN_N;++i) {
            struct ble_found *d=&link.nearby.e[i];
            if (d->used && d->addr_rand==(pdu[0]>>6&1) && ble_eq(d->addr,pdu+2,6) && !d->midi) {
                d->midi=1;
                d->kind=BLE_KIND_MIDI;
                ++link.nearby.gen;
            }
        }
    }
}

// Build directory replies with both radio IRQs and ALNK enabled. Only mailbox
// snapshots and the final admission to the shared LL TX ring need exclusion.
static void ed_discover(unsigned len)
{
    uint8_t request[sizeof att_work.pdu], reply[BLE_ATT_MTU_MAX];
    uint32_t generation=ed.generation;
    uint16_t mtu=batt.mtu;
    ble_cpy(request,att_work.pdu,len);
    fm1_ble_irqs_hold(0);
    unsigned size=att_discovery(reply,mtu,request,len);
    fm1_ble_irqs_hold(1);
    if (!radio.run.fault && ed.generation==generation && att_work.len==len) {
        att_work.len=0;
        ed_response(reply,size);
    }
}

static void ed_poll(void)
{
    if (!att_work.len && !(att_work.credit && ed.subscribed && ed.sent<ed.reply_size)) return;
    fm1_ble_irqs_hold(1);
    if (!radio.run.fault && att_work.len && att_work.retry) {
        if (ble_ll_tx_room()>=att_work.len && ed_enqueue(att_work.pdu,att_work.len))
            att_work.len=att_work.retry=0;
    } else if (!radio.run.fault && att_work.len && att_work.auth_error) {
        if (ble_ll_tx_room()>=5 && ed_auth_error(att_work.pdu[0],ble_rd16(att_work.pdu+1)))
            att_work.len=0;
    } else if (!radio.run.fault && att_work.len) {
        unsigned op=att_work.pdu[0];
        if (ble_ll_tx_room()<5) bt_last_request()->flags|=BT_BUSY;
        else if (op==0x04 || op==0x06 || op==0x08 || op==0x10) ed_discover(att_work.len);
        else if (ble_ll_tx_room()<7) bt_last_request()->flags|=BT_BUSY;
        else { // Status, CCCD, write or error response. All fit in seven bytes.
            unsigned len=att_work.len;
            att_work.len=0;
            att_dispatch(att_work.pdu,len);
        }
    }
    if (!radio.run.fault && att_work.credit) {
        att_work.credit=0;
        ed_notify();
    }
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
}

void bt_radio_poll(uint32_t now)
{
    if (link.role!=BT_CENTRAL) { ed_poll(); return; }
    if (ble_ll_scanning() && !link.user_scan && !(link.selected && link.reconnect)) {
        fm1_ble_irqs_hold(1);
        ble_enable(0);
        if (!radio.run.fault) fm1_ble_irqs_hold(0);
        return;
    }
    if (ble_ll_scanning()) {
        uint8_t pdu[39];
        uint16_t rssi;
        for (unsigned i=0,n;i<4 && (n=ble_ll_scan_take(pdu,&rssi));++i)
            bt_scan_report(pdu,n,rssi,now);
        if (now-link.age_at>=1000) {
            ble_scan_age(&link.nearby,now);
            link.age_at=now;
        }
        link.count=ble_scan_list(&link.nearby,link.listed);
    }
    // Optimist leaves the initiator running until its caller cancels it.
    // Bound a manual attempt to a device that has stopped advertising.
    if (ble_central_state()==BLE_CS_CONNECTING && (int32_t)(now-link.retry_at)>=BT_INIT_TIMEOUT_MS-BT_RETRY_MS) {
        fm1_ble_irqs_hold(1);
        if (ble_central_state()==BLE_CS_CONNECTING && ble_ll_initiating()) {
            ble_central_cancel();
            link.timed_out=1;
            link.retry_at=now+BT_RETRY_MS;
        }
        if (!radio.run.fault) fm1_ble_irqs_hold(0);
    }
    unsigned repair=ble_central_fail();
    if (link.selected && (link.reconnect || repair==BLE_CF_NEED_MITM || repair==BLE_CF_KEY) &&
        ble_central_state()==BLE_CS_IDLE && (int32_t)(now-link.retry_at)>=0) {
        unsigned fail=ble_central_fail();
        if (fail==BLE_CF_NO_MIDI || fail==BLE_CF_AUTH) {
            link.selected=0;
        } else {
            if (fail==BLE_CF_NEED_MITM) {
                link.peer.sec|=BLE_PEER_MITM;
                link.peer.bonded=0;
            }
            if (link.keys.has&BLE_KEYS_ID) {
                for (unsigned i=0;i<link.count;++i) {
                    const struct ble_found *d=&link.nearby.e[link.listed[i]];
                    if (d->addr_rand && ble_rpa_resolve(link.keys.irk,d->addr)) {
                        ble_cpy(link.peer.addr,d->addr,6);
                        link.peer.addr_rand=1;
                        break;
                    }
                }
            }
            bt_connect(now);
        }
    }
}

const char *bt_radio_failure(void)
{
    if (!link.attempted || link.closing || ble_central_state()!=BLE_CS_IDLE) return "";
    if (link.timed_out) return "Device did not respond";
    switch (ble_central_fail()) {
    case BLE_CF_NO_MIDI: return "No MIDI service";
    case BLE_CF_PAIRING: return "Pairing failed";
    case BLE_CF_AUTH: return "Authentication failed";
    case BLE_CF_GATT: return "MIDI setup failed";
    case BLE_CF_NEED_MITM: return "Passkey required";
    case BLE_CF_KEY: return "Pairing key rejected";
    case BLE_CF_NEED_PAIR: return "Pairing required";
    case BLE_CF_LOST: return link.established ? "" : "Link lost during setup";
    default: return link.retry ? "" : "Connection could not start";
    }
}

enum BtConnection bt_radio_state(void)
{
    if (link.closing) return BT_DISCONNECTING;
    if (link.ready || (link.role==BT_PERIPHERAL && ed.subscribed)) return BT_CONNECTED;
    if (link.role==BT_PERIPHERAL) {
        if (link.connected) return BT_CONNECTING;
        return drv.state==HW_ADV ? BT_ADVERTISING : BT_DISCONNECTED;
    }
    unsigned state=ble_central_state();
    if (state==BLE_CS_SETUP && ble_central_pairing()) return BT_PAIRING;
    if (state!=BLE_CS_IDLE || link.connected) return BT_CONNECTING;
    unsigned fail=ble_central_fail();
    if (link.selected && (link.reconnect || fail==BLE_CF_NEED_MITM || fail==BLE_CF_KEY)) return BT_CONNECTING;
    if (link.user_scan && ble_ll_scanning()) return BT_SCANNING;
    return *bt_radio_failure() ? BT_FAILED : BT_DISCONNECTED;
}

unsigned bt_radio_count(void) { return link.count; }

const char *bt_radio_name(unsigned index,char address[13])
{
    if (index>=link.count) return "";
    const struct ble_found *device=&link.nearby.e[link.listed[index]];
    if (device->name[0]) return device->name;
    static const char hex[]="0123456789ABCDEF";
    for (unsigned i=0;i<6;++i) {
        uint8_t byte=device->addr[5-i];
        address[2*i]=hex[byte>>4];
        address[2*i+1]=hex[byte&15];
    }
    address[12]=0;
    return address;
}

int bt_editor_access(void)
{
    return !ed.subscribed || link.closing ? 0 : ed.decision==1 ? 2 : 1;
}

int bt_editor_owns(uint32_t generation)
{
    return generation==ed.generation && bt_editor_access()==2 && ble_ll_encrypted();
}

uint32_t bt_editor_prompt(void)
{
    return ed.requested && !ed.decision && bt_editor_access() ? ed.generation : 0;
}

// After prepare, before activation. Never persist editor permission.
void __attribute__((section(".xip_cold"))) bt_editor_restore(const BtEditorKey *key)
{
    ble_host_set_key(key->rand,key->ediv,key->ltk);
    // Allow is only offered on a subscribed connection. Windows can
    // retain that registration. Apply it only in editor_encrypted().
    bonded_editor_ccc=1;
}

int __attribute__((section(".xip_cold"))) bt_editor_decide(uint32_t generation,int allow,BtEditorKey *save)
{
    int captured=0;
    fm1_ble_irqs_hold(1);
    if (generation && generation==bt_editor_prompt() && ble_ll_encrypted() && !radio.run.fault) {
        ed.decision=allow ? 1 : 2;
        if (ed.bonded) trusted_editor=allow;
        if (allow && ed.bonded && bhs_key.valid) {
            ble_cpy(save->rand,bhs_key.rand,8);
            ble_cpy(save->ltk,bhs_key.ltk,16);
            save->ediv=bhs_key.ediv;
            captured=1;
        }
    }
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
    return captured;
}

int bt_editor_trusted(void) { return trusted_editor || ed.decision==1; }
void bt_editor_revoke(void)
{
    fm1_ble_irqs_hold(1);
    trusted_editor=0;
    if (ed.requested || ed.decision==1) ed.decision=2;
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
}

unsigned bt_editor_value_size(void) { return ble_att_mtu()-3; }

unsigned bt_editor_take(uint8_t *request,uint32_t *generation,int *authorized)
{
    if (!ed.pending) return 0;
    unsigned n=0;
    fm1_ble_irqs_hold(1);
    if (ed.pending && ed.subscribed && !link.closing && ble_ll_encrypted()) {
        ed.pending=0;
        if (bt_receipt_ms()-ed.touched<=3000) {
            ed.running=1;
            *generation=ed.generation;
            *authorized=ed.decision==1;
            if (ed.total==1 && ed.request[0]==0) ed.requested=1;
            n=ed.total;
            ble_cpy(request,ed.request,n);
        }
        ed.received=0;
    }
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
    return n;
}

void bt_editor_finish(uint32_t generation,const uint8_t *reply,unsigned n)
{
    fm1_ble_irqs_hold(1);
    if (ed.running && generation==ed.generation && n && n<=sizeof ed.reply) {
        ble_cpy(ed.reply,reply,n);
        ed.completed=ed.current;
        ed.reply_size=n;
        ed.sent=ed.running=0;
        ed_notify(); // Make the first fragment available for the next radio event.
    }
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
}

int bt_editor_event(uint32_t generation,const uint8_t *body,unsigned n)
{
    int sent=0;
    fm1_ble_irqs_hold(1);
    if (generation==ed.generation && ed.subscribed && ed.decision==1 &&
        !link.closing && ble_ll_encrypted() && !ed.pending && !ed.running &&
        ed.sent>=ed.reply_size && n+9u<=batt.mtu &&
        ble_ll_tx_room()>=9u+n+BLE_ATT_RESERVE) {
        batt.buf[0]=0x1b;
        ble_wr16(batt.buf+1,H_EDITOR_IO);
        ble_zero(batt.buf+3,5); // Serial and offset zero identify an unsolicited event.
        batt.buf[8]=n;
        ble_cpy(batt.buf+9,body,n);
        sent=ble_ll_send(L2CAP_CID_ATT,batt.buf,9+n);
    }
    if (!radio.run.fault) fm1_ble_irqs_hold(0);
    return sent;
}

int bt_radio_ready(void) { return link.ready; }
unsigned bt_radio_epoch(void) { return link.epoch; }
uint32_t bt_radio_passkey(void) { return ble_central_passkey(); }
