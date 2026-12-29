// SPDX-License-Identifier: GPL-3.0-only
// One page per capture. GPIO9 stays low, every TX word is zero throughout.
// No USB service while observing bank edges or dispatching test interrupts.
enum { RUNS=32, PAIRS=12, GROUPS=RUNS, KINDS=3 };
typedef struct { unsigned word[32]; } Row;
static Row rows[GROUPS*KINDS];
static volatile unsigned rx,tx,at,errors;
static unsigned done,rc,clock_mhz,code_size,changed,sink;
static volatile unsigned *trace;
static unsigned words;
static void check_bank(unsigned dir,uint8_t *p,int n,uint8_t channel)
{
    unsigned banks=alnk_banks();
    unsigned active=(banks>>dir)&1;
    int32_t *free=jl_heap+(dir ? 0 : 2*words)+(1-active)*words;
    if (channel==dir || p!=(uint8_t *)free || n!=(int)(words*4)) ++errors;
    if (dir) ++tx; else ++rx;
}
static void receive(void *priv,uint8_t *p,int n,uint8_t channel)
{
    (void)priv;
    check_bank(0,p,n,channel);
}
static void transmit(void *priv,uint8_t *p,int n,uint8_t channel)
{
    (void)priv;
    check_bank(1,p,n,channel);
}
extern void isr_alnk0(void);
void fm1_alnk0_irq(void)
{
    unsigned t=fm1_ticks(), pending=*(volatile uint8_t *)0x12e08u>>4;
    unsigned nr=rx,nt=tx;
    iis_irq_handler(0);
    unsigned end=fm1_ticks(),i=at;
    if (i<PAIRS) {
        trace[i*2]=t;
        trace[i*2+1]=(end-t)<<8 | (pending&3)<<4 | ((rx!=nr)<<1) | (tx!=nt);
        at=i+1;
    }
}

static RAMFN void edges(unsigned *out,unsigned period)
{
    unsigned a=0,b=0,start=fm1_ticks(),last=alnk_banks(),prev=start;
    unsigned worst=0,near=0;
    while (a<PAIRS || b<PAIRS) {
        unsigned banks=alnk_banks(), now=fm1_ticks();
        if (now-prev>worst) worst=now-prev;
        prev=now;
        if (now-start>period*(PAIRS+2)) break;
        unsigned diff=banks^last;
        if (!diff) continue;
        last=banks;
        if (diff==3) ++near;
        if ((diff&1) && a<PAIRS) out[a++]=now;
        if ((diff&2) && b<PAIRS) out[PAIRS+b++]=now;
    }
    out[24]=a;
    out[25]=b;
    out[26]=worst;
    out[27]=near;
}

static volatile unsigned load_ready;
static void other_core(uint32_t duration)
{
    unsigned t=fm1_ticks(),x=1;
    load_ready=1;
    fm1_cpu1_sync();
    while (fm1_ticks()-t<duration) x=(x*33+17)^(x>>7);
    sink=x;
}

static unsigned one_run(unsigned id,unsigned frames,unsigned method,unsigned load)
{
    static struct iis_platform_data pins={
        .channel_in=2,.channel_out=1,.port_sel=IIS_PORTA,.data_width=3,.mclk_output=1
    };
    unsigned *first=rows[id*3].word,*irq=rows[id*3+1].word,*last=rows[id*3+2].word;
    first[28]=frames;
    first[29]=method;
    first[30]=load;
    unsigned period=frames*500;
    words=2*frames;
    pins.sr_points=words;
    requested_bytes=4*words*4;
    iis_set_enc_data_handler(0,receive,0);
    iis_set_dec_data_handler(0,transmit,0);
    if (iis_open(&pins,0)) return 3;
    if (heap_bytes!=requested_bytes || iis_set_sample_rate(48000,0)) return 4;
    fm1_irq_off();
    volatile uint16_t *con=(volatile uint16_t *)0x12e00u;
    unsigned start=fm1_ticks();
    if (method==0) iis_channel_on(3,0);
    else if (method==1 || method>=5) {
        if (!alnk_start_pair()) return 5;
    } else if (method==2) {
        // Prepare both nibbles while the peripheral itself is stopped.
        con[0]&=~0x800u;
        dma_sync();
        iis_channel_on(3,0);
        con[0]|=0x800u;
        dma_sync();
    } else {
        unsigned mask=method==3 ? 1 : 2;
        iis_channel_on(mask,0);
        unsigned begin=fm1_ticks();
        while (fm1_ticks()-begin<1000) {}
        iis_channel_on(3^mask,0);
    }
    first[31]=fm1_ticks()-start;
    if ((con[2]&0x11)!=0x11) return 6;
    FL_FAR(edges)(first,period);
    if (load) {
        load_ready=0;
        if (!fm1_cpu1_run(other_core,period*(PAIRS+3))) return 7;
        unsigned t=fm1_ticks();
        while (!load_ready && fm1_ticks()-t<24000) fm1_cpu1_sync();
        if (!load_ready) return 8;
    }
    at=0;
    trace=irq;
    unsigned nr=rx,nt=tx;
    alnk_clear_pending_pair();
    fm1_irq_attach(FM1_IRQ_ALNK0,isr_alnk0,3);
    start=fm1_ticks();
    fm1_irq_on();
    while (at<PAIRS && fm1_ticks()-start<period*(PAIRS+3)) {}
    fm1_irq_off();
    fm1_irq_mask(FM1_IRQ_ALNK0);
    irq[24]=at;
    irq[25]=rx-nr;
    irq[26]=tx-nt;
    irq[27]=errors;
    if (load && fm1_cpu1_wait()) return 9;
    if (method>=5 && id==3) {
        // Bracket half a second on the same uninterrupted clock.
        for (unsigned i=0;i<50;i++) {
            unsigned t=fm1_ticks();
            fm1_wdt_feed();
            while (fm1_ticks()-t<240000) {}
        }
    }
    FL_FAR(edges)(last,period);
    if (method>=5) {
        unsigned t=fm1_ticks(), delay=(id*137)%500;
        while (fm1_ticks()-t<delay) {}
        if (method==6) {
            unsigned before=alnk_banks();
            while (!((alnk_banks()^before)&2))
                if (fm1_ticks()-t>period*2) return 13;
            t=fm1_ticks();
            while (fm1_ticks()-t<100) {}
        }
        con[2]&=~0x11u;
        dma_sync();
        if (con[2]&0x11) return 12;
    }
    iis_channel_off(3,0);
    iis_close(0);
    if (heap_bytes) return 10;
    ++changed;
    return 0;
}
static unsigned sweep(void)
{
    unsigned debug=clock_counters(7);
    clock_mhz=FL_FAR(clock_sample)();
    clock_counters(debug);
    // Compare 3 fresh SDK starts, two atomic starts, a gated start and
    // both deliberately delayed orders. Keep the CPU1 runs last.
    static const uint8_t methods[]={0,0,0,1,1,2,3,4};
    static const uint8_t sizes[]={8,16,32};
    for (unsigned i=0;i<RUNS;i++) {
        fm1_wdt_feed();
        if (i==28) {
            fm1_cpu1_bar_build(0x50484153u);
            if (fm1_cpu1_start()) return 11;
        }
        unsigned frames=i<24 ? sizes[i/8] : i<28 ? 128 : i<30 ? 8 : 16;
        unsigned method=i<24 ? methods[i%8] : i<28 ? i%2 : (i&1);
#if COMPUTE_PHASE>=2
        static const uint8_t alternate[]={8,16,32,8,64,128,16,8};
        if (i<28) frames=alternate[i%8];
        method=COMPUTE_PHASE+3;
#endif
        unsigned err=one_run(i,frames,method,i>=28);
        if (err) return err;
    }
    return 0;
}
