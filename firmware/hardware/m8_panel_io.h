// SPDX-License-Identifier: GPL-3.0-only
// EttoreBox openpocket.c ADC ladder and px_lights.h 74HC595 wiring.
#include "ettore/px_leds.h"

static unsigned ladder_decode(int raw)
{
    static const int center[]={617,706,788};
    static const unsigned key[]={KEY_CAB,KEY_DLY,KEY_REV};
    int distance=43;
    unsigned result=0;
    for (unsigned i=0;i<3;++i) {
        int d=raw-center[i];
        if (d<0) d=-d;
        if (d<distance) { distance=d; result=key[i]; }
    }
    return result;
}

static void panel_lights(unsigned now)
{
    static unsigned last;
    if (!panel_dirty && now-last<50) return;
    last=now;
    // Resolve all six LEDs in one pass. The lowest slot wins, with
    // manual assignments taking precedence over the browsed instance.
    unsigned automatic=0,assigned=0,overrides=0;
    for (unsigned i=fx_live.enabled ? FX_SLOTS : 0;i--;) {
        unsigned mask=slot_buttons(&llp_edit.slot[i]);
        overrides|=mask;
        int on=fx_live.slot[i] && (fx_live.enabled & (1u<<i));
        assigned=on ? assigned|mask : assigned&~mask;
        if (fx_live.slot[i]) {
            unsigned bit=1u<<llfx_categories[fx_live.slot[i]->category].button;
            automatic=on ? automatic|bit : automatic&~bit;
        }
    }
    if ((page==FX_VIEW || page==FX_EDIT) && direct_key<BUTTON_NONE && shortcut_match(fx_selected,direct_key)) {
        unsigned bit=1u<<direct_key;
        automatic=(fx_live.enabled & (1u<<fx_selected)) ? automatic|bit : automatic&~bit;
    }
    unsigned lit=live_mode | ((assigned | (automatic & ~overrides))<<1);
    uint8_t wire=(uint8_t)~lit;
    if (wire!=leds_byte) leds_write(wire);
}

// Each controls cycle may borrow two conversions for the battery after
// MASTER is ready. Return to the ladder for the next 10 ms panel tick.
enum { SAR_IDLE, SAR_LADDER_DISCARD, SAR_LADDER, SAR_MASTER_DISCARD,
       SAR_MASTER, SAR_BATTERY_DISCARD, SAR_BATTERY, SAR_READY };
enum { BATTERY_INTERVAL_MS=2000, BATTERY_SAMPLES=8 };
static unsigned sar_phase, battery_remaining=BATTERY_SAMPLES, battery_sum;
static uint32_t sar_started, battery_at;
static int master_sample=-1, battery=-1, battery_filtered;

static void battery_sample(unsigned raw)
{
    battery_sum+=raw;
    if (--battery_remaining) return;
    raw=battery_sum/BATTERY_SAMPLES;
    battery_sum=0;
    if (raw<100) { battery_filtered=0; battery=-1; return; }
    battery_filtered=battery_filtered ? (3*battery_filtered+4*raw)/4 : 4*raw;
    raw=battery_filtered/4;
    battery=raw<528 ? 0 : raw>635 ? 100 : (raw*100-52700)/109;
}

static __attribute__((noinline,minsize)) void panel_sample(uint32_t now)
{
    unsigned channel;
    switch (sar_phase) {
    case SAR_READY: return;
    case SAR_IDLE: channel=9; sar_phase=SAR_LADDER_DISCARD; break;
    default: {
        if (!fm1_adc_done()) {
            unsigned measuring_battery=sar_phase>=SAR_BATTERY_DISCARD;
            if (now-sar_started >= (measuring_battery ? 4u : 20u)) {
                fm1_adc_abort();
                sar_phase=SAR_READY;
                if (measuring_battery) battery_remaining=battery_sum=0;
            }
            return;
        }
        unsigned value=fm1_adc_take();
        switch (sar_phase++) {
        case SAR_LADDER_DISCARD: channel=9; break;
        case SAR_LADDER: analog_key=ladder_decode(value); channel=2; break;
        case SAR_MASTER_DISCARD: channel=2; break;
        case SAR_MASTER:
            master_sample=value;
            if (!battery_remaining) {
                if (now-battery_at<BATTERY_INTERVAL_MS) { sar_phase=SAR_READY; return; }
                battery_at=now;
                battery_remaining=BATTERY_SAMPLES;
            }
            channel=8;
            break;
        case SAR_BATTERY_DISCARD: channel=8; break;
        default: battery_sample(value); return;
        }
        break;
    }
    }
    fm1_adc_start(channel,FM1_ADC_CON_SDK);
    sar_started=now;
}

// A slow battery conversion must never own the next controls cycle.
static int panel_master_sample(void)
{
    if (sar_phase>=SAR_BATTERY_DISCARD) {
        if (sar_phase!=SAR_READY) fm1_adc_abort();
        sar_phase=SAR_IDLE;
    }
    int value=master_sample;
    master_sample=-1;
    return value;
}
