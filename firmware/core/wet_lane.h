// SPDX-License-Identifier: GPL-3.0-only
// CPU0 owns all routing and indices. Only the submitted bank and DSP history
// belong to CPU1, until its mailbox publishes completion with a barrier.
enum { WET_BANKS = 3, WET_MAX = 128 };
typedef struct {
    FxInstance *instance;
    LlfxProcess *process;
    void *state;
    unsigned frames, ticks;
    unsigned split;
    volatile unsigned done;
    uint8_t params[FX_WORKER_PORT_BYTES]; // byte 16 requests a discontinuity reset
    int32_t pcm[2*WET_MAX];
#if FX_WET_ENVELOPE
    uint16_t envelope[WET_MAX];
    uint8_t duck, fft;
#endif
} WetBank;
static WetBank wet_banks[WET_BANKS] __attribute__((aligned(32), section(".fx_states")));
#if FX_WET_ENVELOPE
typedef struct {
    float fast, slow, open, open_from;
    unsigned cooldown, remaining;
    uint8_t armed;
} WetDryAttack;
#endif

static struct {
    FxInstance *volatile owner; // pinned through tail playback and final worker completion
    unsigned frames, offset;
    uint8_t capture, work, play, inflight, playable, sent;
    uint8_t tail_params[FX_WORKER_PORT_BYTES];
    uint8_t dry_field, wet_field; // one-based, zero for additive wet-only modules
    LlfxLevels levels;
#if FX_WET_ENVELOPE
    float duck, duck_step;
    WetDryAttack dry_attack;
    uint16_t duck_bit; // one-based offset into the worker parameter port
    uint8_t duck_width, duck_target, duck_ramp, fft;
#endif
#if COMPUTE_M7
    uint32_t first_frame, first_phase;
#endif
    unsigned peak_ticks;
    uint8_t active, reset, cut;
    TailLevel tail_gain;
    uint8_t discard;
#if COMPUTE_M7
    uint8_t return_edge;
#endif
    unsigned quiet, sequence, submitted, misses;
} wet;

static void wet_render(uint32_t bank)
{
    WetBank *job = &wet_banks[bank];
    unsigned start = fm1_ticks();
#if FX_WET_ENVELOPE
    LlfxWetPort services={0};
    if (job->duck || job->fft) {
        const LlfxWetPort *port=&services;
        if (job->duck) {
            services.envelope=job->envelope;
        }
#if FX_HARDWARE_FFT
        if (job->fft) {
            services.fft_buffer=job->state;
            services.fft=wet_fft_request;
        }
#endif
        memcpy(job->params+LLFX_WET_PORT_OFFSET+fx_service_shift(job->instance->image),&port,sizeof port);
    }
#endif
    job->process(job->state, job->params, job->pcm, job->frames);
    job->ticks = fm1_ticks()-start;
    worker_sync();
    unsigned shared=job->split;
    (void)shared;
    job->done = 1;
    worker_sync();
#if COMPUTE_M7
    if (shared) split_render(0);
#endif
}

static int wet_enabled(const FxInstance *inst) { return inst && inst->image[35] == 1; }

static FxInstance *wet_requested(const FxSetup *g)
{
    for (unsigned i = 0; i < FX_SLOTS; ++i)
        if ((g->enabled & (1u << i)) && wet_enabled(g->slot[i])) return g->slot[i];
    return 0;
}

static int wet_add(int32_t dry, int32_t echo);
#include "sync_tails.h"

static void wet_cut(void)
{
#if COMPUTE_M7
    wet.return_edge |= wet.playable;
#endif
    wet.active=wet.playable=wet.sent=wet.offset=0;
    wet.cut=wet.reset=1;
    wet.discard=wet.inflight;
    if (!wet.inflight) wet.owner=0;
}

// Do not budget a discarded return. Its in-flight bank remains separately
// reserved by fx_reserved until the worker has acknowledged completion.
static FxInstance *wet_retained(const FxSetup *g)
{
    FxInstance *owner=wet.owner;
    if (!owner || wet.cut || (g->retire && (g->retire & (1u<<(owner-fx_instances))))) return NULL;
    return owner;
}

typedef struct {
    FxInstance *inst;
    unsigned dry, wet;
#if FX_WET_ENVELOPE
    unsigned duck_bit, duck_width, fft;
#endif
} WetChange;
static WetChange wet_change(const FxSetup *g)
{
    WetChange c={.inst=wet_requested(g)};
    if (c.inst) {
        for (unsigned i=0;i<c.inst->image[32];++i) {
            unsigned unit=fx_control(c.inst->image,i).unit;
            if (unit==LLFX_UNIT_DRY) c.dry=i+1;
            if (unit==LLFX_UNIT_WET) c.wet=i+1;
#if FX_WET_ENVELOPE
            if (unit==LLFX_UNIT_DUCK) {
                const uint8_t *d=fx_param(c.inst->image,i);
                c.duck_bit=1+fx_bit(d+20)+8*fx_parameter_offset(c.inst->image);
                c.duck_width=fx_width(d+20);
            }
#endif
        }
#if FX_HARDWARE_FFT
        const uint8_t *meta=fx_metadata(c.inst->image);
        c.fft=meta && (meta[9]&META_REAL_FFT2048);
#endif
    }
    return c;
}

static void wet_publish(const FxSetup *g,const WetChange *c)
{
    FxInstance *inst=c->inst;
    if (wet.owner && !wet.cut && (!wet.active || wet.owner!=inst) &&
        (!wet_retained(g) || !fx_tails_on(wet.owner))) wet_cut();
    if (!inst) {
        if (wet.active) memcpy(wet.tail_params, wet.owner->value, fx_worker_port_bytes(wet.owner->image));
        wet.tail_params[LLFX_FOOT_HELD]=0;
        wet.active = 0;
#if FX_WET_ENVELOPE
        wet.dry_attack=(WetDryAttack){.armed=1};
#endif
        return;
    }
    if (!wet.owner || wet.cut) {
        wet.peak_ticks = 0;
        wet.frames = inst->image[60];
        wet.offset = wet.playable = wet.sent = wet.cut = 0;
        wet.capture = wet.inflight ? (wet.work+1)%WET_BANKS : 0;
        wet.reset = 1;
        wet.dry_field=c->dry;
        wet.wet_field=c->wet;
        wet.levels=(LlfxLevels){0};
#if FX_WET_ENVELOPE
        wet.duck_bit=c->duck_bit;
        wet.duck_width=c->duck_width;
        wet.fft=c->fft;
        wet.duck=0.f;
        wet.duck_target=wet.duck_ramp=0;
        wet.dry_attack=(WetDryAttack){.armed=1};
#endif
        wet.owner = inst;
    }
    wet.active = 1;
    wet.quiet = 0;
    wet.tail_gain = route_level(g,inst);
}

static inline void wet_commit(const FxSetup *g)
{
    WetChange c=wet_change(g);
    wet_publish(g,&c);
}

static int32_t wet_add(int32_t dry, int32_t echo)
{
    int sum=dry+echo;
    return sum>=LLFX_BUS_FS ? LLFX_BUS_FS-1 : sum < -LLFX_BUS_FS ? -LLFX_BUS_FS : sum;
}

#if FX_WET_ENVELOPE
enum { DRY_OPEN_FRAMES=6, DRY_HOLD_FRAMES=480, DRY_RETURN_FRAMES=960,
       DRY_ATTACK_COOLDOWN=480 };

// Key from the physical input before Gate and the chain, including during HOLD.
// Use the SDK onset detector with a 10 ms cooldown for closely spaced strokes.
static inline float wet_dry_open(WetDryAttack *s,const int32_t *raw,unsigned target)
{
    // Bits 24..31 of the I2S words are unspecified.
    int32_t key[2]={pcm24(raw[0]),pcm24(raw[1])};
    if (target && llfx_attack(key,&s->fast,&s->slow,&s->cooldown,&s->armed)) {
        s->armed=0;
        s->cooldown=DRY_ATTACK_COOLDOWN;
        s->open_from=s->open;
        s->remaining=DRY_HOLD_FRAMES+DRY_RETURN_FRAMES;
    }
    if (!s->remaining) return 0.f;
    unsigned remaining=--s->remaining;
    unsigned age=DRY_HOLD_FRAMES+DRY_RETURN_FRAMES-remaining;
    if (age<DRY_OPEN_FRAMES) {
        float t=age*(1.f/DRY_OPEN_FRAMES);
        s->open=s->open_from+(1.f-s->open_from)*t*t*(3.f-2.f*t);
    } else if (remaining>=DRY_RETURN_FRAMES) {
        s->open=1.f;
    } else {
        float t=remaining*(1.f/DRY_RETURN_FRAMES);
        s->open=t*t*(3.f-2.f*t);
    }
    return s->open;
}

static __attribute__((noinline)) void wet_mix_duck(int32_t *pcm,const WetBank *play,unsigned n,unsigned target)
{
    if (target!=wet.duck_target) {
        wet.duck_target=target;
        wet.duck_ramp=LLFX_LEVEL_RAMP;
        wet.duck_step=(target*.01f-wet.duck)*(1.f/LLFX_LEVEL_RAMP);
    }
    const uint16_t *envelope=play->envelope+wet.offset;
    const int32_t *ret=play->pcm+2*wet.offset;
    unsigned playable=wet.playable;
    const int32_t *key=raw_input_slice;
    for (unsigned i=0;i<n;++i) {
        llfx_levels_tick(&wet.levels);
        if (wet.duck_ramp)
            wet.duck=--wet.duck_ramp ? wet.duck+wet.duck_step : wet.duck_target*.01f;
        float open=key ? wet_dry_open(&wet.dry_attack,key+2*i,target) : 0.f;
        float dry=wet.levels.dry;
        float left=pcm[2*i], right=pcm[2*i+1];
        if (playable) {
            dry*=1.f-(wet.duck*(envelope[i]*(1.f/LLFX_ENVELOPE_FULL)))*(1.f-open);
            left=left*dry+ret[2*i]*wet.levels.wet;
            right=right*dry+ret[2*i+1]*wet.levels.wet;
        } else {
            left*=dry;
            right*=dry;
        }
        pcm[2*i]=llfx_bus_sample(left);
        pcm[2*i+1]=llfx_bus_sample(right);
    }
}
#endif

static void wet_insert(FxInstance *inst, int32_t *pcm, unsigned n)
{
    if (inst != wet.owner || !wet.active) return;
#if COMPUTE_M7
    if (!wet.offset && (inst->image[33]==3 || inst->midi_flags)) {
        wet.first_frame=clock_frame;
        wet.first_phase=clock_phase;
    }
#endif
    unsigned at = wet.offset*2;
    memcpy(wet_banks[wet.capture].pcm+at, pcm, n*2*sizeof *pcm);
    if (wet.dry_field) {
        // Capture the unscaled stereo input even when both outputs are muted.
        unsigned wet_value=fx_get(inst,wet.wet_field-1);
        llfx_levels_set(&wet.levels,fx_get(inst,wet.dry_field-1),wet_value);
#if FX_WET_ENVELOPE
        unsigned duck=wet.duck_bit && wet_value ? llfx_bits(inst->value,wet.duck_bit-1,wet.duck_width) : 0;
        if (duck || wet.duck_target || wet.duck_ramp) {
            wet_mix_duck(pcm,&wet_banks[wet.play],n,duck);
            if (!duck && !wet.duck_ramp) wet.dry_attack=(WetDryAttack){.armed=1};
            wet.sent=1;
            return;
        }
#endif
        const int32_t *ret=wet_banks[wet.play].pcm+at;
        for (unsigned i=0;i<2*n;i+=2) {
            llfx_levels_tick(&wet.levels);
            for (unsigned ch=0;ch<2;++ch) {
                float value=pcm[i+ch]*wet.levels.dry;
                if (wet.playable) value+=ret[i+ch]*wet.levels.wet;
                pcm[i+ch]=llfx_bus_sample(value);
            }
        }
    } else if (wet.playable)
        for (unsigned i = 0; i < 2*n; ++i)
            pcm[i] = wet_add(pcm[i], wet_banks[wet.play].pcm[at+i]);
    wet.sent = 1;
}

static void wet_boundary(void)
{
    wet.offset = 0;
    ++wet.sequence;
#if COMPUTE_M7
    unsigned was_playable=wet.playable;
#endif
    wet.playable = 0;
    worker_sync();
    if (wet.inflight && (wet_banks[wet.work].done || (!worker_online() && !worker_busy()))) {
        worker_sync();
        if (wet_banks[wet.work].done && wet_banks[wet.work].ticks > wet.peak_ticks)
            wet.peak_ticks = wet_banks[wet.work].ticks;
        // Only the immediately preceding job can play in the coming window.
        wet.playable = !wet.discard && worker_online() && wet.sequence-wet.submitted == 1;
        wet.discard=0;
#if COMPUTE_M7
        if (wet.active && wet.owner->midi_flags && wet_banks[wet.work].instance==wet.owner) {
            if (wet.playable) midi_job_end(&midi_wet_job,wet.owner);
            else midi_job_lost(wet.owner);
        }
#endif
        wet.play = wet.work;
        wet.inflight = 0;
    }
#if COMPUTE_M7
    wet.return_edge |= was_playable != wet.playable;
#endif
    if (wet.cut) {
        if (!wet.inflight) wet.owner=0;
        return;
    }
    if (!wet.active && !wet.inflight &&
        (!worker_online() || wet.quiet >= 48u*fx_u16(wet.owner->image+62) + 2*wet.frames)) {
        wet.owner = 0;
        budget_changed|=1;
        return;
    }
    WetBank *job = &wet_banks[wet.capture];
    if (!wet.inflight && worker_online()) {
        job->instance = wet.owner;
        job->process = wet.owner->process;
        job->state = wet.owner->state;
        job->frames = wet.frames;
        job->done = 0;
#if FX_WET_ENVELOPE
        job->duck=wet.duck_bit!=0;
        job->fft=wet.fft;
#endif
        memcpy(job->params, wet.active ? wet.owner->value : wet.tail_params, fx_worker_port_bytes(wet.owner->image));
        job->params[LLFX_RESET] = wet.reset;
#if COMPUTE_M7
        if (wet.owner->image[33]==3) {
            memcpy(job->params+LLFX_AUDIO_FRAME,&wet.first_frame,4);
            memcpy(job->params+LLFX_BEAT_PHASE,&wet.first_phase,4);
        }
        if (wet.owner->midi_flags) {
            if (wet.active) {
                if (wet.reset) wet.owner->midi_reset=midi_reset_generation-2;
                midi_job_begin(&midi_wet_job,wet.owner,wet.first_frame,wet.frames,job->params);
            }
            else midi_port_set(job->params+fx_service_shift(wet.owner->image),NULL);
        }
        job->split=split_offer(wet.frames,1);
#endif
        if (worker_submit(wet_render, wet.capture)) {
            wet.submitted = wet.sequence;
            wet.work = wet.capture;
            wet.inflight = 1;
            wet.reset = 0;
            do wet.capture = (wet.capture+1)%WET_BANKS;
            while (wet.capture == wet.work || (wet.playable && wet.capture == wet.play));
            return;
        }
#if COMPUTE_M7
        if (job->split) spl.running=0;
#endif
    }
    // Drop this send. Reuse only the CPU0 capture bank and invalidate old
    // history on the next accepted job, so missed time never replays later.
#if COMPUTE_HARDLAB
    hl_log(HL_MISS,1,wet.misses+1,1);
#endif
    ++wet.misses;
#if COMPUTE_M7
    if (wet.active && wet.owner->midi_flags) midi_job_lost(wet.owner);
#endif
    wet.reset = 1;
    wet.quiet = 0;
}

static int wet_returns_active(void)
{
    return sync_tails.ringing || (wet.owner && !wet.active && wet.playable);
}

static unsigned wet_slice_room(void)
{
    if (!wet.owner) return EFFECT_FRAMES;
    if (wet.frames > WET_MAX || wet.offset >= wet.frames) return 0;
    return wet.frames-wet.offset;
}

// Called once for every slice, including an empty graph. A removed effect
// keeps processing silent input and contributes its tail before tuner/Master.
static const int32_t *wet_finish(const int32_t *dry, int32_t *tx, unsigned n, int guitar)
{
    if (sync_tails.ringing) dry=sync_tail_finish(dry,tx,n,guitar);
    if (wet.owner && !wet.active && !wet.cut && !fx_tails_on(wet.owner)) wet_cut();
#if COMPUTE_M7
    // A worker return changes at the next slice, not at the last sample
    // rendered before its boundary. Reuse the same output correction.
    if (wet.return_edge) {
        if (guitar) scene_arm=1;
        wet.return_edge=0;
    }
#endif
    if (!wet.owner) {
#if COMPUTE_M7
        split_solo(n);
#endif
        return dry;
    }
    if (!wet.sent) {
#if COMPUTE_M7
        if (!wet.offset && (wet.owner->image[33]==3 || wet.owner->midi_flags)) {
            wet.first_frame=clock_frame;
            wet.first_phase=clock_phase;
        }
#endif
        unsigned at = wet.offset*2;
        memset(wet_banks[wet.capture].pcm+at, 0, n*2*sizeof *tx);
        if (wet.playable && !wet.active) {
            unsigned loud = 0;
            TailLevel gains=wet.tail_gain;
            for (unsigned i = 0; i < 2*n; ++i) {
                float branch_gain=gains.q[i&1]*(1.f/16384.f);
                int echo = wet_banks[wet.play].pcm[at+i];
                if (wet.wet_field) {
                    if (!(i & 1)) llfx_levels_tick(&wet.levels);
                    float tail=echo*(wet.levels.wet*branch_gain);
                    loud |= tail>1.f || tail< -1.f;
                    if (guitar) tx[i]=llfx_bus_sample(dry[i]+tail);
                    continue;
                }
                loud |= echo > 1 || echo < -1;
                if (guitar) tx[i] = wet_add(dry[i], gains.q[i&1]==16384 ? echo : (int)(echo*branch_gain));
            }
            if (guitar) dry = tx;
            wet.quiet = loud ? 0 : wet.quiet+n;
        }
    }
    wet.sent = 0;
    wet.offset += n;
    if (wet.offset == wet.frames) wet_boundary();
    return dry;
}
