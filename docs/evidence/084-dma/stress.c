// SPDX-License-Identifier: GPL-3.0-only
// Register/NOR model. Real loader, native DSP twins. No worker in these seven LLFX.
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdint.h>
#include "llfx.h"
#include <string.h>
static void worker_sync(void) {}
static int worker_online(void) { return 1; }
static const char *worker_unavailable_reason(void) { return "CPU1 offline"; }
static int worker_busy(void) { return 0; }
static int worker_submit(void (*fn)(uint32_t), unsigned arg) { (void)fn; (void)arg; assert(0); }
static int fm1_cpu1_wait(void) { return 0; }
extern LlfxProcess hard, fet, fuzz, quad, pitsch, jvm, cabinet_fx;
static LlfxProcess *const native[]={hard,fet,fuzz,quad,pitsch,jvm,cabinet_fx};
static uint8_t images[7][20000];
static unsigned lengths[7];
static const uint8_t *fx_payload(const uint8_t *);
static LlfxProcess *bind_twin(const uint8_t *p,unsigned n,unsigned entry)
{
    assert(entry<n);
    for (unsigned i=0;i<7;++i)
        if (lengths[i] && fx_payload(images[i])+n+4<=images[i]+lengths[i] &&
            !memcmp(p,fx_payload(images[i]),n)) return native[i];
    assert(0);
}
#define FX_BIND bind_twin
#define FX_POOL_BYTES 65936
#define main unused_suite
#include "adaptive.c"
#undef main

static unsigned transitions[4][4], rises, falls, high_code, high_state;
static void check(unsigned to)
{
    assert(!llp_missing && (unsigned)llp_active==to && active_mode>=0 && irqs && running && !masked);
    assert(fx_live.enabled==llp_edit.enabled[llp_edit.scene]);
    for (unsigned i=0;i<FX_SLOTS;++i) {
        FxInstance *f=fx_live.slot[i];
        if (!f) { assert(!llp_edit.slot[i].id); continue; }
        assert(fx_u32(f->image+12)==llp_edit.slot[i].id);
        unsigned len=fx_u32(f->image+8), state=fx_state_bytes(f->image);
        assert(fx_crc_ok(f->image,len));
        unsigned code_end=f->image+len-_llfx_banks;
        unsigned state_end=f->state+state-fx_state_pool;
        assert(code_end<=FX_POOL_BYTES && state_end<=FX_STATE);
        if (high_code<code_end) high_code=code_end;
        if (high_state<state_end) high_state=state_end;
        for (unsigned j=0;j<i;++j) {
            FxInstance *b=fx_live.slot[j];
            assert(b && (b->state+fx_state_bytes(b->image)<=f->state || f->state+state<=b->state));
        }
    }
}
static void change(unsigned to,unsigned seed)
{
    int from=llp_active;
    unsigned before=dma.mode->frames;
    unsigned rc=llp_apply(to);
    if (rc) fprintf(stderr,"load %d -> %u rc %u stage %u reason %s\n",from,to,rc,recall_diagnostic.stage,adaptive_reason);
    assert(!rc);
    if (from>=0) ++transitions[from][to];
    rises+=before<dma.mode->frames;
    falls+=before>dma.mode->frames;
    irq_input_level=(int[]){0,285000,3200000,-1250000}[seed%4];
    run_periods(1+seed%71);
    adaptive_service();
    check(to);
}
int main(int argc,char **argv)
{
    assert(argc==10 || argc==11);
    memset(nor,0xff,sizeof nor);
    store_supported=1;
    assert(!store_mount());
    for (unsigned i=0;i<7;++i) {
        unsigned n=lengths[i]=read_file(argv[3+i],images[i],sizeof images[i]);
        unsigned rc=fx_validate(images[i],n);
        if (rc) fprintf(stderr,"validate %s rc %u\n",argv[3+i],rc);
        assert(!rc && !store_change(fx_u32(images[i]+12),images[i],n,0));
    }
    assert(!llp_mount() && !fx_publish(&fx_live));
    LlpPreset presets[4];
    for (unsigned i=0;i<4;++i) {
        LlpPreset *p=presets+i;
        if (i<2) {
            unsigned n=read_file(argv[1+i],fx_transfer,sizeof fx_transfer);
            assert(!llp_decode(fx_transfer,n,p));
        } else {
            llp_empty_defaults(p);
            if (i==3) { p->slot[0]=presets[0].slot[0]; p->enabled[0]=1; }
        }
        assert(!llp_import(i,llp_generation,p));
    }
    for (unsigned j=0;j<2;++j) {
        change(j,80);
        for (unsigned i=0;i<FX_SLOTS && fx_live.slot[i];++i) {
            FxInstance *f=fx_live.slot[i];
            printf("%08x v%u state=%u min=%u",fx_u32(f->image+12),fx_u32(f->image+16),
                   fx_state_bytes(f->image),fx_dma_count(f->image,f->value));
            for (unsigned k=0;k<f->image[32];++k) printf(" %.12s=%u",fx_param(f->image,k),fx_get(f,k));
            puts("");
        }
        for (unsigned scene=1;scene<=4;++scene) {
            assert(!llp_scene(scene%4)); run_periods(40); check(j);
        }
    }
    // Inject a NOR read failure, then a one-shot I2S failure. Rollback
    // must keep the original controls, tap history and the bank cursor.
    unsigned cursor=llp_selected;
    fail_read=1;
    assert(llp_apply(0)==FX_IO);
    fail_read=0;
    check(1);
    assert(llp_selected==cursor);
    tap.last=7289;
    tap.started=1;
    fail_warm=1;
    fail_open=1;
    unsigned err=llp_apply(0);
    fprintf(stderr,"injected open rc=%u fail_open=%d stage=%u status=%u recovery=%u active=%d\n",err,fail_open,recall_diagnostic.stage,recall_diagnostic.status,recall_diagnostic.recovery,llp_active);
    assert(err==FX_MODE && !fail_open && recall_diagnostic.stage==3 && recall_diagnostic.recovery==1);
    check(1);
    assert(tap.last==7289 && tap.started && llp_selected==cursor);
    change(0,39);
    puts("PASS injected NOR and I2S failures, original P, tap, cursor, then Q");
    unsigned expected_faults[MODE_COUNT];
    for (unsigned i=0;i<MODE_COUNT;++i) expected_faults[i]=stats[i].faults;
    assert(expected_faults[DMA48_8]); // deliberately rejected bank
    unsigned seed=841;
    // 100 of each ordered pair, then a separate mixed series.
    for (unsigned i=0;i<100;++i)
        for (unsigned j=0;j<4;++j)
            for (unsigned k=0;k<4;++k) { change(j,i); change(k,i+j); }
    for (unsigned i=0;i<1000;++i) {
        seed=1664525u*seed+1013904223u;
        change(seed>>30,seed);
        if (!(i%13)) {
            assert(!llp_scene((seed>>20)&3)); run_periods(38); check(seed>>30);
        }
    }
    for (unsigned i=0;i<4;++i)
        printf("from %u: %u %u %u %u\n",i,transitions[i][0],transitions[i][1],transitions[i][2],transitions[i][3]);
    printf("rises=%u falls=%u max_end(code,state)=%u,%u\n",rises,falls,high_code,high_state);
    if (argc==11) for (unsigned to=0;to<2;++to) {
        change(to,1);
        unsigned seconds=atoi(argv[10]), dma_size=dma.mode->frames;
        unsigned start=stats[active_mode].transfers;
        for (unsigned i=0;i<seconds;++i) {
            irq_input_level=(int[]){220000,0,3200000,-1250000}[i%4];
            run_periods(48000/dma_size);
            adaptive_service();
            assert(dma.mode->frames==dma_size);
            check(to);
        }
        printf("hold %u %u seconds DMA%u blocks=%u\n",to,seconds,dma_size,stats[active_mode].transfers-start);
    }
    if (argc==11 && atoi(argv[10])>0) {
        // The second hold ended on P. Exercise the reported direction
        // after long playback and across multiple timer wraps.
        assert(llp_active==1);
        change(0,39);
        assert(!rises && !falls);
        puts("PASS P to Q after both long holds");
    }
    for (unsigned i=0;i<MODE_COUNT;++i) assert(stats[i].faults==expected_faults[i]);
    return 0;
}
