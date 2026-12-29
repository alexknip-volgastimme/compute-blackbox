// SPDX-License-Identifier: GPL-3.0-only
// CPU0 alone publishes these records. Only ALNK writes the running histogram.
// Foreground reads the large pages after freeze. No pointers on the wire.
enum { HL_ARM=1, HL_RUN, HL_DONE, HL_BINS=128, HL_EVENTS=32, HL_SIGNAL=128 };
enum { HL_BEGIN=1, HL_GRAPH, HL_TRY, HL_RESULT, HL_FIRST, HL_LONG,
       HL_DMA, HL_REFUSED, HL_MISS, HL_FAULT, HL_SCENE, HL_BYPASS,
       HL_MUTED, HL_READY, HL_USB, HL_STOP, HL_EDIT, HL_RESTART };
typedef struct { uint32_t tick; uint16_t code,value; uint32_t detail; } HlEvent;
typedef struct {
    uint32_t start,end,irqs,pairs,frames,sum,low,high,first,free,late,faults,
             signal_ticks,output,dsp,period,changes,service,head,trigger,first_tick,
             shift,blocks,started,stopped,mutes,usb_changes,goal,overhead,prior,have,first_service;
    uint32_t hist[HL_BINS];
    HlEvent events[HL_EVENTS];
    uint32_t trial_ticks[5];
    uint32_t before[16],after[16];
} HlReport;
static HlReport hl;
static volatile unsigned hl_state, hl_cpu1;
static unsigned hl_length,hl_at,hl_fill,hl_last_usb,hl_armed_at;
#if COMPUTE_PROBE
typedef struct { unsigned begin,first,last,dirs,banks,end,exit_tick,pair; } ProbeIRQ;
static union {
    int32_t pcm[2*(HL_SIGNAL+16)];
    ProbeIRQ irq[32];
    float data[128];
} probe_buffer;
#define hl_pcm probe_buffer.pcm
static volatile unsigned probe_trace,probe_valid,probe_busy,probe_sink;
static unsigned probe_slots[4][3];
// One signed split IRQ sample from each epoch. Positive means RX first.
// 0 is coalesced, INT32_MIN is unavailable. Foreground freezes trial rows.
typedef struct {
    int32_t gap;
    uint16_t epoch,frames,causes,result;
    uint32_t peak,window;
} PhaseRow;
static PhaseRow probe_phase[6],probe_real;
static unsigned probe_attempt,probe_late[4];
unsigned probe_reference;
static inline void probe_callback(unsigned dir,unsigned tick,unsigned banks)
{
    if (!probe_trace) return;
    ProbeIRQ *q=probe_buffer.irq+probe_trace-1;
    if (!q->dirs) q->first=tick;
    q->last=tick;
    q->dirs=(q->dirs<<4)|(dir+1);
    q->banks=(q->banks<<4)|banks;
}
#else
static int32_t hl_pcm[2*(HL_SIGNAL+16)];
#endif
static void hl_log(unsigned code,unsigned value,unsigned detail,int anomaly)
{
    if (!hl_state || hl_state==HL_DONE || (hl.trigger && hl.head-hl.trigger>=8)) return;
    HlEvent *e=hl.events+(hl.head++&(HL_EVENTS-1));
    *e=(HlEvent){fm1_ticks(),code,value,detail};
    if (anomaly && !hl.trigger && (hl_state==HL_RUN || code==HL_REFUSED)) hl.trigger=hl.head;
}
static void hl_event(unsigned code,unsigned value,unsigned detail,int anomaly)
{
    if (!hl_state) return;
    fm1_irq_off();
    hl_log(code,value,detail,anomaly);
    fm1_irq_on();
}
static const int32_t *hl_source(unsigned frames)
{
    const int32_t *p=hl_pcm+2*hl_at;
    hl_at+=frames;
    if (hl_at>=hl_length) hl_at-=hl_length;
    return p;
}
static void hl_boundary(unsigned begin,unsigned period,unsigned pair,unsigned fault);
static void hl_request(const uint8_t *p,unsigned n);
static void hl_poll(void);
