// SPDX-License-Identifier: GPL-3.0-only
// Included after the scheduler and USB endpoint owners are defined.
static void hl_counters(uint32_t *d)
{
    d[0]=hl_cpu1; d[1]=fm1_cpu1_mb.jobs; d[2]=fm1_cpu1_mb.rejected;
    d[3]=wet.misses; d[4]=spl.misses; d[5]=spl.drops; d[6]=spl.overruns;
    d[7]=nam_lane.misses; d[8]=usb_audio.capture.underruns; d[9]=usb_audio.capture.overruns;
    d[10]=usb_audio.playback.underruns; d[11]=usb_audio.playback.overruns;
    d[12]=usb_missed_in; d[13]=usb_capture_stalls; d[14]=usb_bad_packets;
    d[15]=runtime_deadline_misses;
}
static void hl_freeze(void)
{
    hl_log(HL_STOP,0,hl.frames,0);
    hl.end=fm1_ticks();
    hl_counters(hl.after);
    hl_state=HL_DONE;
}
// The ALNK C handler is sampled up to this point. Prologue, tail and
// recording itself are excluded. This is not a peripheral edge timestamp.
static void hl_boundary(unsigned begin,unsigned period,unsigned pair,unsigned fault)
{
    if (admission_frame) {hl.have=0; return;}
    if (hl_state!=HL_RUN) return;
    unsigned stamp=fm1_ticks(), elapsed=stamp-begin;
    if (!hl.irqs) {
        hl.first=elapsed; hl.first_tick=begin;
        hl_log(HL_FIRST,period,elapsed,0);
    }
    ++hl.irqs;
    if (elapsed>hl.high) hl.high=elapsed;
    if (elapsed<hl.low) hl.low=elapsed;
    hl.sum+=elapsed;
    unsigned bin=elapsed>>hl.shift;
    ++hl.hist[bin<HL_BINS ? bin : HL_BINS-1];
    if (period!=hl.period) {
        ++hl.changes; hl.period=period; hl.have=0;
        hl_log(HL_DMA,0,period,1);
    }
    if (elapsed>=period-period/10) {
        hl_log(HL_LONG,0,elapsed,1);
        hl.late+=elapsed>=period;
    }
    if (fault) {++hl.faults; hl_log(HL_FAULT,0,elapsed,1);}
    if (pair) {
        ++hl.pairs;
        hl.frames+=dma.mode->frames;
        if (dma_meter.consecutive) {
            unsigned service=dma_meter.last_service;
            if (!hl.blocks++) hl.first_service=service;
            if (service>hl.service) hl.service=service;
            if (hl.have && dma_meter.consecutive>1) {
                unsigned v=dma_meter.previous_service, w=dma_meter.block_window;
                unsigned gap=v<w ? w-v : 0;
                if (gap<hl.free) hl.free=gap;
            }
            hl.have=1;
        }
    }
    hl.overhead+=fm1_ticks()-stamp;
    if (hl.frames>=hl.goal) hl_freeze();
}
static void hl_poll(void)
{
    if (hl_state!=HL_RUN && hl_state!=HL_ARM) return;
    unsigned usb_state=usb_audio.playback.enabled+2*usb_audio.capture.enabled;
    if (usb_state!=hl_last_usb) {
        hl_last_usb=usb_state;
        fm1_irq_off();
        if (hl_state==HL_RUN) ++hl.usb_changes;
        hl_log(HL_USB,usb_state,adaptive_services,0);
        fm1_irq_on();
    }
    // A disconnected host must not leave the test generator running.
    if (usb_ms-hl_armed_at>90000) {
        fm1_irq_off();
        if (hl_state==HL_RUN || hl_state==HL_ARM) hl_freeze();
        fm1_irq_on();
    }
}
#if COMPUTE_PROBE
#include "probe.h"
#endif
// Op 58, dedicated high pages. One-shot commands use a transaction nonce.
// Data pages are immutable until the next reset/arm.
static void hl_request(const uint8_t *p,unsigned n)
{
    uint8_t reply[136];
    unsigned op=p[5], count=0,rc=FX_ORDER;
    static uint32_t nonce;
    static unsigned last;
    memcpy(reply,p,7);
    if (!fx_u32(p+1)) goto done;
#if COMPUTE_PROBE
    if ((op==32 || op==33) && nonce==fx_u32(p+1) && last==op) goto done;
    if (op==32 && n==12) {
        probe_valid=0;
        nonce=fx_u32(p+1); last=op;
        unsigned result[25];
        rc=probe_test(p+7,result);
        if (!rc) {memcpy(reply+8,result,sizeof result);count=sizeof result;}
        goto done;
    }
    if (op==33 && n==7 && !hl_state && !probe_trace && active_mode>=0) {
        memset(probe_buffer.irq,0,sizeof probe_buffer.irq);
        probe_valid=0;
        nonce=fx_u32(p+1); last=op;
        probe_trace=1;
        rc=FX_OK; goto done;
    }
    if (op>=40 && op<48 && probe_valid && n==7 && !hl_state && !probe_trace) {
        memcpy(reply+8,probe_buffer.irq+(op-40)*4,128);
        count=128; rc=FX_OK; goto done;
    }
    if (op==35 && n==7 && hl_state!=HL_RUN) {
        _Static_assert(sizeof probe_phase==120,"phase page");
        fm1_irq_off();
        PhaseRow live=probe_phase[0];
        live.peak=dma_meter.peak;
        live.window=dma_meter.have_gap ? dma_meter.gap : ~0u;
        fm1_irq_on();
        memcpy(reply+8,&live,20);
        memcpy(reply+28,probe_phase+1,100);
        memcpy(reply+128,&probe_attempt,4);
        memcpy(reply+132,&probe_reference,4);
        count=128; rc=FX_OK; goto done;
    }
    if (op==37 && n==7 && hl_state!=HL_RUN) {
        memcpy(reply+8,&probe_real,sizeof probe_real);
        probe_late[3]=dma_meter.late_count;
        memcpy(reply+8+sizeof probe_real,probe_late,sizeof probe_late);
        count=sizeof probe_real+sizeof probe_late; rc=FX_OK; goto done;
    }
    if (op==36 && n==8 && p[7]<4 && !hl_state && !probe_trace) {
        probe_reference=p[7];
        rc=FX_OK; goto done;
    }
    if (op==34 && n==7 && hl_state==HL_DONE) {
        memcpy(reply+8,probe_slots,sizeof probe_slots);
        count=sizeof probe_slots; rc=FX_OK; goto done;
    }
    if (probe_trace && op!=0 && op!=1) goto done;
#endif
    if (op==0 && n==7) {
        uint32_t info[]={0x31424c48,sizeof hl,FM1_TICKS_PER_US,hl_state,
                         usb_audio.playback.rate,usb_audio.capture.rate};
        memcpy(reply+8,info,sizeof info);
        count=sizeof info; rc=FX_OK;
    } else if (op>=16 && n==7 && hl_state==HL_DONE && (op-16)*128<sizeof hl) {
        unsigned offset=(op-16)*128;
        count=sizeof hl-offset;
        if (count>128) count=128;
        memcpy(reply+8,(uint8_t *)&hl+offset,count);
        rc=FX_OK;
    } else if (nonce==fx_u32(p+1) && last==op) {
        rc=FX_OK;
    } else if ((op==1 || op==2) && n==7 && hl_state!=HL_RUN) {
        hl_state=0;
#if COMPUTE_PROBE
        probe_trace=probe_valid=0;
        memset(probe_slots,0,sizeof probe_slots);
        memset(probe_late,0,sizeof probe_late);
#endif
        memset(&hl,0,sizeof hl);
        hl.low=hl.free=~0u;
        hl_fill=hl_length=hl_at=0;
        hl_armed_at=usb_ms;
        hl_last_usb=usb_audio.playback.enabled+2*usb_audio.capture.enabled;
        if (op==2) hl_state=HL_ARM;
        rc=FX_OK;
    } else if (op==3 && hl_state==HL_ARM && n>=10 && !(n&1) && p[7]==hl_fill &&
               hl_fill+(n-8)/2<=HL_SIGNAL) {
        for (unsigned i=8;i<n;i+=2) {
            int v=(int16_t)fx_u16(p+i);
            if (v>4096 || v< -4096) goto done;
        }
        for (unsigned i=8;i<n;i+=2) {
            int v=(int16_t)fx_u16(p+i)*256;
            hl_pcm[2*hl_fill]=hl_pcm[2*hl_fill+1]=v;
            ++hl_fill;
        }
        rc=FX_OK;
    } else if (op==4 && n==12 && hl_state==HL_ARM && active_mode>=0 &&
               p[7]==hl_fill && (!hl_fill || hl_fill>=16) && fx_u32(p+8) && fx_u32(p+8)<=48000u*60) {
        if (hl_fill) memcpy(hl_pcm+2*hl_fill,hl_pcm,32*sizeof(int32_t));
        hl_length=hl_fill;
        hl.goal=fx_u32(p+8);
        hl.period=dma.mode->period_ticks;
        hl.shift=5;
        while ((HL_BINS<<hl.shift)<hl.period) ++hl.shift;
        hl_armed_at=usb_ms;
        fm1_irq_off();
        hl_counters(hl.before);
        hl_log(HL_BEGIN,hl_fill,hl.goal,0);
        hl.start=fm1_ticks();
        hl_state=HL_RUN;
        fm1_irq_on();
        rc=FX_OK;
    } else if (op==5 && n==7 && hl_state) {
        fm1_irq_off();
        if (hl_state!=HL_DONE) hl_freeze();
        fm1_irq_on();
        rc=FX_OK;
    } else if (op==6 && n==11 && fx_u32(p+7)==0x31424c48 && hl_state!=HL_RUN &&
               !guard.pending && !uac.alt && !uo.alt && !transfer_active()) {
        bt_stop();
        mute_hardware();
        usb_detach();
        fm1_delay_ms(30);
        fm1_reboot();
    }
    if (!rc && op && op<16) {nonce=fx_u32(p+1); last=op;}
done:
    reply[7]=rc;
    ota_send_msg(FX_REPLY,reply,8+count);
}
