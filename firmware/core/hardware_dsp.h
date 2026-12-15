// SPDX-License-Identifier: GPL-3.0-only
#include "hardware_dsp_driver.h"
#include "hardware_dsp_kernels.h"

enum { HD_VERSION=1, HD_BASELINE, HD_RUNNING, HD_COMPLETE,
       HD_SETTLE_MS=32, HD_RUN_MS=3000, HD_KEEP_MS=30000 };
enum { HD_IDLE=0, HD_AUDIO_MOVED=1, HD_AUDIO_RESUME=2, HD_EXPIRED=3 };
enum { HD_FFT_CASES=14, HD_VEC_CASES=6*HD_VEC_OPS, HD_EQ_CASES=9, HD_SRC_CASES=16 };
_Static_assert(HD_FFT_CASES+HD_VEC_CASES+HD_EQ_CASES+HD_SRC_CASES+1 <= HD_ROWS, "report capacity");

typedef struct {
    uint32_t tick, irq, worker, jobs, faults, blocks, capture, playback, usb_faults, worker_faults;
} HdAudioSample;
typedef struct {
    uint32_t span, irq, peak, slack, worker, jobs, faults, blocks, capture, playback, usb_faults, worker_faults;
} HdAudioWindow;
_Static_assert(sizeof(HdAudioWindow)==48, "Hardware DSP audio window");

static struct {
    uint32_t id, started, retained, next_ms, epoch, graph, capture_epoch, playback_epoch;
    unsigned stage, test, isolated, stop, count, block, index, mhz, actual_mhz, frames, rate, usb;
    int mode;
    HdAudioSample start;
    HdAudioWindow baseline, load;
    HdWorkspace *work;
} hd;

static void hd_irq_observe(unsigned elapsed, int paired, unsigned start, unsigned end,
                           unsigned period, int fault)
{
    if (elapsed>hd_irq_peak) hd_irq_peak=elapsed;
    if (fault) hd_irq_slack=0;
    if (paired) {
        unsigned service=end-start;
        unsigned slack=service<period ? period-service : 0;
        if (hd_irq_have_end) {
            unsigned gap=start-hd_irq_last_end;
            if (gap<slack) slack=gap;
        }
        if (slack<hd_irq_slack) hd_irq_slack=slack;
        hd_irq_last_end=end;
        hd_irq_have_end=1;
    }
}

static HdAudioSample hd_audio_sample(void)
{
    worker_sync();
    AudioStats *s=active_mode>=0 ? dma.stats : 0;
    return (HdAudioSample){
        fm1_ticks(),cpu_audio_ticks,hd_cpu1_ticks,fm1_cpu1_mb.jobs,
        s ? s->faults : 0,s ? s->transfers : 0,
        usb_audio.capture.packets,usb_audio.playback.packets,
        usb_audio.capture.underruns+usb_audio.capture.overruns+
        usb_audio.playback.underruns+usb_audio.playback.overruns,
        fm1_cpu1_fault.count+fm1_cpu1_mb.rejected
    };
}

static void hd_window_begin(void)
{
    fm1_irq_off();
    hd.start=hd_audio_sample();
    hd_irq_peak=0;
    hd_irq_slack=~0u;
    hd_irq_have_end=0;
    hd_irq_track=!hd.isolated;
    fm1_irq_on();
}

static void hd_window_end(HdAudioWindow *out)
{
    fm1_irq_off();
    HdAudioSample s=hd_audio_sample(), a=hd.start;
    hd_irq_track=0;
    *out=(HdAudioWindow){
        s.tick-a.tick,s.irq-a.irq,hd_irq_peak,hd_irq_slack,
        s.worker-a.worker,s.jobs-a.jobs,s.faults-a.faults,s.blocks-a.blocks,
        s.capture-a.capture,s.playback-a.playback,s.usb_faults-a.usb_faults,
        s.worker_faults-a.worker_faults
    };
    fm1_irq_on();
}

static unsigned hd_count(unsigned test)
{
    static const unsigned cases[]={HD_FFT_CASES,HD_VEC_CASES,HD_EQ_CASES,HD_SRC_CASES,0,1};
    return cases[test-1];
}

static void hd_finish(unsigned stop)
{
    if (hd.stage==HD_RUNNING) hd_window_end(&hd.load);
    else hd_window_end(&hd.baseline);
    if (hd.isolated && active_mode<0 && !store_resume_audio(hd.mode)) stop=HD_AUDIO_RESUME;
    hd.stop=stop;
    hd.stage=HD_COMPLETE;
    hd.retained=usb_ms;
}

static int hd_isolated(void)
{
    return hd.isolated && hd.stage==HD_RUNNING;
}

static void hd_release(void)
{
    hd.work=0;
    // A timed-out engine may still own SRAM. Quarantine it until power-cycle.
    if (!hd_unavailable) {
        hd_lease_start=0;
        hd_lease_size=0;
    }
}

static void hd_service(void)
{
    if (hd.stage==HD_COMPLETE) {
        if (hd.work && usb_ms-hd.retained>=HD_KEEP_MS) hd_release();
        return;
    }
    if (!hd.stage) return;
    if (!usb.config || usb_ms-hd.started>=HD_RUN_MS) { hd_finish(HD_EXPIRED); return; }
    int moved=hd.isolated ? (active_mode>=0 || usb_audio.capture.enabled || usb_audio.playback.enabled) :
        (active_mode!=hd.mode || hd_audio_epoch!=hd.epoch || topology_edited_at!=hd.graph ||
         usb_audio.capture.epoch!=hd.capture_epoch || usb_audio.playback.epoch!=hd.playback_epoch);
    if (clock_domain!=hd.mhz || moved) {
        // A mode change can reset its source counters. Discard that interval.
        hd_finish(HD_AUDIO_MOVED);
        hd.load=(HdAudioWindow){.slack=~0u};
        if (!hd.count) hd.baseline=(HdAudioWindow){.slack=~0u};
        return;
    }
    if ((int32_t)(usb_ms-hd.next_ms)<0) return;
    hd.next_ms=usb_ms+1;
    if (hd.stage==HD_BASELINE) {
        if (usb_ms-hd.started<HD_SETTLE_MS) return;
        hd_window_end(&hd.baseline);
        hd_window_begin();
        hd.stage=HD_RUNNING;
    }
    if (hd.index==hd_count(hd.block)) {
        if (hd.test!=HD_TEST_ALL || hd.block==HD_TEST_OVERLAP || hd_unavailable) {
            hd_finish(HD_IDLE);
            return;
        }
        ++hd.block;
        if (hd.block==HD_TEST_ALL) hd.block=HD_TEST_OVERLAP;
        hd.index=0;
    }
    HdRow *row=&hd.work->rows[hd.count++];
    *row=(HdRow){.test=hd.block};
    switch (hd.block) {
    case HD_TEST_FFT: hd_test_fft(hd.work,row,hd.index); break;
    case HD_TEST_VECTOR: hd_test_vector(hd.work,row,hd.index); break;
    case HD_TEST_EQ: hd_test_eq(hd.work,row,hd.index); break;
    case HD_TEST_SRC: hd_test_src(hd.work,row,hd.index); break;
    case HD_TEST_OVERLAP: hd_test_overlap(hd.work,row,hd.index); break;
    }
    ++hd.index;
    if (hd_unavailable) hd_finish(HD_IDLE);
}

static unsigned hd_open(uint32_t id, unsigned selection)
{
    unsigned test=selection&255, isolated=selection>>8;
    if (test<HD_TEST_FFT || test>HD_TEST_ALL || isolated>1) return FX_FORMAT;
    if (hd.id==id && hd.work) return FX_OK; // retransmission of Start
    if (hd.stage && hd.stage!=HD_COMPLETE) return FX_AUDIO_BUSY;
    if (hd_unavailable) return FX_MODE;
    if (transfer_active() || active_mode<0) return FX_AUDIO_BUSY;
    unsigned usb=(usb_audio.capture.enabled ? 1u : 0) | (usb_audio.playback.enabled ? 2u : 0);
    if (isolated && usb) return FX_AUDIO_BUSY;
    hd_release();
    HdWorkspace *work=(HdWorkspace *)fx_find_room(&fx_live,sizeof(HdWorkspace),1,1);
    if (!work) return FX_STATE_RAM;
    int mode=active_mode;
    unsigned mhz=clock_domain;
    if (isolated && store_pause_audio()!=mode) return FX_AUDIO_BUSY;
    memset(&hd,0,sizeof hd);
    hd.id=id; hd.mode=mode; hd.isolated=isolated; hd.stage=isolated ? HD_RUNNING : HD_BASELINE;
    hd.test=test; hd.block=test==HD_TEST_ALL ? HD_TEST_FFT : test;
    hd.started=hd.next_ms=usb_ms;
    hd.work=work; hd_lease_start=(uint8_t *)work; hd_lease_size=sizeof *work;
    hd.frames=modes[mode].frames; hd.rate=modes[mode].rate;
    hd.mhz=mhz; hd.actual_mhz=clock_actual_mhz; hd.usb=usb;
    hd.epoch=hd_audio_epoch; hd.graph=topology_edited_at;
    hd.capture_epoch=usb_audio.capture.epoch; hd.playback_epoch=usb_audio.playback.epoch;
    hd.baseline.slack=hd.load.slack=~0u;
    hd_window_begin();
    return FX_OK;
}

static unsigned hd_exchange(const uint8_t *p, unsigned length, uint8_t *reply)
{
    uint32_t id=fx_u32(p+1);
    unsigned page=fx_u16(p+5), n=8;
    memcpy(reply,p,7);
    reply[7]=FX_FORMAT;
    if (!id) return n;
    if (page==0 && length==9) {
        reply[7]=hd_open(id,fx_u16(p+7));
        return n;
    }
    if (length!=7 || !page) return n;
    if (id!=hd.id || !hd.stage) { reply[7]=FX_ORDER; return n; }
    reply[7]=FX_OK;
    if (page==1) {
        const uint32_t fields[]={HD_VERSION,hd.stage,hd.count,hd.stop,hd.frames,hd.rate,
                                 hd.mhz,hd.usb,sizeof(HdWorkspace),hd_unavailable,hd.actual_mhz};
        memcpy(reply+n,fields,sizeof fields);
        return n+sizeof fields;
    }
    if (page==4) {
        if (hd.stage!=HD_COMPLETE) hd_finish(HD_EXPIRED);
        hd_release();
        return n;
    }
    if (hd.stage!=HD_COMPLETE) { reply[7]=FX_AUDIO_BUSY; return n; }
    if (page==2 || page==3) {
        memcpy(reply+n,page==2 ? &hd.baseline : &hd.load,sizeof(HdAudioWindow));
        return n+sizeof(HdAudioWindow);
    }
    if (page>=16 && page-16<hd.count && hd.work) {
        memcpy(reply+n,&hd.work->rows[page-16],sizeof(HdRow));
        hd.retained=usb_ms;
        return n+sizeof(HdRow);
    }
    reply[7]=FX_ORDER;
    return n;
}
