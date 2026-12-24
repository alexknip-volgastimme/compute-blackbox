// SPDX-License-Identifier: GPL-3.0-only
// Only used during synchronous radio preparation, with both BLE IRQs held.
enum { BT_CAL_NONE, BT_CAL_VALID, BT_CAL_FLAT, BT_CAL_INVALID, BT_CAL_LIMIT, BT_CAL_CLOCK };
enum { RF_IDLE, RF_DYNAMIC, RF_SCAN, RF_FILTER, RF_TXLO, RF_TXIQ, RF_RXDC, RF_SIGNAL, RF_LIMIT, RF_IO };

static int bt_cal_wait(unsigned us)
{
    uint32_t start=fm1_ticks();
    for (unsigned left=64u*us+32u;left;--left)
        if (fm1_ticks()-start>=us*FM1_TICKS_PER_US) return 1;
    fm1_ble_rf_stat.bad_op=0x8du;
    trace.reject=3;
    radio.run.calibration=BT_CAL_CLOCK;
    return 0;
}

static int bt_scan_sample(uint32_t r);
static int bt_trim_expired(void);
static void bt_rf_weak(void);
#ifndef BT_RF_RESULT
#define BT_RF_RESULT() FM1_WL_CAL_STROBE
#endif
#define FM1_RF_CAL_FULL 1
#include "../../third_party/optimist-ble/hal/fm1_rf_cal.h"

static struct BtCalibration {
    struct fm1_rf_cal bsp;
    uint32_t start, seen, weak;
    uint8_t measured[68];
    const uint8_t *selected;
} *cal;

static int bt_scan_sample(uint32_t r)
{
#if !COMPUTE_UNIFIED || COMPUTE_SCALE_TRACE
    trace.bank=FM1_WL_VCO_BAND>>19&127;
    trace.divider=FM1_WL_VCO_FINE>>5&255;
    trace.comparator=r;
#endif
    unsigned flags=r>>17&3;
    ++radio.run.probes;
    if (flags==3) trace.reject=4;
    else if (radio.run.probes>=512) trace.reject=1;
    else if (fm1_ticks()-cal->start>=60000u*FM1_TICKS_PER_US) trace.reject=2;
    else {
        if (cal->bsp.mid_found) cal->seen|=1u<<flags;
        return 1;
    }
    return 0;
}

static void bt_calibrate(void)
{
    uint32_t fine=FM1_WL_VCO_FINE, band=FM1_WL_VCO_BAND;
    struct fm1_rf_cal *c=&cal->bsp;
    cal->start=fm1_ticks();
    int rc=fm1_rf_cal_scan(c);
#if !COMPUTE_UNIFIED || COMPUTE_SCALE_TRACE
    radio.run.elapsed_us=fm1_rfc_us_since(cal->start);
    radio.run.coarse_bank=c->top;
    for (unsigned i=0;i<48;i++) radio.run.thresholds[i]=c->limit[i];
#endif
    if (!trace.reject) {
        if (!c->mid_found) trace.reject=5;
        else if (rc) trace.reject=6;
        else if ((cal->seen&6)!=6) trace.reject=8;
        else if (c->limit[0]>=121) trace.reject=9;
        else if (c->limit[46]<=121) trace.reject=10;
        else for (unsigned i=1;i<47;i++)
            if (c->limit[i]<c->limit[i-1]) trace.reject=7;
    }
    if (trace.reject) {
        FM1_WL_VCO_FINE=fine;
        FM1_WL_VCO_BAND=band;
        fm1_rfc_vc_det(0);
        radio.run.calibration=trace.reject<=2 ? BT_CAL_LIMIT : trace.reject==3 ? BT_CAL_CLOCK :
                              trace.reject==5 ? BT_CAL_FLAT : BT_CAL_INVALID;
        return;
    }
    radio.run.divider=121;
    radio.run.bank=c->bank121;
    radio.run.calibration=BT_CAL_VALID;
}

static void bt_rf_weak(void) { cal->weak=1; }
static int bt_trim_expired(void)
{
    return fm1_ticks()-cal->start>=1000000u*FM1_TICKS_PER_US;
}

static void bt_trim(const uint8_t *factory)
{
    struct fm1_rf_cal *c=&cal->bsp;
    cal->selected=factory;
    unsigned status=RF_SCAN;
    if (radio.run.calibration==BT_CAL_VALID) {
        cal->start=fm1_ticks();
        int rc=fm1_rf_cal_trim(c,cal->measured);
#if !COMPUTE_UNIFIED || COMPUTE_SCALE_TRACE
        radio.diag.rf_us=c->us_total;
        radio.diag.rf[0]=c->us_filter;
        radio.diag.rf[1]=c->us_txlo;
        radio.diag.rf[2]=c->us_txiq;
        radio.diag.rf[3]=c->us_rxdc;
        radio.diag.rf[4]=c->dem_reads;
#endif
        if (c->bbp_timeouts || fm1_ble_rf_stat.bad_op) status=RF_IO;
        else if (bt_trim_expired()) status=RF_LIMIT;
        else if (rc) status=1-rc;
        else if (cal->weak) status=RF_SIGNAL;
        else {
            // Wi-Fi RX IQ is not measured by the BLE calibration.
            for (unsigned i=26;i<30;i++) cal->measured[i]=factory[i];
            cal->selected=cal->measured;
            status=RF_DYNAMIC;
        }
    }
#if !COMPUTE_UNIFIED || COMPUTE_SCALE_TRACE
    const uint8_t *x=cal->selected;
#endif
    radio.diag.rf_status=status;
#if !COMPUTE_UNIFIED || COMPUTE_SCALE_TRACE
    radio.diag.rf_filter=fm1_rfc_u32(x+40);
    radio.diag.rf_lo=x[24]|x[25]<<8;
    radio.diag.rf_rx=fm1_rfc_u32(x+60);
#endif
}

// First VM187 mark follows the group 8 PLL latch. Keep all VM106/107/108
// fields from the same validated log, independent of calibration outcome.
static uint32_t bt_rf_apply(unsigned addr,unsigned window,uint32_t v,const uint8_t *factory)
{
    if (addr==0x11938u && radio.run.calibration==BT_CAL_VALID)
        v=(v&~(127u<<19))|(radio.run.bank<<19);
    if (!factory) return v;
    if (!cal->selected) bt_trim(factory);
    return window==4 ? fm1_rf_cal_reg(addr,v,cal->selected) :
                       fm1_rf_cal_win(window,addr,v,cal->selected);
}

static uint32_t bt_lut_word(unsigned entry,unsigned cmd,uint32_t word)
{
    if (cmd==0xdu && entry<128 && radio.run.calibration==BT_CAL_VALID) {
        ++radio.run.lut_words;
        return fm1_rf_cal_rfd_w1(&cal->bsp,entry,word);
    }
    if (cmd==0xeu && cal->selected) return fm1_rf_cal_rfd_w0(entry,word,cal->selected);
    return word;
}

static void bt_rf_complete(void)
{
    if (fm1_ble_rf_stat.bbp_timeouts || fm1_ble_rf_stat.spi_timeouts || fm1_ble_rf_stat.bad_op) return;
    if (!cal->selected) { fm1_ble_rf_stat.bad_op=0x8b; return; }
    if (radio.run.calibration==BT_CAL_VALID) fm1_rfc_cal_att(0);
    uint32_t dc=0x03100000u,iq=0x80008080u;
    // Blank records can pass the zero-initialized CRC. Never mute TX with zero gains.
    uint32_t i=fm1_rfc_u32(cal->selected), q=fm1_rfc_u32(cal->selected+8);
    if (i>=8 && i<=1023 && q>=8 && q<=1023) fm1_rf_cal_bt_trims(cal->selected,&dc,&iq);
    else radio.diag.rf_status|=0x100;
    // These two words are *inputs* to the register program, even in release.
    radio.diag.rf[5]=dc;
    radio.diag.rf[6]=iq;
}

static uint32_t bt_rf_c08(void) { return radio.diag.rf[5]; }
static uint32_t bt_rf_c10(void) { return radio.diag.rf[6]; }
