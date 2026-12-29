// SPDX-License-Identifier: GPL-3.0-only
// Legacy laboratory application. No COMPUTE main, audio graph or store.
#include <stdint.h>
#include "build_id.h"
#include "version.h"
#include "m6_layout.h"
unsigned compute_modern;
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "libc.c"
enum { SLOTS=2, MAX_FRAMES=COMPUTE_PHASE ? 128 : 8 };
#include "iis.h"
#include "fm1_cpu1.h"
#include "probe.h"

static volatile struct { uint32_t magic, pending, failed; } guard;
static uint8_t fx_transfer[0x600] __attribute__((aligned(4)));
static void mute_hardware(void) { gpio_direction_output(9,0); }
static void fm1_fault(const fm1_crash_t *crash) { (void)crash; mute_hardware(); fm1_reboot(); }
static void bare_service(void);
// Select the BSP's bounded 144-byte SysEx reply, without enabling M6 storage.
#define COMPUTE_STOCK 2
#include "update.h"
#include "preset_clock.h"

static const char compatibility[]="COMPUTE|" COMPUTE_VERSION "|Legacy|LIB6|" COMPUTE_LLFX_ABI "|" BUILD_ID;
#if COMPUTE_PHASE
#include "alnk.h"
#else
static uint8_t storage[1024+64] __attribute__((section(".ram_text.probe"),aligned(4)));
static float input[64] __attribute__((aligned(64))), output[64];
static volatile unsigned busy,sink;
static volatile unsigned irq_count,irq_ticks,rx,tx,bad;
static unsigned done,rc,clock_mhz,code_size,changed;
enum { KINDS=12, GROUPS=7, REPS=4 };
typedef struct {
    unsigned code_address,data_address,irq,handler,rx,tx,overlap;
    struct { unsigned timer,ticks,check,irqs,handler; } samples[REPS];
} Row;
static Row rows[GROUPS*KINDS];
static void load_worker(uint32_t n)
{
    busy=1;
    fm1_cpu1_sync();
    sink=probe_kernel(10,n,probe_table,0);
    fm1_cpu1_sync();
    busy=2;
}
static void receive(void *priv,uint8_t *p,int n,uint8_t channel)
{
    (void)priv;
    if (channel!=1 || n!=64 || !p) ++bad;
    ++rx;
}
static void transmit(void *priv,uint8_t *p,int n,uint8_t channel)
{
    (void)priv;
    if (channel!=0 || n!=64 || !p) ++bad;
    ++tx;
}
extern void isr_alnk0(void);
void fm1_alnk0_irq(void)
{
    unsigned t=fm1_ticks();
    iis_irq_handler(0);
    ++irq_count;
    irq_ticks+=fm1_ticks()-t;
}

typedef __typeof__(&probe_kernel) Kernel;
static RAMFN void sample(Row *r,Kernel fn,unsigned kind,const float *p)
{
    r->code_address=(uintptr_t)fn;
    r->data_address=(uintptr_t)p;
    for (unsigned j=0;j<REPS;j++) {
        unsigned irqs=irq_count, elapsed=irq_ticks;
        unsigned t=fm1_ticks(), begin=fm1_ticks();
        unsigned check=fn(kind,512,p,output);
        unsigned end=fm1_ticks();
        if (busy==1) r->overlap|=1u<<j;
        r->samples[j].irqs=irq_count-irqs;
        r->samples[j].handler=irq_ticks-elapsed;
        r->samples[j].timer=begin-t;
        r->samples[j].ticks=end-begin;
        r->samples[j].check=check;
    }
    r->irq=irq_count; r->handler=irq_ticks; r->rx=rx; r->tx=tx;
}

static unsigned sweep(void)
{
    extern const uint8_t _probe_start[],_probe_end[];
    unsigned debug=clock_counters(7);
    clock_mhz=FL_FAR(clock_sample)();
    clock_counters(debug);
    code_size=(uintptr_t)_probe_end-(uintptr_t)_probe_start;
    uint8_t *code=storage+(((uintptr_t)_probe_start-(uintptr_t)storage)&63u);
    if (!code_size || code_size>1024) return 1;
    memcpy(code,_probe_start,code_size);
    dma_sync();
    if (memcmp(code,_probe_start,code_size)) return 2;
    Kernel ram=(Kernel)(code+((uintptr_t)probe_kernel-(uintptr_t)_probe_start));
    memcpy(input,probe_table,sizeof input);
    for (unsigned group=0;group<GROUPS;group++) {
        if (group==4) {
            static struct iis_platform_data pins={
                .channel_in=2,.channel_out=1,.port_sel=IIS_PORTA,
                .data_width=3,.mclk_output=1,.sr_points=16
            };
            requested_bytes=sizeof jl_heap;
            iis_set_enc_data_handler(0,receive,0);
            iis_set_dec_data_handler(0,transmit,0);
            if (iis_open(&pins,0)) return 3;
            if (heap_bytes!=requested_bytes || iis_set_sample_rate(48000,0)) return 4;
            iis_channel_on(3,0);
            unsigned last=alnk_banks(), t=fm1_ticks();
            while (fm1_ticks()-t<16000) changed|=last^alnk_banks();
        }
        if (group==5) {
            alnk_clear_pending_pair();
            fm1_irq_attach(FM1_IRQ_ALNK0,isr_alnk0,3);
            fm1_irq_on();
            unsigned t=fm1_ticks();
            while (fm1_ticks()-t<16000) {}
            if (!rx || !tx) return 5;
        }
        if (group==6) {
            fm1_irq_off();
            fm1_cpu1_bar_build(0x42415245u);
            if (fm1_cpu1_start()) return 6;
            fm1_irq_on();
        }
        Kernel fn=(group==1 || group==3) ? probe_kernel : ram;
        const float *data=(group==2 || group==3) ? probe_table : input;
        for (unsigned k=0;k<KINDS;k++) {
            fm1_wdt_feed();
            if (group==6) {
                busy=0;
                if (!fm1_cpu1_run(load_worker,8192)) return 7;
                unsigned t=fm1_ticks();
                while (!busy && fm1_ticks()-t<24000) fm1_cpu1_sync();
                if (busy!=1) return 8;
            }
            FL_FAR(sample)(&rows[group*KINDS+k],fn,k,data);
            if (group==6 && fm1_cpu1_wait()) return 9;
        }
    }
    return bad ? 10 : 0;
}

#endif
static void measure(void)
{
    fm1_irq_off();
    fm1_irq_mask(FM1_IRQ_TIMER5);
    rc=sweep();
    fm1_irq_off();
    fm1_irq_mask(FM1_IRQ_ALNK0);
    fm1_cpu1_stop();
    fm1_cpu1_on=0;
    if (heap_bytes) {
        iis_channel_off(3,0);
        iis_close(0);
    }
    done=1;
    fm1_irq_unmask(FM1_IRQ_TIMER5);
    fm1_irq_on();
}

// One fixed sweep per boot. Reads never trigger work. Echo command, index
// and token. No memory addresses, executable payloads or clock settings in.
static void bare_service(void)
{
    static uint8_t incoming[OTA_FRAME_MAX],reply[OTA_REPLY_MAX];
    _Static_assert(8+sizeof(Row)<=OTA_REPLY_MAX,"bounded probe reply");
    _Static_assert(8+sizeof compatibility+32<=OTA_REPLY_MAX,"bounded status");
    if (ota_service_into(incoming)!=13 || incoming[2]!=0x69) return;
    const uint8_t *p=incoming+6;
    if (p[0]!='B' || p[1]!=1) return;
    unsigned op=p[2],i=p[3],n=8;
    memcpy(reply,p,6);
    if (op==1 && !done && !compute_modern && flash_ok && !usb.ota_req) measure();
    reply[6]=done; reply[7]=rc;
    if (!op || op==1) {
        unsigned meta[]={flash_ok,compute_modern,clock_mhz,code_size,changed,rx,tx,sink};
        memcpy(reply+n,meta,sizeof meta);
        n+=sizeof meta;
        memcpy(reply+n,compatibility,sizeof compatibility);
        n+=sizeof compatibility;
    } else if (op==2 && done && i<GROUPS*KINDS) {
        memcpy(reply+n,rows+i,sizeof(Row));
        n+=sizeof(Row);
    } else return;
    ota_send_msg(0x6a,reply,n);
}

void fm1_cstart(void)
{
    extern uint32_t _rt_load[],_data_start[],_data_end[],_data_load[],_bss_start[],_bss_end[];
    uint32_t *d,*s;
    fm1_cpu1_stop();
    fm1_time_init();
    fm1_p33_write(0x94u,0);
    fm1_wdt_arm(0x0d);
    mute_hardware();
    fm1_p33_or(FM1_P3_ANA_CON6,0x08u);
    fm1_vdc14_raise(7u);
    fm1_p33_or(FM1_P3_ANA_CON9,0x10u);
    fm1_sysvdd_raise(15u);
    fm1_power_stock();
    fm1_irq_init();
    for (d=_bss_start;d<_bss_end;) *d++=0;
    for (d=_data_start,s=_data_load;d<_data_end;) *d++=*s++;
    for (d=_rt_start,s=_rt_load;d<_rt_end;) *d++=*s++;
    unsigned slot=*(const volatile uint32_t *)0x02000028u;
    if (slot!=0x4f740u && slot!=0x4d740u) fm1_enter_uboot();
    compute_modern=slot==0x4d740u;
    fm1_guard_enable(FM1_GUARD_STACK|FM1_GUARD_WRITE|FM1_GUARD_BUS|FM1_GUARD_PC);
    update_init();
    fm1_irq_enable_all();
    for (;;) {
        fm1_wdt_feed();
        update_service();
    }
}
