// SPDX-License-Identifier: GPL-3.0-only
// Keep the frozen report and its stack frame out of unrelated USB commands.
static __attribute__((noinline,section(".xip_cold"))) int bt_diagnostic_exchange(const uint8_t *p)
{
    uint8_t reply[8+34*4];
    memcpy(reply,p,7);
    unsigned n=8;
    // Page 1 freezes a transaction. The linker keeps this RAM outside the radio reset arena.
    static struct {
#if COMPUTE_SCALE_TRACE
        ScaleReport scale;
#endif
        struct { BtIrqTiming irq; uint32_t audio[AF_COUNT+5]; } timing;
        DmaReport dma;
        BtRunDiagnostic run;
        BtLinkDiagnostic links[2];
        BtTrace live, prior;
        BtCrash crash;
        BtRollback boot;
        BtCpu cpu, previous_cpu;
        uint32_t state[2+EX_SLOTS]; // overflow and frozen slot order
        uint32_t legacy[33];
        ExceptionPeer peer[2];
        ExceptionEntry entries[EX_SLOTS];
    } report __attribute__((section(".ble.report")));
    static TrialLog snapshot;
    _Static_assert(sizeof snapshot==136 && sizeof snapshot<=sizeof reply-8,"trial snapshot size");
    static uint32_t recall_snapshot[21];
    static uint32_t token;
    _Static_assert(sizeof(ExceptionEntry)==45*4 && sizeof(ExceptionPeer)==29*4,"crash wire layout");
    unsigned page_id=fx_u16(p+5);
    if (page_id>=9) {
        const void *data=report.state;
        unsigned size=sizeof report.state;
#if COMPUTE_SCALE_TRACE
        if (page_id==26) {
            data=&report.scale;
            size=sizeof report.scale;
        } else
#endif
        if (page_id==35) {
            data=&snapshot;
            size=sizeof snapshot;
        } else if (page_id==34) {
            data=&bt_discovery_copy.window;
            size=sizeof bt_discovery_copy.window;
            _Static_assert(sizeof bt_discovery_copy.window==8,"BLE receive window wire layout");
        } else if (page_id==33) {
            data=&bt_discovery_copy.controller;
            size=sizeof bt_discovery_copy.controller;
            _Static_assert(sizeof(BtController)==28,"BLE controller wire layout");
        } else if (page_id==32) {
            data=bt_discovery_copy.proc;
            size=sizeof bt_discovery_copy.proc;
            _Static_assert(sizeof bt_discovery_copy.proc==28,"LL procedure wire layout");
        } else if (page_id==31) {
            data=&bt_discovery_copy;
            size=__builtin_offsetof(BtDiscovery,proc);
            _Static_assert(__builtin_offsetof(BtDiscovery,proc)==102 && sizeof(BtAttRecord)==10,"BLE discovery wire layout");
        } else if (page_id==30) {
            data=recall_snapshot;
            size=sizeof recall_snapshot;
        } else if (page_id==29) {
            data=report.links;
            size=sizeof report.links;
            _Static_assert(sizeof report.links==32,"BLE link page");
        } else if (page_id==28) {
            data=&report.timing;
            size=sizeof report.timing;
            _Static_assert(sizeof report.timing<=sizeof reply-8,"timing page");
        } else if (page_id==27) {
            data=&report.dma;
            size=sizeof report.dma;
        } else if (page_id==13+2*EX_SLOTS) {
            data=BUILD_ID;
            size=sizeof BUILD_ID-1;
            _Static_assert(sizeof BUILD_ID<=sizeof reply-7,"Build ID reply");
        } else if (page_id==12+2*EX_SLOTS) {
            data=report.legacy;
            size=sizeof report.legacy;
        } else if (page_id>=10+2*EX_SLOTS) {
            data=&report.peer[page_id-(10+2*EX_SLOTS)];
            size=sizeof(ExceptionPeer);
        } else if (page_id>9) {
            unsigned part=(page_id-10)%2, slot=(page_id-10)/2;
            if (slot>=EX_SLOTS) return 0;
            const uint8_t *entry=(const uint8_t *)&report.entries[slot];
            size=part ? sizeof(ExceptionEntry)-128 : 128;
            data=entry+128*part;
        }
        reply[7]=FX_ORDER;
        if (fx_u32(p+1)==token) {
            memcpy(reply+n,data,size);
            n+=size;
            reply[7]=FX_OK;
        }
        ota_send_msg(FX_REPLY,reply,n);
        return 1;
    }
    if (page_id>=3) {
        const void *pages[]={&report.live,&report.cpu,&report.crash,&report.prior,&report.previous_cpu,&report.boot};
        const uint8_t sizes[]={sizeof(BtTrace),sizeof(BtCpu),sizeof(BtCrash),sizeof(BtTrace),sizeof(BtCpu),sizeof(BtRollback)};
        _Static_assert(sizeof(BtCpu)<=sizeof reply-8 && sizeof(BtCrash)<=sizeof reply-8 &&
                       sizeof(BtTrace)<=sizeof reply-8 && sizeof(BtRollback)<=sizeof reply-8,"BLE crash pages");
        reply[7]=FX_ORDER;
        if (fx_u32(p+1)==token) {
            unsigned size=sizes[page_id-3];
            memcpy(reply+n,pages[page_id-3],size); // pi32v2 little-endian uint32_t fields
            n+=size;
            reply[7]=FX_OK;
        }
        ota_send_msg(FX_REPLY,reply,n);
        return 1;
    }
    if (fx_u16(p+5)==2) {
        reply[7]=FX_ORDER;
        if (fx_u32(p+1)==token) {
            uint32_t run[]={report.run.zero_end,report.run.adv_starts,report.run.adv_events,
                report.run.event_irq,report.run.rx_irq,report.run.conn_events,report.run.guard_samples,
                report.run.head,report.run.middle,report.run.tail,report.run.fault,report.run.calibration,
                report.run.probes,report.run.coarse_bank,report.run.rows,report.run.divider,report.run.bank,
                report.run.lut_words,report.run.elapsed_us,report.run.lut_source};
            _Static_assert(8+sizeof run+sizeof report.run.thresholds<=sizeof reply,"BLE runtime reply size");
            for (unsigned i=0;i<sizeof run/sizeof *run;++i,n+=4) ota_wr32(reply+n,run[i]);
            memcpy(reply+n,report.run.thresholds,sizeof report.run.thresholds);
            n+=sizeof report.run.thresholds;
            reply[7]=FX_OK;
        }
        ota_send_msg(FX_REPLY,reply,n);
        return 1;
    }
    BtDiagnostic d;
    if (fx_u16(p+5)==1) {
        bt_radio_run_diagnostic(&report.run,&d,&report.live,&report.crash,&report.prior,&report.boot,report.links,&bt_discovery_copy);
        bt_irq_timing_read(&report.timing.irq);
        _Static_assert(sizeof audio_faults==sizeof report.timing.audio,"DMA cause counters");
        fm1_irq_off();
        memcpy(report.timing.audio,&audio_faults,sizeof audio_faults);
        report.dma=dma_history.data.boot ? dma_history.data : (DmaReport){0};
        const AudioStats *stats_now=active_mode>=0 ? dma.stats : NULL;
        unsigned banks=alnk_banks();
        unsigned input=0,output=0,pcm_sampled=0;
        if (stats_now && stats_now->transfers && dma.mode->words>=8) {
            const volatile int32_t *rx=dma.base[RX]+(1-(banks&1))*dma.mode->words;
            const volatile int32_t *tx=dma.base[TX]+(1-((banks>>1)&1))*dma.mode->words;
            if (rx==dma.previous[RX] && tx==dma.previous[TX]) {
                for (unsigned i=0;i<8;++i) {
                    input|=(uint32_t)pcm24(rx[i]);
                    output|=(uint32_t)pcm24(tx[i]);
                }
                pcm_sampled=alnk_banks()==banks;
            }
        }
        const uint32_t recall[]={recall_diagnostic.from,recall_diagnostic.to,recall_diagnostic.stage,
            recall_diagnostic.status,recall_diagnostic.requested,recall_diagnostic.largest,recall_diagnostic.recovery,
            recall_diagnostic.retry_status,active_mode>=0 ? dma.mode->frames : 0,amp_state,master.position,
            master.target,master.gain,tuning,stats_now ? stats_now->events[RX] : 0,stats_now ? stats_now->events[TX] : 0,
            stats_now ? stats_now->transfers : 0,pcm_sampled,pcm_sampled && input,pcm_sampled && output,resume_mode};
        _Static_assert(sizeof recall==sizeof recall_snapshot,"Recall diagnostic page");
        memcpy(recall_snapshot,recall,sizeof recall);
        report.cpu=bt_cpu_read();
#if COMPUTE_SCALE_TRACE
        report.scale=scale_trace_read();
#endif
        fm1_irq_on();
        // Walking the marks can take longer than one DMA8 period.
        if (report.dma.boot && report.dma.boot==exception_log.boot)
            dma_stack_read(report.dma.stack_free);
        report.cpu.reset_p33=fm1_boot.p3_rst;
        report.cpu.reset_soc=fm1_boot.rst_src;
        report.cpu.watchdog=fm1_boot.wdt_con;
        report.previous_cpu=bt_cpu.valid==BT_ACTIVE_COOKIE ? bt_cpu.prior : (BtCpu){0};
        // Original BSP crash and context ring have the same linker addresses in 07 and 08.
        // The count/PC pair identifies the matching register frame after a warm boot.
        uint32_t *old=report.legacy;
        memset(old,0,sizeof report.legacy);
        if (fm1_crash.magic==FM1_CRASH_MAGIC && fm1_crash.count && fm1_crash.vec<128) {
            old[0]=fm1_crash.count; old[1]=fm1_crash.vec; old[2]=fm1_crash.pc;
            old[3]=fm1_crash.rets; old[4]=fm1_crash.dbg; old[5]=fm1_crash.emu;
            old[6]=fm1_crash.sp; old[7]=fm1_crash.psr; old[8]=fm1_crash.icfg;
            old[9]=fm1_crash.uptime_ms;
            memcpy(old+10,fm1_crash.etm,sizeof fm1_crash.etm);
            const fm1_crash_ctx_t *ctx=&fm1_crash_ctx[fm1_crash.count%FM1_CRASH_CTX_N];
            if (ctx->count==fm1_crash.count && ctx->pc==fm1_crash.pc) {
                memcpy(old+14,ctx->r,sizeof ctx->r);
                old[30]=ctx->usp; old[31]=ctx->ssp; old[32]=1;
            }
        }
        for (unsigned c=0;c<2;++c) {
            report.peer[c]=(ExceptionPeer){0};
            if (exception_log.peer[c].order) {
                __asm__ volatile("csync" ::: "memory");
                report.peer[c]=exception_log.peer[c];
            }
            report.state[c]=exception_log.overflow[c];
            for (unsigned i=0;i<EX_PER_CORE;++i) {
                unsigned slot=c*EX_PER_CORE+i;
                const volatile ExceptionEntry *e=&exception_log.core[c][i];
                unsigned stage=e->stage;
                __asm__ volatile("csync" ::: "memory");
                report.state[2+slot]=e->order;
                ExceptionEntry *out=&report.entries[slot];
                memset(out,0,sizeof *out);
                unsigned size=stage==3 ? sizeof *out : stage==2 ? __builtin_offsetof(ExceptionEntry,bus) :
                              stage==1 ? __builtin_offsetof(ExceptionEntry,frame) : 0;
                if (size) memcpy(out,(const void *)e,size);
                out->stage=stage;
                out->order=report.state[2+slot];
            }
        }
        snapshot=trial_log;
        snapshot.tag=0x31414d44;
        snapshot.attempts=dma_admission.attempts;
        snapshot.compatible=dma_admission.compatible;
        snapshot.selected=dma_admission.selected;
        snapshot.now=active_mode<0 ? 0 : dma.mode->frames;
        snapshot.override=latency_override;
        snapshot.services=adaptive_services;
        snapshot.mhz=clock_domain;
        snapshot.pending=dma_recovery.pending;
        snapshot.recheck=topology_check_pending;
        snapshot.backoff=dma_recovery.backoff;
        snapshot.peak=dma_recovery.peak;
        snapshot.misses=runtime_deadline_misses;
        if (observing) {
            snapshot.live_key=observing->key.parameters;
            snapshot.live_mask=observing->key.enabled;
            snapshot.qualified=observing->qualified;
            snapshot.budget=observing->budget;
            snapshot.faults=observing->faults;
            snapshot.failed=observing->probe_failed;
        }
        for (unsigned j=1;j<=5;++j) snapshot.rows[j-1].result=dma_admission.per_mode[latency_modes[j]];
        token=fx_u32(p+1);
    } else bt_radio_diagnostic(&d);
    uint32_t words[]={bt.mode,bt.failure,d.step,d.group,d.op,d.address,d.vm_base,
                      d.vm_mask,d.expected,d.observed,d.vco_steps,d.rf_filter,d.rf_lo,d.rf_rx};
    reply[7]=FX_OK;
    for (unsigned i=0;i<sizeof words/sizeof *words;++i,n+=4) ota_wr32(reply+n,words[i]);
    if (fx_u16(p+5)==1) {
        uint32_t extra[]={d.samples|32768u|16384u|8192u|4096u|2048u|512u|256u|128u|60u|(64u*BT_SCALE_PAGE),d.pll_target,d.base_target,d.end_target,d.end_written,
                          d.pll_final,d.base_final,d.end_final,d.guard_head,d.guard_tail,
                          d.rf_status,d.rf_us,d.t34_final};
        _Static_assert(8+sizeof words+sizeof extra+sizeof d.rf<=sizeof reply,"BLE reply size");
        for (unsigned i=0;i<sizeof extra/sizeof *extra;++i,n+=4) ota_wr32(reply+n,extra[i]);
        for (unsigned i=0;i<7;++i,n+=4) ota_wr32(reply+n,d.rf[i]);
    }
    ota_send_msg(FX_REPLY,reply,n);
    return 1;
}
