// SPDX-License-Identifier: GPL-3.0-only
#include "three_band_eq.h"

enum { MASTER_EQ_SLOTS = 3 };
typedef struct {
    ThreeBandControls slot[MASTER_EQ_SLOTS];
    uint8_t selected;
} MasterEqPrefs;
_Static_assert(sizeof(MasterEqPrefs)==16, "Master EQ preferences layout");

static const MasterEqPrefs master_eq_defaults = {
    .slot = {THREE_BAND_DEFAULTS, THREE_BAND_DEFAULTS, THREE_BAND_DEFAULTS}
};
static MasterEqPrefs master_eq_prefs, master_eq_saved;
// These buffers share the fixed DSP descriptor region. Startup explicitly
// initializes them before opening audio.
static ThreeBandEq master_eq __attribute__((section(".fx_states")));
static ThreeBandCoeffs master_eq_prepared[2] __attribute__((section(".fx_states")));
static volatile unsigned master_eq_request;
static unsigned master_eq_applied;

static void master_eq_init(void)
{
    memset(&master_eq,0,sizeof master_eq);
    memset(master_eq_prepared,0,sizeof master_eq_prepared);
}

// TIMER4 allowance for two active stereo cascades and the crossfade.
static unsigned master_eq_budget(unsigned frames)
{
    return (2 + 2*frames) * FM1_TICKS_PER_US;
}

static int master_eq_reserved(void)
{
    return master_eq_prefs.selected || master_eq_request!=master_eq_applied || eq_active(&master_eq);
}

static int master_eq_valid(const MasterEqPrefs *prefs)
{
    if (prefs->selected > MASTER_EQ_SLOTS) return 0;
    for (unsigned i = 0; i < MASTER_EQ_SLOTS; ++i) {
        const ThreeBandControls *p = prefs->slot+i;
        if (p->low > EQ_GAIN_MAX || p->mid > EQ_GAIN_MAX || p->high > EQ_GAIN_MAX ||
            p->freq > EQ_FREQ_MAX || p->q < EQ_Q_MIN || p->q > EQ_Q_MAX) return 0;
    }
    return 1;
}

// Foreground is the only publisher. An IRQ can read the previously published
// bank while all coefficient work and writes to the other bank run with IRQs on.
static void master_eq_publish(void)
{
    unsigned request = master_eq_request;
    ThreeBandCoeffs *next = &master_eq_prepared[(request+1)&1];
    memset(next,0,sizeof *next);
    if (master_eq_prefs.selected)
        eq_prepare(next, &master_eq_prefs.slot[master_eq_prefs.selected-1]);
    if (!memcmp(next, &master_eq_prepared[request&1], sizeof *next)) return;
    __asm__ volatile("" ::: "memory");
    master_eq_request = request+1;
}

static __attribute__((noinline,section(".ram_text.master_eq"))) const int32_t *
master_eq_process(const int32_t *source, int32_t *out, unsigned frames, int packed)
{
    if (master_eq_request != master_eq_applied && !master_eq.left) {
        unsigned request = master_eq_request;
        eq_start(&master_eq, &master_eq_prepared[request&1], EQ_FADE);
        master_eq_applied = request;
    }
    if (!eq_active(&master_eq)) return source;
    for (unsigned i = 0; i < frames; ++i) {
        int32_t left = source[2*i], right = source[2*i+1];
        if (packed) { left = pcm24(left); right = pcm24(right); }
        if (eq_active(&master_eq)) {
            float l = left, r = right;
            eq_stereo(&master_eq, &l, &r);
            // Bound the float conversion and leave 36 dB above PCM24. Even
            // the maximum Master range can scale this signed sample safely.
            const float limit = 536870912.f;
            left = (int32_t)(l > limit ? limit : l < -limit ? -limit : l);
            right = (int32_t)(r > limit ? limit : r < -limit ? -limit : r);
        }
        out[2*i] = left;
        out[2*i+1] = right;
    }
    return out;
}
