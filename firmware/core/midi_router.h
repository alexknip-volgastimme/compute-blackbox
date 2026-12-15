// SPDX-License-Identifier: GPL-3.0-only
// Foreground owns transport ingress/egress. Only CPU0 consumes input cursors
// and publishes DSP output. Workers borrow a snapshot until their job returns.
enum { MIDI_RX=16, MIDI_TX=16, MIDI_IN=1, MIDI_OUT=2, MIDI_SPLIT_TAIL=4,
       MIDI_RESET_ALL=(1u<<LLFX_MIDI_SOURCES)-1 };
_Static_assert(FX_BANKS<=32,"MIDI routing needs an instance bit per bank");
typedef struct {
    LlfxMidiEvent event;
    uint32_t targets, visited;
} MidiInput;
typedef struct {
    LlfxMidiBlock block;
    uint32_t generation, reset_generation, visited;
} MidiJob;
typedef struct {
    LlfxMidiEvent event;
    uint32_t visited, generation, reset_generation;
    uint8_t destination;
} MidiOutput;

// Cursors live in BSS. A slot or job is initialized before publication.
// Place the backing storage outside the executable LLFX arena.
#define MIDI_STORAGE __attribute__((section(".noinit.midi")))
static MidiInput midi_input[MIDI_RX] MIDI_STORAGE;
static MidiOutput midi_output[MIDI_TX] MIDI_STORAGE;
static MidiJob midi_sync_job __attribute__((section(".fx_states")));
static MidiJob midi_wet_job MIDI_STORAGE;
static MidiJob midi_split_job MIDI_STORAGE;
static volatile uint32_t midi_rx_write, midi_tx_write, midi_tx_read, midi_generation, midi_reset_generation;
static uint32_t midi_listeners;
static uint32_t midi_source_floor[LLFX_MIDI_SOURCES];
static unsigned midi_last_reset;
static unsigned midi_rx_overruns, midi_tx_overruns;
static volatile unsigned midi_output_lost;

enum { MIDI_VOICE=8 };
typedef struct {
    LlfxMidiVoice desired, sent[2];
    uint8_t release, reset, slot;
} MidiVoiceState;
static MidiVoiceState midi_voices[FX_BANKS] __attribute__((section(".fx_states")));
static uint8_t midi_voices_ready;
static volatile uint32_t midi_voice_pending, midi_voice_instances;
static volatile uint8_t midi_voice_connected;

// Called with the audio IRQ masked. Keep sent notes until each port has
// accepted its own Note Off, even if the instance bank is immediately reused.
static void midi_voice_clear(uint32_t instances)
{
    for (uint32_t active=instances;active;active&=active-1) {
        unsigned i=__builtin_ctz(active);
        midi_voices[i].desired.velocity=0;
        midi_voices[i].release=3;
        midi_voices[i].reset=1;
    }
    midi_voice_pending|=instances;
}

static void midi_barrier(void) { __asm__ volatile("" ::: "memory"); }

static void midi_port_set(uint8_t *parameters,LlfxMidiBlock *block)
{
    __builtin_memcpy(parameters+LLFX_SNAPSHOT32_PORT_BYTES,&block,sizeof block);
}

// Before the first publication there are no live MIDI voice producers.
static void midi_graph_init(void)
{
    if (!midi_voices_ready) {
        memset(midi_voices,0,sizeof midi_voices);
        for (unsigned i=0;i<FX_BANKS;++i) {
            midi_voices[i].sent[0].bend=8192;
            midi_voices[i].sent[1].bend=8192;
        }
        midi_voices_ready=1;
    }
}

// Keep live cursors and pending Note Offs atomic with route publication.
static __attribute__((noinline,minsize)) void midi_graph_commit(const FxSetup *next,int restart,uint32_t listeners,int changed)
{
    if (changed || restart) {
        uint32_t legacy=midi_listeners&~midi_voice_instances;
        uint32_t previous=midi_voice_instances;
        midi_voice_instances=0;
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *inst=next->slot[i];
            if (inst && (inst->midi_flags&MIDI_VOICE) && (next->enabled&(1u<<i))) {
                midi_voice_instances|=1u<<(inst-fx_instances);
                if (!(previous&(1u<<(inst-fx_instances)))) midi_voices[inst-fx_instances].reset=1;
                midi_voices[inst-fx_instances].slot=i;
            }
        }
        midi_voice_clear(restart ? previous : previous&~midi_voice_instances);
        // A managed voice entering/leaving the graph has its own cleanup.
        // Leave unrelated legacy producers' queued messages and notes intact.
        int reset_legacy=restart || legacy!=(listeners&~midi_voice_instances);
        if (reset_legacy) {
            ++midi_generation;
            if (legacy) midi_output_lost=1;
        }
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *inst=next->slot[i];
            if (inst && inst->midi_flags && (reset_legacy || (inst->midi_flags&MIDI_VOICE))) {
                inst->midi_read=midi_rx_write;
                inst->midi_reset=midi_reset_generation-1;
            }
        }
        midi_last_reset=MIDI_RESET_ALL;
    }
    midi_listeners=listeners;
}

static void midi_job_begin(MidiJob *job,FxInstance *inst,uint32_t frame,unsigned frames,uint8_t *parameters)
{
    LlfxMidiBlock *block=&job->block;
    block->frame=frame;
    block->frames=frames;
    block->count=block->written=block->reset=0;
    if (admission_frame) {
        block->capacity=block->connected=0;
        midi_port_set(parameters,block);
        return;
    }
    block->capacity=inst->midi_flags&MIDI_OUT ? LLFX_MIDI_BLOCK_EVENTS : 0;
    job->generation=midi_generation;
    job->reset_generation=midi_reset_generation;
    job->visited=1u<<(inst-fx_instances);
    if (inst->midi_reset!=job->reset_generation) {
        block->reset=job->reset_generation-inst->midi_reset==1 ? midi_last_reset : MIDI_RESET_ALL;
        inst->midi_reset=job->reset_generation;
    }
    if (inst->midi_flags&MIDI_VOICE) {
        MidiVoiceState *v=&midi_voices[inst-fx_instances];
        block->desired=v->desired;
        block->delivered[0]=v->sent[0];
        block->delivered[1]=v->sent[1];
        block->connected=midi_voice_connected;
        block->voice_reset=v->reset;
        block->slot=v->slot;
        v->reset=0;
    }
    if (inst->midi_flags&MIDI_IN) {
        uint32_t end=midi_rx_write, at=inst->midi_read;
        uint32_t target=1u<<(inst-fx_instances);
        if (end-at>MIDI_RX) {
            ++midi_rx_overruns;
            midi_output_lost=1;
            block->reset=MIDI_RESET_ALL;
            at=end;
        }
        midi_barrier();
        for (;at!=end;++at) {
            const MidiInput *entry=&midi_input[at%MIDI_RX];
            if (!(entry->targets&target)) continue;
            uint32_t floor=midi_source_floor[entry->event.source];
            if (end-floor<=MIDI_RX && (int32_t)(at-floor)<0) continue;
            if ((int32_t)(entry->event.frame-frame)>= (int32_t)frames) break;
            if (block->count==LLFX_MIDI_BLOCK_EVENTS) {
                // A burst does not delay a slice or leave held notes behind.
                ++midi_rx_overruns;
                midi_output_lost=1;
                block->count=0;
                block->reset=MIDI_RESET_ALL;
                at=end;
                break;
            }
            block->input[block->count++]=entry->event;
            job->visited|=entry->visited;
        }
        inst->midi_read=at;
    }
    midi_port_set(parameters,block);
}

static void midi_job_end(const MidiJob *job,const FxInstance *inst)
{
    if (admission_frame) return;
    const LlfxMidiBlock *block=&job->block;
    if (!(inst->midi_flags&MIDI_OUT) || job->generation!=midi_generation ||
        job->reset_generation!=midi_reset_generation) return;
    if (inst->midi_flags&MIDI_VOICE) {
        MidiVoiceState *v=&midi_voices[inst-fx_instances];
        const LlfxMidiVoice *d=&block->desired;
        if (d->note<128 && d->velocity<128 && d->channel<16 && d->ports<4 && d->bend<16384 &&
            memcmp(&v->desired,d,sizeof *d)) {
            v->desired=*d;
            midi_voice_pending|=1u<<(inst-fx_instances);
        }
    }
    for (unsigned i=0;i<block->written && i<LLFX_MIDI_BLOCK_EVENTS;++i) {
        const LlfxMidiOutput *out=&block->output[i];
        if (!out->length || out->length>LLFX_MIDI_MAX_BYTES || out->offset>=block->frames) continue;
        if (midi_tx_write-midi_tx_read>=MIDI_TX) {++midi_tx_overruns; midi_output_lost=1; return;}
        MidiOutput *queued=&midi_output[midi_tx_write%MIDI_TX];
        queued->event.frame=block->frame+out->offset;
        queued->event.source=LLFX_MIDI_MODULE;
        queued->event.port=inst-fx_instances;
        queued->event.length=out->length;
        queued->event.reserved=0;
        memcpy(queued->event.bytes,out->bytes,out->length);
        queued->visited=job->visited;
        queued->generation=job->generation;
        queued->reset_generation=job->reset_generation;
        queued->destination=out->destination;
        midi_barrier();
        ++midi_tx_write;
    }
}

static void midi_job_lost(FxInstance *inst)
{
    if (admission_frame) return;
    inst->midi_reset=midi_reset_generation-2;
    if (inst->midi_flags&MIDI_OUT) midi_output_lost=1;
}
