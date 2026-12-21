// SPDX-License-Identifier: GPL-3.0-only
// CPU0 spillover for synchronous modules that declare a silence window.
// Pin ringing instances even after their slot disappears from the live graph.
static struct {
    volatile uint32_t ringing;
} sync_tails;
// Longest quiet window is 65535 ms * 48 frames, below 2^24.
static struct { unsigned frames:24, level:8; } sync_quiet[FX_BANKS] __attribute__((section(".fx_states")));

static __attribute__((noinline,minsize)) int fx_tails_on(const FxInstance *inst)
{
    unsigned n=inst->image[32];
#if COMPUTE_M7
    if (inst->foot_cc) n-=2;
#endif
    while (n && fx_control(inst->image,n-1).unit>=LLFX_UNIT_SYNC) --n;
    return !n || fx_control(inst->image,n-1).unit!=LLFX_UNIT_TAILS || fx_get(inst,n-1);
}

enum { SYNC_RESET = 1, SYNC_SCRUB = 2 };

#if COMPUTE_M7
// Called with IRQs excluded, before exposing a candidate to ALNK. A retiring
// tail can set SYNC_SCRUB while another inactive instance is being cleared.
static __attribute__((noinline,minsize)) void sync_prepare(const FxSetup *g)
{
    for (;;) {
        FxInstance *inst=NULL;
        for (unsigned i=0;i<FX_SLOTS;++i) {
            FxInstance *candidate=g->slot[i];
            if (!(g->enabled & (1u<<i)) || !candidate) continue;
            uint32_t bit=1u<<(candidate-fx_instances);
            if ((sync_tails.ringing&bit) && !fx_tails_on(candidate)) {
                sync_tails.ringing &= ~bit;
                candidate->value[LLFX_RESET]=SYNC_SCRUB;
            }
            if (candidate->value[LLFX_RESET]==SYNC_SCRUB) {
                inst=candidate;
                break;
            }
        }
        if (!inst) return;
        // Only detached synchronous history is tagged for a foreground scrub.
        // Only explicitly opted-in modules retain the 16-byte control prefix.
        // Never preserve audio history; fresh instances still clear everything.
        unsigned keep=fx_retained_state_bytes(inst->image);
        fm1_irq_on();
        memset(inst->state+keep,0,fx_state_bytes(inst->image)-keep);
        fm1_irq_off();
        if (inst->dynamic_latency) inst->latency_frames=fx_u16(inst->image+36);
        inst->value[LLFX_RESET]=SYNC_RESET;
    }
}
#endif

static uint32_t sync_active(const FxSetup *g)
{
    uint32_t mask=0;
    for (unsigned i=0;i<FX_SLOTS;++i) {
        const FxInstance *inst=g->slot[i];
        if (!(g->enabled & (1u<<i)) || !inst || inst->image[35]) continue;
#if COMPUTE_M7
        if (nam_effect(inst)) continue;
#endif
        mask |= 1u<<(inst-fx_instances);
    }
    return mask;
}

// Foreground owns slot membership and tail controls. The audio IRQ can
// retire an existing tail at any time, so never snapshot ringing here.
typedef struct { uint32_t active, leaving, spill; } SyncChange;

static SyncChange sync_change(const FxSetup *next)
{
    SyncChange c={.active=sync_active(next)};
    c.leaving=sync_active(&fx_live) & ~c.active;
    for (uint32_t bits=c.leaving;bits;bits&=bits-1) {
        unsigned i=__builtin_ctz(bits);
        if (fx_u16(fx_instances[i].image+62) && fx_tails_on(fx_instances+i)) c.spill |= 1u<<i;
    }
    return c;
}

static uint32_t sync_remaining(const FxSetup *next, const SyncChange *c)
{
    return ((sync_tails.ringing & ~c->active) | c->spill) & ~next->retire;
}

static uint32_t sync_tail_plan(const FxSetup *next)
{
    SyncChange c=sync_change(next);
    return sync_remaining(next,&c);
}

static void sync_publish(const FxSetup *next, const SyncChange *c)
{
    uint32_t mask=sync_remaining(next,c);
    for (uint32_t bits=c->leaving;bits;bits&=bits-1) {
        unsigned i=__builtin_ctz(bits), bit=1u<<i;
        if (!(mask & bit)) {
            fx_instances[i].value[LLFX_RESET]=SYNC_SCRUB;
            continue;
        }
        sync_quiet[i].frames=0;
        sync_quiet[i].level=route_level(&fx_live,fx_instances+i);
    }
    sync_tails.ringing=mask;
}

static inline void sync_tail_commit(const FxSetup *next)
{
    SyncChange c=sync_change(next);
    sync_publish(next,&c);
}

static const int32_t *sync_tail_finish(const int32_t *dry,int32_t *tx,unsigned n,int guitar)
{
    for (uint32_t bits=sync_tails.ringing;bits;bits&=bits-1) {
        unsigned i=__builtin_ctz(bits), bit=1u<<i;
        FxInstance *inst=fx_instances+i;
        if (fx_tails_on(inst)) {
            int32_t echo[EFFECT_FRAMES*2];
            memset(echo,0,2*n*sizeof *echo);
#if COMPUTE_M7
            if (inst->image[33]==3) {
                uint32_t first=clock_frame, phase=clock_phase;
                memcpy(inst->value+LLFX_AUDIO_FRAME,&first,4);
                memcpy(inst->value+LLFX_BEAT_PHASE,&phase,4);
            }
#endif
#if COMPUTE_M7
            fx_sync_process(inst,echo,n);
#else
            inst->process(inst->state,inst->value,echo,n);
#endif
            unsigned loud=0;
            float gain=sync_quiet[i].level*.01f;
            for (unsigned j=0;j<2*n;++j) {
                int sample=sync_quiet[i].level==100 ? echo[j] : (int)(echo[j]*gain);
                loud |= echo[j]>1 || echo[j]< -1;
                if (guitar) tx[j]=wet_add(dry[j],sample);
            }
            if (guitar) dry=tx;
            sync_quiet[i].frames=loud ? 0 : sync_quiet[i].frames+n;
            if (sync_quiet[i].frames<48u*fx_u16(inst->image+62)) continue;
        }
#if COMPUTE_M7
        // A muted restart can already reference the tail from its candidate
        // route. Keep the history owned until that transaction commits.
        if (adaptive_busy) continue;
#endif
        inst->value[LLFX_RESET]=SYNC_SCRUB;
        sync_tails.ringing &= ~bit;
        budget_changed|=1; // attribute subsequent measurements to the remaining graph
    }
    return dry;
}
