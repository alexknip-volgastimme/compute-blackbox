// SPDX-License-Identifier: GPL-3.0-only
#include "effect_route.h"
#include "raw.h"

int effect_route_bytes(const EffectBranch branches[2], size_t *bytes)
{
    size_t needed = 0;
    for (unsigned b = 0; b < 2; ++b) {
        const EffectBranch *branch = &branches[b];
        if (!branch->gain) continue;
        if (branch->gain > EFFECT_UNITY || (branch->count && !branch->slots)) return 0;
        for (unsigned i = 0; i < branch->count; ++i) {
            const EffectSlot *slot = &branch->slots[i];
            if (!slot->enabled) continue;
            if (!slot->instance.process || needed > SIZE_MAX - sizeof(EffectInstance)) return 0;
            needed += sizeof(EffectInstance);
        }
    }
#if COMPUTE_M7
    if (needed>16*sizeof(EffectInstance)) return 0;
#endif
    if (needed && branches[0].gain && branches[1].gain) {
        size_t block = EFFECT_FRAMES * SLOTS * sizeof(int32_t);
        if (needed > SIZE_MAX - block) return 0;
        needed += block;
    }
    *bytes = needed;
    return 1;
}

int effect_route_prepare(EffectRoute *route, const EffectBranch branches[2],
                         void *storage, size_t bytes)
{
    size_t needed;
    if (!effect_route_bytes(branches, &needed) || needed > bytes) return 0;
    if (needed && (!storage || (uintptr_t)storage % _Alignof(EffectInstance))) return 0;

    EffectInstance *active = storage;
    EffectRoute next = {.active = active};
    for (unsigned b = 0; b < 2; ++b) {
        const EffectBranch *branch = &branches[b];
        next.gain[b] = branch->gain;
        if (!branch->gain) continue;
        for (unsigned i = 0; i < branch->count; ++i)
            if (branch->slots[i].enabled) active[next.count++] = branch->slots[i].instance;
        if (b == 0) next.split = next.count;
    }
    if (next.count && next.gain[0] && next.gain[1])
        next.scratch = (int32_t *)(active + next.count);
#if COMPUTE_M7
    next.target=next.position=32768;
#endif
    *route = next;
    return 1;
}

static void run_instances(const EffectInstance *active, size_t count, int32_t *block,
                          unsigned frames)
{
    for (size_t i = 0; i < count; ++i)
        active[i].process(active[i].state, block, frames);
}

static int32_t route_sample(int32_t sample)
{
#if COMPUTE_M7
    const int limit = 8 * (1 << 23);
    return sample >= limit ? limit - 1 : sample < -limit ? -limit : sample;
#else
    return audio_clip24(sample);
#endif
}

#if COMPUTE_M7
// Separate from the serial loop. Advance both histories even at the endpoints.
// The 64-bit product also covers opposite rails of the wide internal bus.
static __attribute__((noinline)) void route_parallel_process(EffectRoute *r,int32_t *tx,unsigned frames)
{
    int32_t *b=r->scratch;
    unsigned merge=r->count-r->post;
    run_instances(r->active,r->pre,tx,frames);
    for (unsigned i=0;i<frames*SLOTS;++i) b[i]=tx[i];
    run_instances(r->active+r->pre,r->split-r->pre,tx,frames);
    run_instances(r->active+r->split,merge-r->split,b,frames);
    if (r->align8) {
        int32_t *early=r->delay_b ? b : tx;
        // Keep the existing history warm while another processor declares
        // latency. Resuming alignment must not insert a block of zeros.
        if (r->align_suspended) {
            for (unsigned i=0;i<frames*SLOTS;++i) r->align8[i&15]=early[i];
        } else for (unsigned i=0;i<frames*SLOTS;++i) {
            int32_t sample=early[i];
            early[i]=r->align8[i&15];
            r->align8[i&15]=sample;
        }
    }
    int gain=r->position;
    for (unsigned i=0;i<frames*SLOTS;i+=2) {
        int step=r->target-gain;
        gain+=step>256 ? 256 : step< -256 ? -256 : step;
        for (unsigned j=i;j<i+2;++j) {
            int64_t delta=(int64_t)b[j]-tx[j];
            tx[j]=route_sample(tx[j]+((delta*gain+32768)>>16));
        }
    }
    r->position=gain;
    run_instances(r->active+merge,r->post,tx,frames);
}

void effect_chain_process(EffectRoute *route, const int32_t *input,
                          int32_t *tx, unsigned frames)
{
    // ALNK only supplies quanta of 8 or 16. The published chain is
    // normalized, so serial never needs a second gain pass.
    if (input != tx) {
        for (unsigned i=0; i<frames*SLOTS; i+=4) {
            tx[i]=pcm24(input[i]);
            tx[i+1]=pcm24(input[i+1]);
            tx[i+2]=pcm24(input[i+2]);
            tx[i+3]=pcm24(input[i+3]);
        }
    }
    if (route->scratch) route_parallel_process(route,tx,frames);
    else run_instances(route->active,route->count,tx,frames);
}

#endif

void effect_route_process(EffectRoute *route, const int32_t *input,
                          int32_t *tx, unsigned frames)
{
    unsigned words = frames * SLOTS;
    if (input != tx)
        for (unsigned i = 0; i < words; ++i) tx[i] = pcm24(input[i]);

    int32_t *other = route->scratch;
    if (!other) {
        run_instances(route->active, route->count, tx, frames);
        int gain = (int)(route->gain[0] + route->gain[1]);
        if (gain != EFFECT_UNITY)
            for (unsigned i = 0; i < words; ++i)
                tx[i] = route_sample((int32_t)((int64_t)tx[i] * gain / EFFECT_UNITY));
        return;
    }

#if COMPUTE_M7
    // Prepared firmware routes carry a normalized pair. Keep the general
    // effect_route API for callers preparing independent branch gains.
    if (route->gain[0]==EFFECT_UNITY/2 && route->gain[1]==EFFECT_UNITY/2) {
        route_parallel_process(route,tx,frames);
        return;
    }
#endif
    // Save the common input before the first in-place processor writes to tx.
    for (unsigned i = 0; i < words; ++i) other[i] = tx[i];
    run_instances(route->active, route->split, tx, frames);
    run_instances(route->active + route->split, route->count - route->split, other, frames);
    int a = (int)route->gain[0], b = (int)route->gain[1];
    if (a == EFFECT_UNITY/2 && b == EFFECT_UNITY/2) {
        for (unsigned i=0;i<words;++i) tx[i]=(tx[i]+other[i])/2;
        return;
    }
    for (unsigned i = 0; i < words; ++i) {
        int32_t mix = (int32_t)(((int64_t)tx[i] * a + (int64_t)other[i] * b) / EFFECT_UNITY);
        tx[i] = route_sample(mix);
    }
}
