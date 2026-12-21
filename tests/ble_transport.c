// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include <string.h>
#include "fm1_ble.h"

static uint32_t registers[16];
#define FM1_BLE_T34 registers[15]
#define FM1_CLK_CON1_BT registers[0]
#define FM1_WL_BTEN registers[1]
#define FM1_BLE_IEN registers[2]
#define FM1_BLE_G2EN registers[3]
#define FM1_BLE_IACK registers[4]
#define FM1_BLE_CON registers[5]
#define FM1_BT_BLE_EN registers[6]
#define FM1_BT_BB_BASE registers[7]
#define FM1_BT_BB_END registers[8]
#define FM1_BT_PLL_TBL registers[9]
#define FM1_BT_C40 registers[10]
#define FM1_BT_C78 registers[11]
#define FM1_BT_C7C registers[12]
#define FM1_BT_BRCON registers[13]
#define FM1_BT_AGC0 registers[14]
static uint32_t fm1_ble_pll_tbl[81 * 3];
static struct { unsigned bbp_timeouts, spi_timeouts, bad_op, scan_steps, scan_found, scan_band, scan_result; } fm1_ble_rf_stat;

#define FM1_WL_A00 0x11900u
static uint32_t rf_mmio[0xc100];
#define FM1_RF_REG(address) rf_mmio[((address)-0x10000u)/4]
static unsigned test_irq_held, test_starts, test_fault;
static struct { uint32_t now, op, addr, stop, gop; } test_crumb;
#define fm1_ble_bc test_crumb
#define fm1_ble_crumb_boot() ((void)memset(&test_crumb,0,sizeof test_crumb))
#define fm1_ble_step(s) ((void)(test_crumb.now=0xb1000000u|(s)<<16|(test_crumb.now&255)))
#define FM1_BLE_STEP_STACK_INIT 2
#define FM1_BLE_STEP_ENABLE 6
#define FM1_BLE_STEP_RUNNING 12
#define fm1_ble_irqs_hold(hold) ((void)(test_irq_held=(hold)))
static void test_rf(void);
static void test_bb(uint32_t base,uint32_t size);
#define fm1_ble_rf_init(a,b,c,d) test_rf()
#define fm1_ble_bb_init(base,size) test_bb(base,size)

#define FM1_WL_VCO_FINE FM1_RF_REG(0x1193cu)
#define FM1_WL_VCO_BAND FM1_RF_REG(0x11938u)
#define FM1_WL_VCO_EN FM1_RF_REG(0x11934u)
#define FM1_WL_CAL_START FM1_RF_REG(0x11968u)
#define FM1_WL_CAL_STROBE FM1_RF_REG(0x11978u)
static unsigned test_comparator, test_zero_end;
static uint32_t test_vco_result(void)
{
    int bank=(FM1_WL_VCO_BAND>>19)&127, divider=(FM1_WL_VCO_FINE>>5)&255;
    unsigned flags=divider>=73+2*(58-bank) ? 2 : 1;
    return (test_comparator ? test_comparator : flags)<<17;
}
#define BT_VCO_RESULT() test_vco_result()
#include "../firmware/ble/radio.c"

volatile uint32_t cpu_audio_ticks,cpu_timer_ticks;
static uint32_t receipt;
#define usb_ms receipt
#define clock_frame (receipt*48u)
#define BT_COOKIE_SYNC() ((void)0)
#include "../sdk/llfx/midi.h"
enum { KEY_PUSH=16, KEY_HOME=2, SETTINGS_HUB=9,SETTING_PICK=12,BT_VIEW=16, SMALL, MEDIUM, NAME, WHT, BLK, UI_DIM, YEL, FLAT };
static unsigned page,panel_dirty,midi_now,test_paused,test_pause_failure,test_pauses,test_resumes,test_saves;
static int store_pause_audio(void) { assert(!test_paused); if (test_pause_failure) return -2; test_paused=1; ++test_pauses; return 5; }
static int store_resume_audio(int m) { assert(m==5 && test_paused); if (radio.owned==RADIO_FRONTEND) { assert(test_irq_held && drv.state==HW_OFF && !radio.run.adv_starts); } test_paused=0; ++test_resumes; return 1; }
static unsigned wrapped(unsigned i,int step,unsigned n) { return (i+step+n)%n; }
static void midi_register(unsigned src,int (*send)(const uint8_t *,unsigned)) { (void)src; (void)send; }
static void midi_disconnect(unsigned src) { (void)src; }
static void midi_ingest(LlfxMidiEvent *event,unsigned ms,unsigned now) { (void)event; (void)ms; (void)now; }
static unsigned midi_message_size(unsigned status) { (void)status; return 3; }
static unsigned test_worker=1,test_refuse,test_wake_failure;
#define BT_PHASE(value) ((void)0)
int bt_cpu_available(void) { return 1; }
void bt_cpu_checkpoint(void) {}
void bt_cpu_fault_snapshot(void) {}
static void bt_cpu_begin(void) { test_worker=1; }
static int bt_cpu_handshake(void) {
    assert(test_paused);
    if (test_refuse) return 0;
    test_worker^=1;
    return !(test_worker && test_wake_failure);
}
#include "../firmware/core/ble_service.h"
static unsigned mode_choice;
static void bt_mode_open(unsigned index) { mode_choice=index; page=SETTING_PICK; }
static int bt_settings_save_paused(void) {
    assert(test_paused && !radio.owned && !test_worker && bt.settings.enabled);
    ++test_saves;
    bt.saved=bt.settings;
    return 0;
}
static int bt_settings_save(void) { ++test_saves; bt.saved=bt.settings; return 0; }
#include "../firmware/hardware/ettore/fonts.h"
static char test_lcd[6][40], test_cells[6][2][40];
static void line(unsigned row,const char *s,unsigned font,unsigned fg,unsigned bg) {
    (void)font; (void)fg; (void)bg;
    unsigned width=0;
    for (const unsigned char *ch=(const unsigned char *)s;*ch;++ch)
        width+=FT_SM.adv[*ch>=32 && *ch<127 ? *ch-32 : 0];
    assert(width<=228); // The LCD renderer falls back to SMALL with 6 px padding on each side.
    assert(row<6 && strlen(s)<sizeof test_lcd[0]);
    strcpy(test_lcd[row],s);
}
static void cell(unsigned row,unsigned col,unsigned width,const char *s,unsigned font,unsigned fg,unsigned bg,unsigned shape)
{
    (void)width; (void)shape;
    assert(col<2);
    line(row,s,font,fg,bg);
    strcpy(test_cells[row][col],s);
}
static char *number(char *out,unsigned n) { return out+sprintf(out,"%u",n); }
#include "../firmware/hardware/ble_view.h"

static void expect_tx(uint32_t packet,unsigned time)
{
    uint32_t next,ms;
    assert(ble_app_midi_peek(&next,&ms));
    assert(next==packet && ms==time);
    ble_app_midi_pop();
}

static void test_rf(void)
{
    assert(test_irq_held && !(FM1_CLK_CON1_BT&(3u<<14)));
    ++test_starts;
    FM1_WL_BTEN=0xc0081;
    FM1_RF_REG(wf_regs[0])=0x14f;
    FM1_RF_REG(0x30f00u)=0x467;
    FM1_RF_REG(0x30f04u)=0x37;
    fm1_ble_rf_stat.bbp_timeouts=test_fault==BT_BBP;
    fm1_ble_rf_stat.spi_timeouts=test_fault==BT_SPI;
    fm1_ble_rf_stat.bad_op=test_fault==BT_PROGRAM;
    bt_vco_probe(0,31,0x20081);
    test_crumb.now|=4;
    FM1_BT_PLL_TBL=test_fault==BT_PLL ? 0 : (uint32_t)(uintptr_t)fm1_ble_pll_tbl;
}

static void test_bb(uint32_t base,uint32_t size)
{
    FM1_BLE_CON=test_fault!=BT_ENGINE;
    FM1_BT_BLE_EN=1;
    FM1_BLE_T34=FM1_BLE_T34_VALUE;
    FM1_BT_BB_BASE=base+(test_fault==BT_BASE ? 4 : 0);
    FM1_BT_BB_END=0;
    bt_end_written();
    if (!test_zero_end) FM1_BT_BB_END=base+size+(test_fault==BT_END ? 4 : 0);
}

static uint8_t vm_sector[4096];
static int vm_io;
static int read_vm(uint32_t off,void *out,uint32_t n)
{
    if (vm_io) return -1;
    if ((off&~4095u)==0xa5000u) memcpy(out,vm_sector+(off&4095),n);
    else memset(out,255,n);
    return 0;
}

static int ota_fread(uint32_t off,void *out,uint32_t n)
{
    assert(test_paused && !test_worker);
    return read_vm(off,out,n);
}

static void make_vm(void)
{
    memset(vm_sector,255,sizeof vm_sector);
    memcpy(vm_sector,"\x55\xaa\xaa\x55",4);
    unsigned at=4;
    for (unsigned i=0;i<4;++i) {
        unsigned n=vm_lens[i];
        vm_sector[at+1]=vm_ids[i];
        vm_sector[at+2]=n<<4;
        vm_sector[at+3]=n>>4;
        memset(vm_sector+at+4,0,n);
        vm_sector[at]=0; // zero payload, valid record CRC and VM187 inner CRC
        at+=4+n;
    }
}

static void startup_tests(void)
{
    assert(bt_radio_boot(0)==0 && test_irq_held);
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_NO_TRIMS && !test_starts);
    vm_io=1;
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_VM_IO && !test_starts);
    vm_io=0;
    make_vm();
    FM1_CLK_CON1_BT=0xc013;
    FM1_WL_BTEN=0x20;
    FM1_RF_REG(wf_regs[0])=0x40;
    const unsigned faults[]={BT_BBP,BT_SPI,BT_PROGRAM,BT_PLL,BT_BASE,BT_END,BT_ENGINE};
    for (unsigned i=0;i<sizeof faults/sizeof *faults;++i) {
        test_fault=faults[i];
        assert(bt_radio_start(BT_PERIPHERAL,read_vm)==(int)test_fault);
        assert(test_irq_held && !FM1_BLE_CON && !FM1_BLE_IEN && !FM1_BLE_G2EN);
        assert(!FM1_BT_BB_BASE && !FM1_BT_BB_END && !FM1_RF_REG(0x30f00u));
        assert(FM1_CLK_CON1_BT==0xc013 && FM1_WL_BTEN==0x20 && FM1_RF_REG(wf_regs[0])==0x40);
        assert(!link.role && !link.ready && !link.reconnect && !rfs);
        BtDiagnostic d;
        bt_radio_diagnostic(&d);
        if (test_fault==BT_END)
            assert(d.samples==3 && !d.end_written && d.end_final==d.end_target+4 && d.end_target==d.base_target+sizeof bb &&
                   d.pll_final==d.pll_target && d.base_final==d.base_target &&
                   d.guard_head==BT_DMA_GUARD && d.guard_tail==~BT_DMA_GUARD && d.t34_final==0x0901);
        assert(d.vco_steps==1 && d.bands[0]==31 && d.probes[0]==0x20081 && !d.vco_found);
        assert(d.vm_base==0xa5000 && d.vm_mask==15 && d.group==4 && d.step);
    }
    test_fault=0;
    test_zero_end=1;
#if BT_EXPERIMENT_ZERO_END
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_OK && radio.run.zero_end && radio.run.adv_starts==1);
    ble_wl82_event_irq();
    assert(radio.run.adv_events==1 && radio.run.event_irq==1);
    receipt+=20;
    assert(!bt_radio_health());
    receipt+=1200;
    assert(bt_radio_health()==BT_STALLED && test_irq_held && !FM1_BLE_CON);
    bt_radio_stop();
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_OK);
    CB->txptr[1]+=4;
    receipt+=20;
    assert(bt_radio_health()==BT_DMA_LAYOUT && test_irq_held && !FM1_BLE_CON);
    bt_radio_stop();
    for (unsigned index=0;index<4;++index) {
        assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_OK);
        if (index==0) ++CB->rxptr[0];
        if (index==1) ++bb.inst[2];
        if (index==2) ++CB->rxmaxbuf;
        if (index==3) dma_middle=0;
        assert(!bt_before_arm() && radio.run.fault==BT_DMA_LAYOUT && !FM1_BT_BLE_EN);
        if (index==3) assert(!radio.run.middle);
        bt_radio_stop();
    }
#else
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_END && !radio.run.adv_starts);
#endif
    test_zero_end=0;
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_OK);
    for (unsigned i=0;i<65 && !radio.run.fault;++i) ble_wl82_rx_irq();
    assert(radio.run.fault==BT_STALLED && test_irq_held && !FM1_BLE_CON);
    bt_radio_stop();
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_OK && !test_irq_held);
    fm1_ble_step(FM1_BLE_STEP_RF_INIT);
    uint32_t samples=radio.run.guard_samples;
    dma_head=0xdeadbeef; // Simulate SPL reusing the low DMA arena.
    assert(bt_radio_boot(1)==BT_RESET && test_irq_held && !link.role);
    assert(history.crash.guards==samples && history.crash.head==BT_DMA_GUARD);
    assert(history.boot.boot_head==0xdeadbeef && !history.boot.after_head);
    assert(history.boot.valid && !history.boot.after_ownership && radio.run.head==BT_DMA_GUARD);
    assert(bt_radio_boot(2)==BT_RESET && history.crash.head==BT_DMA_GUARD && history.boot.boot_head==0xdeadbeef);
    assert(bt_radio_boot(0)==BT_RESET && radio.diag.step==FM1_BLE_STEP_RF_INIT);
    assert(bt_radio_start(BT_CENTRAL,read_vm)==BT_OK && !test_irq_held);
    bt_radio_stop();
    assert(bt_radio_boot(0)==BT_OK);
}

static void calibration_tests(void)
{
    fk.tick_per_read=FM1_TICKS_PER_US;
    radio.run=(BtRunDiagnostic){0};
    bt_calibrate();
    assert(radio.run.calibration==BT_CAL_VALID && radio.run.rows==47 && radio.run.coarse_bank==63);
    unsigned original=(121u<<21)|0x1ffffu, patched=bt_lut_word(0,13,original);
    assert(((patched>>9)&127)==radio.run.bank && !((original^patched)&~(127u<<9)));
    assert(bt_lut_word(128,13,original)==original && bt_lut_word(0,12,original)==original);
    for (unsigned i=1;i<128;i++) bt_lut_word(i,13,original);
    assert(bt_vco_bank(0)==63 && bt_vco_bank(255)==16);
    assert(radio.run.lut_words==128 && bt_cal_finish());
    assert(((FM1_WL_VCO_BAND>>19)&127)==radio.run.bank);
    radio.run=(BtRunDiagnostic){0};
    test_comparator=1;
    bt_calibrate();
    assert(radio.run.calibration==BT_CAL_FLAT && radio.run.probes==24 && bt_lut_word(0,13,original)==original);
    test_comparator=3;
    radio.run=(BtRunDiagnostic){0};
    bt_calibrate();
    assert(radio.run.calibration==BT_CAL_INVALID);
    radio.run.probes=512;
    assert(bt_vco_measure(58,121)<0 && radio.run.calibration==BT_CAL_LIMIT);
    radio.run=(BtRunDiagnostic){0};
    fk.tick_per_read=0;
    test_comparator=0;
    bt_calibrate();
    assert(radio.run.calibration==BT_CAL_CLOCK);
    fk.tick_per_read=1;
}

// Feed the same RX buffers and interrupt bodies used on the pedal. The two
// advertising interrupts bracket the arrival of a content-only CONNECT_IND.
static void connect_peer(void)
{
    static const uint8_t peer[]={1,2,3,4,5,0x46};
    static const uint8_t params[]={0xdb,0xac,0x9a,0xaf,0xa4,0xef,0x2d,3,
        22,0,24,0,0,0,72,0,255,255,255,255,31,45};
    unsigned b=CB->rxtog&1;
    uint8_t *p=bb.rx[b].buf+HW_SWHDR;
    memcpy(p,peer,6);
    memcpy(p+6,drv.adv.adv+2,6);
    ble_wl82_rx_irq();
    assert(drv.state==HW_ADV);
    memcpy(p+12,params,sizeof params);
    CB->rxahdr[b]=0x2285;
    CB->rxdhdr[b]=0x2200;
    CB->rxstat[b]=0x9401;
    CB->rxtog^=1;
    fk.col3=0;
    ble_wl82_event_irq();
    assert(drv.state==HW_CONN && link.connected && bt_before_arm());
}

static void peer_packet(unsigned llid,const uint8_t *data,unsigned len)
{
    unsigned b=drv.rx_next;
    memcpy(bb.rx[b].buf+HW_SWHDR,data,len);
    CB->rxdhdr[b]=(len<<8)|(drv.rx_sn<<3)|llid;
    CB->rxstat[b]=1;
    CB->rxbufcntl[b]|=1;
    ble_wl82_rx_irq();
    ++fk.col3;
    ble_wl82_event_irq();
    assert(!radio.run.fault);
}

static void staged_start_tests(void)
{
    assert(bt_radio_prepare(BT_PERIPHERAL,read_vm)==BT_OK);
    assert(radio.owned==RADIO_FRONTEND && test_irq_held);
    assert(!radio.run.adv_starts && drv.state==HW_OFF);
#if BT_EXPERIMENT_WIFI_DMA_OFF
    assert(!FM1_RF_REG(0x30f00u) && !FM1_RF_REG(0x30f04u));
#else
    assert(FM1_RF_REG(0x30f00u)==0x467 && FM1_RF_REG(0x30f04u)==0x37);
#endif
    bt_radio_stop();
    assert(!radio.owned && test_irq_held);
    assert(bt_radio_prepare(BT_PERIPHERAL,read_vm)==BT_OK);
    assert(bt_radio_activate()==BT_OK);
    assert(radio.owned==RADIO_BASEBAND && radio.run.adv_starts==1);
    assert(!test_irq_held && drv.state==HW_ADV);
#if BT_EXPERIMENT_WIFI_DMA_OFF
    assert(!FM1_RF_REG(0x30f00u) && !FM1_RF_REG(0x30f04u));
#endif
    bt_radio_stop();
}

static void runtime_tests(void)
{
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_OK);
    for (unsigned round=0;round<2;++round) {
        connect_peer();
        // L2CAP CID 4, subscribe to notifications, then write PC and CC.
        const uint8_t ccc[]={5,0,4,0,0x12,H_MIDI_CCC,0,1,0};
        const uint8_t midi[]={11,0,4,0,0x52,H_MIDI_IO,0,0x80,0x80,0xc0,7,0x81,0xb0,11,100};
        const uint8_t terminate[]={LL_TERMINATE_IND,0x13};
        peer_packet(2,ccc,sizeof ccc);
        assert(bt_radio_ready());
        peer_packet(2,midi,sizeof midi);
        uint32_t packet,ms,frame;
        assert(bt_radio_receive(&packet,&ms,&frame) && packet==0x0007c00c);
        assert(bt_radio_receive(&packet,&ms,&frame) && packet==0x640bb00b);
        assert(trace.conn_irq && radio.run.conn_events);
        peer_packet(3,terminate,sizeof terminate);
        assert(!link.connected && drv.state==HW_ADV && !bt_radio_ready());
    }
    assert(radio.run.adv_starts==3 && bt_radio_memory_ok());
    bt_radio_stop();
}

static void crypto_timing_tests(void)
{
    // FIPS-197 C.1 and a second key exercise cache rotation.
    uint8_t key[16],plain[16],out[16],ref[16];
    const uint8_t expected[16]={0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
    for (unsigned i=0;i<16;++i) {key[i]=i;plain[i]=17*i;}
    ccm_aes(key,plain,out);
    assert(!memcmp(expected,out,16));
    key[2]^=127;
    ble_aes128(key,plain,ref);
    ccm_aes(key,plain,out);
    assert(!memcmp(ref,out,16));
    key[2]^=127;
    ccm_aes(key,plain,out);
    assert(!memcmp(expected,out,16));
    irq_timing=(BtIrqTiming){0};
    unsigned step=fk.tick_per_read;
    fk.tick_per_read=0;
    fk.ticks=UINT32_MAX-100;
    BtIrqStamp begin=bt_irq_stamp();
    cpu_audio_ticks+=24000; cpu_timer_ticks+=1000; fk.ticks+=35018;
    assert(bt_irq_elapsed(begin)==35018 && irq_timing.own_max==10018);
    assert(irq_timing.audio==24000 && irq_timing.timer==1000);
    begin=bt_irq_stamp();
    fk.ticks+=12000;
    bt_irq_elapsed(begin);
    assert(irq_timing.wall==35018 && irq_timing.own_max==12000);
    fk.tick_per_read=step;
}

static void editor_transport_tests(void)
{
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_OK);
    connect_peer();
    uint8_t ccc[]={1,0}, first[20]={1,0,0,0,0,18}, last[10]={1,0,0,0,14,18};
    assert(att_group_end(H_MIDI)==H_MIDI_CCC && att_group_end(H_EDITOR)==H_EDITOR_CCC);
    assert(att_type_is(H_EDITOR_IO,V_EDITOR_D+3,16) && !att_type_is(H_MIDI_IO,V_EDITOR_D+3,16));
    const uint8_t subscribe[]={0x12,H_EDITOR_CCC,0,1,0};
    const uint8_t discover[]={0x10,1,0,0xff,0xff,0,0x28};
    ble_att_rx(discover,sizeof discover);
    assert(att_work.len==sizeof discover);
    unsigned wr=bll.wr,rd=bll.rd;
    bll.wr=rd+BLE_LL_TX_RING-4;
    ed_poll();
    assert(att_work.len==sizeof discover);
    bll.wr=wr;
    ed_poll();
    assert(!att_work.len && bll.ring[(wr+4)&LL_RING_MASK]==0x11);
    _Static_assert(BLE_SMP_LEGACY && BLE_LL_ENC && !BLE_SMP_SEC_REQ, "central initiates security");
    const uint8_t read[]={0x0a,H_EDITOR_IO,0};
    const uint8_t error[]={5,0,L2CAP_CID_ATT,0,1,0x0a,H_EDITOR_IO,0,ATT_ERR_AUTHEN};
    // RX servicing can load the authentication challenge before the next poll.
    bll.rd=wr=bll.wr;
    const uint8_t input[]={3,0,L2CAP_CID_ATT,0,0x0a,H_EDITOR_IO,0};
    unsigned tx=CB->txtog&1;
    peer_packet(2,input,sizeof input);
    assert(!att_work.len && bll.wr==wr+sizeof error && bll.rd==bll.wr);
    assert(drv.tx_rec[tx] && !memcmp(bb.tx[tx].buf+HW_SWHDR,error,sizeof error));
    // Full TX ring. Keep the receipt-time rejection through encryption, then
    // release exactly one error frame (less than MTU) across the ring boundary.
    bll.rd=0;
    bll.wr=BLE_LL_TX_RING-4;
    ble_att_rx(read,sizeof read);
    bll.enc_tx=1;
    ed_poll();
    assert(att_work.len==sizeof read && att_work.auth_error);
    bll.rd=5;
    ed_poll();
    assert(!att_work.len && bll.wr==BLE_LL_TX_RING+5);
    for (unsigned i=0;i<sizeof error;i++)
        assert(bll.ring[(BLE_LL_TX_RING-4+i)&LL_RING_MASK]==error[i]);
    bll.rd=bll.wr;
    bll.enc_tx=0;
    ble_att_rx(subscribe,sizeof subscribe);
    bll.enc_tx=1;
    ed_poll();
    assert(!ed.subscribed && batt.buf[4]==ATT_ERR_AUTHEN); // checked at receipt
    bll.enc_tx=0;
    assert(att_write(H_EDITOR_CCC,ccc,2)==ATT_ERR_AUTHEN);
    const uint8_t pair[]={SMP_PAIR_REQ,3,0,SMP_AUTH_BOND,16,0,SMP_KD_ENC};
    uint8_t random[]={SMP_RANDOM,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
    uint8_t confirm[17]={SMP_CONFIRM}, zero[8]={0}, stk[16];
    ble_smp_rx(pair,sizeof pair);
    smp_c1(random+1,confirm+1);
    ble_smp_rx(confirm,sizeof confirm);
    ble_smp_rx(random,sizeof random);
    assert(ble_host_ltk(zero,0,stk) && !bt_editor_access());
    uint8_t enc[23]={LL_ENC_REQ}, start[]={LL_START_ENC_RSP};
    ll_rx_ctrl(enc,sizeof enc);
    assert(bll.rproc==P_ENC && !bll.enc_tx);
    bll.last_evt=5;
    unsigned controls=bll.ctrl_n;
    ll_start_procs(ble_hw_time_us());
    assert(bll.lproc==P_NONE && bll.ctrl_n==controls);
    ll_rx_ctrl(start,sizeof start);
    assert(bll.enc_tx && bll.rproc==P_NONE);
    ll_start_procs(ble_hw_time_us());
    assert(bll.lproc==P_LEN);
    assert(security[0].pairing && security[0].encrypted && security[0].new_bond && bhs_key.valid);
    assert(att_write(H_EDITOR_CCC,ccc,2)==0 && bt_editor_access()==1 && !bt_radio_ready());
    assert(att_write(H_EDITOR_IO,last,sizeof last)==ATT_ERR_OFFSET);
    assert(att_write(H_EDITOR_IO,first,sizeof first)==0);
    receipt+=3001;
    assert(att_write(H_EDITOR_IO,last,sizeof last)==ATT_ERR_OFFSET);
    assert(att_write(H_EDITOR_IO,first,sizeof first)==0);
    assert(att_write(H_EDITOR_IO,last,sizeof last)==0);
    uint8_t req[BT_EDITOR_REQUEST], reply[BT_EDITOR_REPLY]={0};
    uint32_t generation;
    int authorized;
    assert(bt_editor_take(req,&generation,&authorized)==18 && !authorized);
    assert(att_write(H_EDITOR_IO,last,sizeof last)==0 && !ed.pending);
    bt_editor_finish(generation,reply,sizeof reply);
    for (unsigned i=0;i<10;++i) {
        if (i) {
            unsigned before=ed.sent;
            ed_event_credit();
            assert(ed.sent==before);
            ed_poll();
        }
        assert(ed.sent==14*(i+1) && batt.buf[7]==14*i && batt.buf[8]==140);
    }
    assert(att_write(H_EDITOR_IO,last,sizeof last)==0 && !ed.sent && !ed.pending);
    uint8_t identify[]={3,0,0,0,0,1,0};
    assert(!bt_editor_prompt() && !att_write(H_EDITOR_IO,identify,sizeof identify));
    assert(bt_editor_take(req,&generation,&authorized)==1 && !authorized && bt_editor_prompt());
    bt_editor_finish(generation,reply,1);
    const uint8_t rand[8]={7}, key[16]={8};
    ble_host_set_key(rand,42,key);
    ble_app_bond(rand,42,key);
    unsigned previous_mode=bt.mode, previous_page=page;
    bt.mode=BT_PERIPHERAL;
    assert(editor_prompt_buttons(0,0) && bt.prompt && bt.allow);
    assert(editor_prompt_turn() && !bt.allow);
    assert(editor_prompt_turn() && bt.allow);
    assert(editor_prompt_buttons(0,KEY_PUSH) && !bt.prompt && page==previous_page);
    bt.mode=previous_mode;
    assert(bt_editor_access()==2);
    ccc[0]=0;
    assert(!att_write(H_EDITOR_CCC,ccc,2));
    ccc[0]=1;
    assert(!att_write(H_EDITOR_CCC,ccc,2) && bt_editor_access()==2 && !bt_editor_prompt());
    assert(att_write(H_EDITOR_IO,first,sizeof first));
    first[0]=last[0]=4;
    assert(!att_write(H_EDITOR_IO,first,sizeof first) && !att_write(H_EDITOR_IO,last,sizeof last));
    assert(bt_editor_take(req,&generation,&authorized)==18 && authorized);
    assert(!link.rx_write && !link.tx_write);
    ll_close(0x13);
    connect_peer();
    assert(security[1].reason==0x13 && security[1].deferred && security[1].admitted==3);
    bt_editor_finish(generation,reply,sizeof reply);
    assert(!ed.reply_size && !bt_editor_access());
    uint8_t actual[16];
    assert(!ble_host_ltk(rand,43,actual) && !ed.decision);
    assert(ble_host_ltk(rand,42,actual) && !memcmp(actual,key,16));
    assert(!ed.subscribed && !ed.decision && !bt_editor_access());
    bll.enc_tx=1;
    ble_host_encrypted();
    assert(security[0].reused && security[0].restored);
    assert(ed.subscribed && batt.ccc_editor && bt_editor_access()==2);
    bt_editor_revoke();
    assert(ed.decision==2 && !bt_editor_trusted());
    ble_att_reset();
    assert(ble_host_ltk(rand,42,actual) && !ed.decision);
    bt_radio_stop();
    assert(bt_radio_start(BT_PERIPHERAL,read_vm)==BT_OK);
    connect_peer();
    assert(!ble_host_ltk(rand,42,actual) && security[0].missing && !bt_editor_access());
    assert(!ed.decision && !ed.subscribed && !bt_editor_trusted());
    bt_radio_stop();
    puts("PASS encrypted editor subscription, MTU 23, timeout, replay, MIDI isolation and link reset");
}

static int menu_has(unsigned action)
{
    uint8_t rows[BT_MENU_MAX];
    unsigned count=bt_menu_items(rows);
    for (unsigned i=0;i<count;++i)
        if (rows[i]==action) return 1;
    return 0;
}

static void menu_press(unsigned action)
{
    assert(menu_has(action));
    while (bt.cursor[bt.section]!=action) bt_menu_turn(1);
    bt_menu_apply();
}

static void menu_tests(void)
{
    bt.settings=bt_defaults;
    link.ready=1;
    assert(!bt.mode && !external_midi_ready());
    link.ready=0;
    unsigned starts=test_starts;
    bt_open_menu();
    bt_view();
    assert(page==BT_VIEW && !strcmp(test_cells[2][1],"OFF") && test_starts==starts);
    menu_press(BT_SETTINGS);
    assert(bt.section==BT_DEVICE_MENU && !menu_has(BT_DISCONNECT));
    bt_menu_back();
    assert(bt.menu==2);
    menu_press(BT_MODE);
    assert(page==SETTING_PICK && mode_choice==0 && !bt.mode);
    bt_mode_apply(1);
    page=BT_VIEW;
    assert(bt.settings.role==BT_CENTRAL && !bt.mode && test_starts==starts);
    menu_press(BT_SETTINGS);
    assert(bt.section==BT_HOST_MENU && !menu_has(BT_SCAN) && !menu_has(BT_CONNECT) && !menu_has(BT_FORGET));
    bt_menu_back();
    assert(bt.menu==2 && test_starts==starts);
    test_fault=BT_BBP;
    menu_press(BT_SWITCH);
    bt_view();
    assert(!bt.mode && bt.failure==BT_BBP && test_starts==starts+1);
    assert(!strcmp(test_cells[2][1],"OFF") && !strcmp(test_lcd[5],"E05 BBP timeout"));
    test_fault=0;
    test_wake_failure=1;
    bt_menu_apply();
    assert(!bt.mode && bt.failure==BT_AUDIO && !radio.owned && !bt_active_cookie);
    assert(!bt.saved.enabled); // A rejected start corrects the persisted request.
    test_wake_failure=0;
    unsigned saves=test_saves, pauses=test_pauses;
    bt_menu_apply();
    assert(bt.saved.enabled && test_saves==saves+1 && test_pauses==pauses+1);
    assert(bt.mode==BT_CENTRAL && drv.state==HW_OFF);
    menu_press(BT_SETTINGS);
    menu_press(BT_SCAN);
    assert(drv.state==HW_SCAN && bt.section==BT_SCAN_MENU);
    bt_view();
    assert(!strcmp(test_cells[1][0],"0 found") && !strcmp(test_cells[1][1],"Scanning"));
    bt_menu_turn(1); bt_menu_apply(); // No result yet.
    assert(bt.section==BT_SCAN_MENU);
    uint8_t pdu[]={0x40,16,1,2,3,4,5,0xc0,9,9,'F','o','o','t','C','t','r','l'};
    bt_scan_report(pdu,sizeof pdu,0,receipt);
    link.count=ble_scan_list(&link.nearby,link.listed);
    bt_view();
    assert(bt.menu==0 && !strcmp(test_lcd[2],"FootCtrl"));
    pdu[2]=6;
    bt_scan_report(pdu,sizeof pdu,0,receipt);
    link.count=ble_scan_list(&link.nearby,link.listed);
    bt_view();
    unsigned selected=bt.menu;
    uint8_t index=link.listed[selected];
    link.listed[selected]=link.listed[1-selected];
    link.listed[1-selected]=index;
    bt_view();
    assert(bt.menu==1-selected && bt.shown_device.addr[0]==1);
    bt_rescan();
    assert(!bt_radio_count() && !bt.shown_device.valid && drv.state==HW_SCAN);
    pdu[2]=1;
    bt_scan_report(pdu,sizeof pdu,0,receipt);
    link.count=ble_scan_list(&link.nearby,link.listed);
    bt_view();
    saves=test_saves;
    bt_menu_apply();
    assert(bt.section==BT_HOST_MENU && link.selected && bt_radio_state()==BT_CONNECTING);
    assert(!bt.settings.device.valid && test_saves==saves && menu_has(BT_CANCEL) && !menu_has(BT_SCAN));
    menu_press(BT_CANCEL);
    assert(bt_radio_state()==BT_DISCONNECTED && !bt.target.valid && !link.selected);

    menu_press(BT_SCAN);
    bt_scan_report(pdu,sizeof pdu,0,receipt);
    link.count=ble_scan_list(&link.nearby,link.listed);
    bt_view();
    bt_menu_apply();
    receipt+=12000;
    bt_service();
    bt_view();
    assert(bt_radio_state()==BT_FAILED && !bt.settings.device.valid && test_saves==saves);
    assert(!strcmp(test_cells[1][1],"Failed") && !strcmp(test_lcd[5],"Device did not respond"));
    menu_press(BT_RETRY);

    // Drive the host wrapper through service discovery, pairing and readiness.
    ble_central_cancel();
    link.connected=1;
    bcen.st=BLE_CS_SETUP;
    bt_service();
    assert(bt_radio_state()==BT_CONNECTING && !bt.settings.device.valid && test_saves==saves);
    bcen.pairing=1;
    assert(bt_radio_state()==BT_PAIRING && menu_has(BT_CANCEL));
    bcen.pairing=0;
    bcen.st=BLE_CS_READY;
    assert(bt_radio_state()==BT_CONNECTING && !menu_has(BT_DISCONNECT));
    link.ready=link.established=1;
    bt_service();
    assert(bt_radio_state()==BT_CONNECTED && !strcmp(bt.settings.device.name,"FootCtrl"));
    assert(bt.saved.device.valid && test_saves==saves+1 && link.reconnect && menu_has(BT_DISCONNECT));
    bt_menu_back();
    bt_menu_back();
    assert(link.ready && external_midi_ready() && page==SETTINGS_HUB);
    bt_open_menu();
    menu_press(BT_SETTINGS);
    menu_press(BT_DISCONNECT);
    link.connected=link.closing=0;
    bcen.st=BLE_CS_IDLE;
    receipt+=1600;
    bt_service();
    assert(bt_radio_state()==BT_DISCONNECTED && !link.selected && menu_has(BT_CONNECT));
    assert(bt.settings.device.valid && bt.settings.reconnect); // Retry preference survives manual disconnect.
    menu_press(BT_CONNECT);
    assert(link.selected && menu_has(BT_CANCEL));
    link.peer.bonded=1;
    link.keys.has=BLE_KEYS_LTK;
    bhs_key.valid=1;
    menu_press(BT_FORGET);
    assert(!link.selected && !bt.settings.device.valid && !bt.saved.device.valid);
    assert(!link.peer.bonded && !link.keys.has && !bhs_key.valid && !menu_has(BT_FORGET));

    bt_menu_back();
    menu_press(BT_MODE);
    assert(page==SETTING_PICK && mode_choice==1 && bt.mode==BT_CENTRAL);
    test_pause_failure=1;
    bt_mode_apply(0);
    page=BT_VIEW;
    bt_view();
    assert(bt.mode==BT_CENTRAL && bt.settings.role==BT_CENTRAL && !strcmp(test_lcd[5],"E14 audio transition"));
    test_pause_failure=0;
    bt_mode_apply(0);
    assert(bt.mode==BT_PERIPHERAL && drv.state==HW_ADV);
    menu_press(BT_SETTINGS);
    assert(bt.section==BT_DEVICE_MENU && !menu_has(BT_DISCONNECT));
    connect_peer();
    assert(bt_radio_state()==BT_CONNECTING && menu_has(BT_DISCONNECT));
    const uint8_t ccc[]={5,0,4,0,0x12,H_MIDI_CCC,0,1,0};
    peer_packet(2,ccc,sizeof ccc);
    assert(bt_radio_state()==BT_CONNECTED);
    menu_press(BT_DISCONNECT);
    assert(link.closing && !menu_has(BT_DISCONNECT));
    const uint8_t terminate[]={LL_TERMINATE_IND,0x13};
    peer_packet(3,terminate,sizeof terminate);
    assert(!link.connected && drv.state==HW_ADV);
    bt_menu_back();
    menu_press(BT_SWITCH);
    assert(!bt.mode && !bt_active_cookie && !radio.owned);
    bt_menu_apply();
    dma_tail=0;
    bt_service();
    bt_view();
    assert(!bt.mode && bt.failure==BT_DMA_LAYOUT && test_irq_held && !bt.settings.enabled && !bt_active_cookie);
    assert(!strcmp(test_lcd[5],"E08 DMA memory"));
    assert(test_pauses==test_resumes && test_worker);
    puts("PASS contextual Bluetooth menus, identity-stable scan, retry, MIDI-ready save, cancel/forget and reconnect suppression");
}

int main(void)
{
    calibration_tests();
    startup_tests();
    staged_start_tests();
    runtime_tests();
    crypto_timing_tests();
    editor_transport_tests();
    menu_tests();
    uint32_t packet,ms,frame;
    const uint8_t sysex[]={0xf0,0x7d,1,2,0xf7};
    const uint8_t note[]={0x90,60,100};
    assert(!bt_radio_send(note,sizeof note,100));
    link.role=BT_CENTRAL;
    link.ready=1;
    assert(bt_radio_send(sysex,sizeof sysex,100));
    assert(bt_radio_send(note,sizeof note,101));
    expect_tx(0x017df004,100);
    expect_tx(0x00f70206,100);
    expect_tx(0x643c9009,101);
    assert(!ble_app_midi_peek(&packet,&ms));

    for (unsigned i=0;i<BT_QUEUE-1;++i) assert(bt_radio_send(note,sizeof note,102));
    assert(!bt_radio_send(sysex,sizeof sysex,102)); // An entire message or nothing.
    assert(link.tx_write-link.tx_read==BT_QUEUE-1);

    receipt=300;
    ble_app_midi_in(0xf80f,8188,4);
    ble_app_midi_in(0xf80f,4,4);
    assert(bt_radio_receive(&packet,&ms,&frame) && packet==0xf80f && ms==292 && frame==14400);
    assert(bt_radio_receive(&packet,&ms,&frame) && ms==300);

    for (unsigned i=0;i<BT_QUEUE+1;++i) ble_app_midi_in(0x643c9009,4,4);
    unsigned epoch=bt_radio_epoch();
    assert(!bt_radio_receive(&packet,&ms,&frame));
    assert(bt_radio_epoch()==epoch+1);
    assert(!ble_app_midi_peek(&packet,&ms));

    // The controller can advertise its name without the MIDI UUID.
    uint8_t pdu[]={0x40,16,1,2,3,4,5,0xc0,9,9,'F','o','o','t','C','t','r','l'};
    bt_scan_report(pdu,sizeof pdu,0,500);
    link.count=ble_scan_list(&link.nearby,link.listed);
    char address[13];
    assert(bt_radio_count()==1 && ble_eq((const uint8_t *)bt_radio_name(0,address),
                                         (const uint8_t *)"FootCtrl",9));
    bt_radio_stop();
    assert(!bt_radio_ready() && !bt_radio_send(note,sizeof note,600));
    puts("PASS M9 startup faults, IRQ/DMA rollback, warm reset, OFF menu re-entry, retry and MIDI transport");
}
