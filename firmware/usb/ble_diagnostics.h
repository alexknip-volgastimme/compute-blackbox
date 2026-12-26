// SPDX-License-Identifier: GPL-3.0-only
#if DMA_EVIDENCE
typedef struct {
    DmaEvent event;
    __typeof__(dma_check) check;
    uint32_t key, peak, misses, wait_ticks;
    uint16_t slots, services, mhz;
    uint8_t frames, requested, pending, backoff, override, minimum, limit, eq;
    uint8_t qualified, failed, budget, faults, cpu, stable;
} DmaSnapshot;
_Static_assert(sizeof(DmaSnapshot)==136,"DMA snapshot layout");

static __attribute__((noinline,minsize,section(".xip_cold"))) void dma_snapshot(DmaSnapshot *s)
{
    // The event and recovery decisions have a single foreground publisher.
    s->event=dma_event;
    s->check=dma_check;
    s->requested=dma_recovery.requested;
    s->backoff=dma_recovery.backoff;
    s->override=latency_override | ((fixed_mode+1)<<4);
    s->minimum=dma_recovery.llfx_minimum;
    s->limit=dsp_limit;
    s->eq=master_eq_prefs.selected;
    s->cpu=cpu0_percent;
    s->frames=dma_frames(active_mode);
    s->slots=fx_live.enabled;
    s->services=adaptive_services;
    s->mhz=clock_domain;
    fm1_irq_off();
    s->pending=dma_recovery.pending | (topology_check_pending<<1) |
        ((budget_changed || !observing)<<2) | (!!strikes<<3) | (adaptive_pending<<4);
    uint32_t wait=TOPOLOGY_SETTLE_TICKS<<(topology_check_pending ? 0 : s->backoff);
    uint32_t elapsed=fm1_ticks()-(topology_check_pending ? topology_edited_at : dma_recovery.since);
    s->wait_ticks=(s->pending&3) && elapsed<wait ? wait-elapsed : 0;
    s->peak=dma_recovery.peak;
    s->misses=runtime_deadline_misses;
    s->stable=dma_recovery.stable;
    s->key=dma_current_key();
    s->qualified=observing ? observing->qualified : 0;
    s->failed=observing ? observing->probe_failed : 0;
    s->budget=observing ? observing->budget : 0;
    s->faults=observing ? observing->faults : 0;
    fm1_irq_on();
}
#endif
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
#if DMA_EVIDENCE
        DmaSnapshot adaptive;
#endif
        BtRunDiagnostic run;
        BtLinkDiagnostic links[2];
        BtTrace live, prior;
        BtCrash crash;
        BtRollback boot;
        BtCpu cpu, previous_cpu;
        uint32_t state[2+EX_SLOTS]; // overflow and frozen slot order
        uint32_t legacy[33];
        // Each NOINIT slot is append-only until reboot. Freeze its committed
        // prefix length, not another six register frames and two peer dumps.
        uint8_t stage[EX_SLOTS], peer[2];
    } report __attribute__((section(".ble.report")));
    static uint32_t recall_snapshot[21] __attribute__((section(".ble.report")));
#if DMA_EVIDENCE
    // CPU0-only op 58 cursor. No radio DMA, no overlap with the ring.
    static DmaHistoryView history
#if !COMPUTE_LIB6
        __attribute__((section(".ble.report")))
#endif
        ;
#endif
    static uint32_t token;
    _Static_assert(sizeof(ExceptionEntry)==45*4 && sizeof(ExceptionPeer)==29*4,"crash wire layout");
    unsigned page_id=fx_u16(p+5);
    if (page_id>=2) {
        reply[7]=FX_ORDER;
        if (fx_u32(p+1)==token) {
            const void *data;
            unsigned size;
#define PAGE(id,field) case id: data=&(field); size=sizeof(field); break
            _Static_assert(EX_SLOTS==6 && sizeof(BtRunDiagnostic)==128 && sizeof(BtDiscovery)==166,
                           "USB diagnostic page layout");
            _Static_assert(__builtin_offsetof(BtDiscovery,proc)==102 && sizeof(BtAttRecord)==10,
                           "BLE discovery wire layout");
            switch (page_id) {
            PAGE(2,report.run);
            PAGE(3,report.live);
            PAGE(4,report.cpu);
            PAGE(5,report.crash);
            PAGE(6,report.prior);
            PAGE(7,report.previous_cpu);
            PAGE(8,report.boot);
            PAGE(9,report.state);
            case 22: case 23: {
                unsigned c=page_id-22;
                size=sizeof(ExceptionPeer);
                data=report.peer[c] ? (const void *)&exception_log.peer[c] : NULL;
                break;
            }
            PAGE(24,report.legacy);
            case 25: data=BUILD_ID; size=sizeof BUILD_ID-1; break;
#if COMPUTE_SCALE_TRACE
            PAGE(26,report.scale);
#endif
            PAGE(27,report.dma);
            PAGE(28,report.timing);
            PAGE(29,report.links);
            PAGE(30,recall_snapshot);
            case 31: data=&bt_discovery_copy; size=__builtin_offsetof(BtDiscovery,proc); break;
            PAGE(32,bt_discovery_copy.proc);
            PAGE(33,bt_discovery_copy.controller);
            PAGE(34,bt_discovery_copy.window);
#if DMA_EVIDENCE
            PAGE(35,report.adaptive);
            case DMA_LOG_PAGE ... DMA_LOG_PAGE+DMA_LOG_SIZE-1:
                data=dma_history_page(&history,page_id-DMA_LOG_PAGE);
                if (!data) {
                    ota_send_msg(FX_REPLY,reply,n); // FX_ORDER, restart from page 1
                    return 1;
                }
                size=sizeof(DmaEntry);
                break;
#endif
            default: {
                // Publication order is order, stage 1, frame, stage 2, bus,
                // stage 3. Never expose bytes beyond the frozen stage.
                unsigned slot=(page_id-10)/2, off=(page_id&1)*128;
                if (slot>=EX_SLOTS) return 0;
                unsigned stage=report.stage[slot];
                unsigned end=stage==3 ? sizeof(ExceptionEntry) :
                    stage==2 ? __builtin_offsetof(ExceptionEntry,bus) :
                    stage==1 ? __builtin_offsetof(ExceptionEntry,frame) : 0;
                const volatile ExceptionEntry *e=&exception_log.core[slot/EX_PER_CORE][slot%EX_PER_CORE];
                size=off ? sizeof *e-128 : 128;
                memset(reply+n,0,size);
                unsigned skip=off ? 0 : 8;
                if (end>off+skip)
                    memcpy(reply+n+skip,(const uint8_t *)e+off+skip,
                           (end-off<size ? end-off : size)-skip);
                if (!off) {
                    ota_wr32(reply+n,report.state[2+slot]);
                    ota_wr32(reply+n+4,stage);
                }
                data=reply+n;
                break;
            }
            }
#undef PAGE
            if (size>sizeof reply-8) return 0;
            if (!data) memset(reply+n,0,size);
            else if (data!=reply+n) memcpy(reply+n,data,size);
            n+=size;
            reply[7]=FX_OK;
        }
        ota_send_msg(FX_REPLY,reply,n);
        return 1;
    }
    BtDiagnostic d;
    if (fx_u16(p+5)==1) {
        bt_radio_run_diagnostic(&report.run,&d,&report.live,&report.crash,&report.prior,&report.boot,report.links,&bt_discovery_copy);
        bt_irq_timing_read(&report.timing.irq);
#if DMA_EVIDENCE
        dma_snapshot(&report.adaptive);
        dma_history_begin(&history);
#endif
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
            report.peer[c]=!!exception_log.peer[c].order;
            report.state[c]=exception_log.overflow[c];
            for (unsigned i=0;i<EX_PER_CORE;++i) {
                unsigned slot=c*EX_PER_CORE+i;
                const volatile ExceptionEntry *e=&exception_log.core[c][i];
                report.stage[slot]=e->stage;
                __asm__ volatile("csync" ::: "memory");
                report.state[2+slot]=e->order;
            }
        }
        __asm__ volatile("csync" ::: "memory");
        token=fx_u32(p+1);
    } else bt_radio_diagnostic(&d);
    _Static_assert(sizeof d==128 && __builtin_offsetof(BtDiagnostic,rf)==100,"BLE startup layout");
    reply[7]=FX_OK;
    ota_wr32(reply+n,bt.mode);
    ota_wr32(reply+n+4,bt.failure);
    n+=8;
    if (page_id) {
        d.samples|=((65536u|131072u)*DMA_EVIDENCE)|32768u|16384u|8192u|4096u|2048u|512u|256u|128u|60u|(64u*BT_SCALE_PAGE);
        // Keep the 0.8.1 wire order without allocating two arrays on the stack.
        unsigned t=d.t34_final;
        d.t34_final=d.rf_status;
        d.rf_status=d.rf_us;
        d.rf_us=t;
    }
    unsigned len=page_id ? sizeof d : 12*4;
    memcpy(reply+n,&d,len);
    n+=len;
    ota_send_msg(FX_REPLY,reply,n);
    return 1;
}
