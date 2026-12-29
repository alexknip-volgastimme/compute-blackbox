// SPDX-License-Identifier: GPL-3.0-only
#include "split.h"

// A single phased lane shares the mailbox with the ordinary wet lane. CPU0
// owns the queue. Once submitted, the worker's arguments stay immutable until
// done (including when a foreground edit invalidates their generation).
enum { SPL_MAX=128, SPL_RETURNS=9, LIR_MAX=33112, LIR_HEAD_MAX=172+15*132 };
enum { SPL_RESIDENT=1, SPL_FULL_IR=2, SPL_NAM=4 };
typedef struct {
    int32_t input[2][2*SPL_MAX];
    float output[SPL_RETURNS][2*SPL_MAX];
} SplitWork;
typedef struct {
    uint8_t ir[LIR_MAX];
} SplitBuffers;

typedef struct {
    FxInstance *owner, *job_owner;
    SplitBuffers *buffers;
    SplitWork *work;
    uint8_t *ir;
    uint8_t *state;
    uint16_t candidates; // enabled SPL2 slots, in graph order
    uint16_t resident;
    unsigned state_size, ir_generation;
    uint8_t ir_slot, bound, long_on; // Validated SPL modes fit in eight bits.
    unsigned epoch, sequence, offset, head_reset, tail_reset, playing;
    uint8_t capture, write_bank, work_bank;
    unsigned ready_epoch[SPL_RETURNS], ready_block[SPL_RETURNS];
    unsigned work_epoch, work_block, pending, running, phase, phases, block, delay;
    unsigned misses, drops, strikes, peak, due_ticks, offered_at, overruns, late_phases;
    uint32_t first_frame, first_phase;
    uint8_t params[FX_WORKER_PORT_BYTES];
    LlfxTailJob job;
    volatile unsigned done, elapsed, finished;
} SplitLane;
static SplitLane spl __attribute__((section(".fx_states")));

static const uint8_t *split_desc(const FxInstance *i) { return fx_payload(i->image); }
static int split_effect(const FxInstance *i) { return i && fx_phased(i->image); }
static unsigned split_residency(const FxInstance *i)
{
    // The shipped CAB IR v8 head reads the early partitions and the original
    // CRC at resource->bytes-4. Other SPL1 images get the whole LIR1 resource.
    if (i->crc!=0xbdccbc8bu || fx_u32(i->image+8)!=5364 ||
        fx_u32(i->image+12)!=0x43414231 || fx_u32(i->image+16)!=8)
        return SPL_RESIDENT|SPL_FULL_IR;
    return SPL_RESIDENT;
}
static int split_full_ir(void) { return spl.buffers && spl.ir==spl.buffers->ir; }
static unsigned split_ir_head_bytes(unsigned taps)
{
    return 172+132*(((taps<512 ? taps : 512)-1)/32);
}
static void split_compact_ir(uint8_t *ir,unsigned bytes,uint32_t crc)
{
    memcpy(ir+8,&bytes,4);
    memcpy(ir+bytes-4,&crc,4);
}
static void split_reset(void)
{
    if (spl.long_on && spl.owner && (spl.owner->midi_flags&MIDI_SPLIT_TAIL)) midi_job_lost(spl.owner);
    ++spl.epoch;
    spl.write_bank=0;
    spl.sequence=spl.offset=spl.playing=spl.strikes=spl.late_phases=0;
    spl.head_reset=spl.tail_reset=1;
    if (!spl.running) { spl.pending=0; spl.job_owner=0; }
}
static void split_epoch(void)
{
    // A stream discontinuity applies to all heads, including CPU0-only
    // fallbacks. Changing a worker loan alone must not reset a detector.
    if (FX_SPL2) for (unsigned bits=spl.candidates; bits; bits&=bits-1)
        fx_live.slot[__builtin_ctz(bits)]->value[LLFX_RESET]=1;
    split_reset();
}
static void split_tail_epoch(void)
{
    unsigned head_reset=spl.head_reset;
    split_reset();
    spl.head_reset=head_reset;
}
static void split_commit(FxInstance *next,unsigned resident,int restart)
{
    // Bypassed slots still pin scratch RAM. Re-enabling the same IR must
    // not stop audio for another NOR read during a scene change.
    spl.resident=resident;
    if (!resident) {
        spl.bound=0;
        if (!spl.running) { spl.buffers=0; spl.ir=0; }
    }
    if (next && (resident&SPL_FULL_IR) && !split_full_ir() && !fx_exchange(next->image))
        spl.bound=0;
    if (restart || next!=spl.owner) {
        split_reset();
        if (next!=spl.owner) {
            spl.long_on=0;
            spl.peak=spl.due_ticks=0;
        }
        spl.owner=next;
        if (next) {
            spl.phases=split_desc(next)[14];
            spl.block=next->image[60]; spl.delay=next->image[61];
        }
    }
}
static void split_reap(void)
{
    if (!spl.running) return;
    worker_sync();
    if (!spl.done && (worker_online() || worker_busy())) return;
    worker_sync();
    spl.running=0;
    if (spl.elapsed>spl.peak) spl.peak=spl.elapsed;
    if (spl.work_epoch==spl.epoch && spl.done) {
        if (spl.finished-spl.offered_at>spl.due_ticks) {
            ++spl.overruns;
            ++spl.late_phases;
        } else spl.late_phases=0;
        spl.phase=spl.job.end;
        if (spl.phase<spl.phases) return;
        if (spl.job_owner->midi_flags&MIDI_SPLIT_TAIL) {
            if (spl.finished-spl.offered_at<=spl.due_ticks && (int32_t)(spl.sequence-spl.work_block-spl.delay)<=0)
                midi_job_end(&midi_split_job,spl.job_owner);
            else midi_job_lost(spl.job_owner);
        }
        // The playback decision is latched at offset zero. Never mark
        // a result ready after that boundary, even partway into a block.
        unsigned age=spl.sequence-spl.work_block;
        if (age<spl.delay || (age==spl.delay && !spl.offset)) {
            unsigned bank=spl.work_bank;
            spl.ready_epoch[bank]=spl.epoch;
            spl.ready_block[bank]=spl.work_block;
        }
    } else if (spl.work_epoch==spl.epoch && (spl.job_owner->midi_flags&MIDI_SPLIT_TAIL))
        midi_job_lost(spl.job_owner);
    spl.pending=0; spl.job_owner=0;
}
// Foreground, IRQs excluded. Submitted jobs pin both buffers through completion.
static __attribute__((noinline,minsize)) void split_collect(void)
{
    split_reap();
    if (spl.running) return;
    if (!spl.resident) { spl.buffers=0; spl.ir=0; }
    if (spl.long_on) return;
    spl.state=0;
    spl.state_size=0;
    spl.work=0;
}

static int split_offer(unsigned quantum, int with_wet)
{
    split_reap();
    if (!spl.pending || spl.running || !spl.long_on || !worker_online()) return 0;
    // After an epoch change the first wet boundary may fall partway into a
    // CAB block. Cover that initial offset in the first job so the final
    // phase can finish before the next capture replaces this descriptor.
    unsigned span=quantum;
    if (with_wet && !spl.phase && spl.offset<quantum) span+=spl.offset;
    unsigned n=(span*spl.phases+spl.block-1)/spl.block;
    spl.job.begin=spl.phase;
    spl.job.end=spl.phase+n<spl.phases ? spl.phase+n : spl.phases;
    spl.running=1; spl.done=0;
    spl.offered_at=fm1_ticks();
    spl.due_ticks=quantum*FM1_TICKS_PER_US*1000/48;
    worker_sync();
    return 1;
}
static void split_render(uint32_t unused)
{
    (void)unused;
    unsigned start=fm1_ticks();
#if FX_HARDWARE_FFT
    wet_fft_split_prepare(spl.job_owner->image,spl.params);
#endif
    spl.job_owner->tail(spl.state,&spl.job);
    spl.finished=fm1_ticks();
    spl.elapsed=spl.finished-start;
    worker_sync();
    spl.done=1;
    worker_sync();
}
static void split_solo(unsigned frames)
{
    if (!spl.long_on || !spl.pending || worker_busy()) return;
    unsigned quantum=(spl.block+spl.phases-1)/spl.phases;
    if (frames>quantum) quantum=frames;
    if (spl.phase && spl.offset*spl.phases/spl.block < spl.phase) return;
    if (!split_offer(quantum,0)) return;
    if (!worker_submit(split_render,0)) spl.running=0;
}
static void split_process(FxInstance *inst,int32_t *pcm,unsigned frames)
{
    const uint8_t *d=split_desc(inst);
    int exchange=fx_exchange(inst->image);
    if (exchange) {
        // A foreground edit can land before the next service pass. Cut
        // immediately, even in the middle of a capture or playback block.
        if (spl.owner==inst && spl.long_on && spl.long_on!=fx_get(inst,d[13])) {
            split_tail_epoch();
            spl.long_on=0;
        }
    } else if (spl.owner!=inst || !spl.bound || spl.ir_slot!=fx_get(inst,d[12])) return;
    int attached=spl.owner==inst && spl.long_on;
    if (attached) split_reap();
    unsigned block=spl.block;
    uint32_t frame=clock_frame;
    const int32_t *raw=raw_input_slice && fx_raw_input_requested(inst->image) ? raw_input_slice : NULL;
    while (frames) {
        unsigned n=exchange && !attached ? frames : block-spl.offset;
        if (n>frames) n=frames;
        unsigned seq=spl.sequence, source=seq-spl.delay;
        // Move the D+1 ring independently of the wrapping frame sequence.
        unsigned bank=spl.write_bank==spl.delay ? 0 : spl.write_bank+1;
        if (!spl.offset && attached) {
            if (inst->image[33]==3 || (inst->midi_flags&MIDI_SPLIT_TAIL)) {
                spl.first_frame=frame;
                spl.first_phase=clock_phase;
            }
            spl.playing=spl.ready_epoch[bank]==spl.epoch && spl.ready_block[bank]==source;
#if COMPUTE_HARDLAB
            if (seq>=spl.delay && !spl.playing) hl_log(HL_MISS,2,spl.misses+1,1);
#endif
            if (seq>=spl.delay && !spl.playing) { ++spl.misses; ++spl.strikes; }
            else if (spl.playing) spl.strikes=0;
        }
        const float *ret=0;
        LlfxCapture capture={0,spl.offset};
        int32_t *input=NULL;
        uint8_t *replies=NULL;
        const void *resource=NULL;
        if (exchange && attached) {
            unsigned stride=split_stride(inst->image,d);
            uint8_t *base=spl.state+split_history(d);
            uint8_t *send=base+spl.capture*stride;
            if (d[12]&127) capture.send=send;
            if (!(d[12]&128)) input=(int32_t *)(send+16*(d[12]&127));
            replies=base+2*stride;
            if (spl.playing) ret=(const float *)(replies+bank*16*d[15]);
            resource=&capture;
        } else if (!exchange) {
            resource=spl.ir;
            if (attached) {
                input=spl.work->input[spl.capture];
                if (spl.playing) ret=spl.work->output[bank]+2*spl.offset;
            }
        }
        if (input) memcpy(input+2*spl.offset,pcm,2*n*sizeof *pcm);
        if (raw) {
            const int32_t *slice=raw+2*(frame-clock_frame);
            __builtin_memcpy(inst->value+(fx_wide(inst->image) ? LLFX_SNAPSHOT32_RAW+fx_service_shift(inst->image) : LLFX_RAW_INPUT_OFFSET),&slice,sizeof slice);
        }
        LlfxHeadContext ctx={inst->value,resource,d+16+fx_u16(inst->image+28),ret,
                             exchange ? inst->value[LLFX_RESET] : spl.head_reset};
        if (inst->midi_flags && !(inst->midi_flags&MIDI_SPLIT_TAIL)) {
            midi_job_begin(&midi_sync_job,inst,frame,n,inst->value);
            inst->head(inst->state,&ctx,pcm,n);
            midi_job_end(&midi_sync_job,inst);
            midi_port_set(inst->value+fx_service_shift(inst->image),NULL);
        } else inst->head(inst->state,&ctx,pcm,n);
        if (exchange) {
            inst->value[LLFX_RESET]=0;
            if (!attached) return;
        }
        frame+=n;
        spl.head_reset=0;
        pcm+=2*n; frames-=n;
        spl.offset+=n;
        if (spl.offset!=block) continue;
        spl.offset=0; ++spl.sequence;
        if (!spl.long_on) continue;
        unsigned write=spl.write_bank;
        spl.write_bank=bank;
        if (spl.pending) {
            ++spl.drops;
            spl.tail_reset=1;
            if (inst->midi_flags&MIDI_SPLIT_TAIL) midi_job_lost(inst);
            continue;
        }
        bank=spl.work_bank=write;
        spl.ready_epoch[bank]=0;
        memcpy(spl.params,inst->value,fx_worker_port_bytes(inst->image));
        if (inst->image[33]==3) {
            memcpy(spl.params+LLFX_AUDIO_FRAME,&spl.first_frame,4);
            memcpy(spl.params+LLFX_BEAT_PHASE,&spl.first_phase,4);
        }
        if (inst->midi_flags&MIDI_SPLIT_TAIL) {
            if (spl.tail_reset) inst->midi_reset=midi_reset_generation-2;
            midi_job_begin(&midi_split_job,inst,spl.first_frame,block,spl.params);
        }
        float *output=exchange ? (float *)(replies+bank*16*d[15]) : spl.work->output[bank];
        spl.job=(LlfxTailJob){spl.params,exchange ? capture.send : resource,ctx.constants,
                              input,output,0,0,spl.tail_reset};
        spl.capture^=1;
        spl.phase=spl.tail_reset=0;
        spl.work_block=seq; spl.work_epoch=spl.epoch;
        spl.job_owner=inst; spl.pending=1;
    }
}
