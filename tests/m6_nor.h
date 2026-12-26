// SPDX-License-Identifier: GPL-3.0-only
// Included by the host pedal. Each fault stops the production writer at a NOR
// command, with none, some, or all of the requested bit transitions completed.
#include "../firmware/core/m6_effects.h"
static uint8_t nor[0x100000];
static unsigned mutations, cut_at, fraction, fail_read, fail_read_after;
#if COMPUTE_M7
static int nor_audio_safe(void)
{
    if (active_mode >= 0 || !masked || worker_busy()) return 0;
    if (!running) return !amp;
    if (parked_mode < 0 || dma.silent_banks != 3 || master.gain || master.remaining) return 0;
    for (unsigned i=0; i<2u*settings->sr_points; ++i)
        if (jl_heap[i]) return 0;
    return 1;
}
#define paused nor_audio_safe()
#elif COMPUTE_ADAPTIVE
#define paused (active_mode < 0 && !running && !amp)
#else
static unsigned paused;
static int store_pause_audio(void) { assert(!paused); paused = 1; return BOOT_MODE; }
static int store_resume_audio(int mode) { assert(paused && mode == BOOT_MODE); paused = 0; return 1; }
#endif
static void nor_range(unsigned a, unsigned n)
{
#if COMPUTE_M7
    if (a==PANEL_PREFS_LO) { assert(paused && n<=M6_SECTOR); return; }
    if (a>=LLP_EXT_LO && a<LLP_WORK_HI) { assert(paused && n<=LLP_WORK_HI-a); return; }
    if (a>=LLP_LO && a<LLP_HI) { assert(paused && n<=LLP_HI-a); return; }
#endif
#if COMPUTE_UNIFIED
    if ((a>=0xa4000 && a<0xa5000 && n<=0xa5000-a) ||
        (a>=0xa6000 && a<0xba000 && n<=0xba000-a) ||
        (a>=0xe5000 && a<0xe6000 && n<=0xe6000-a) ||
        (a>=0xbf000 && a<0xdf000 && n<=0xdf000-a) ||
        (a>=0xe7000 && a<0xee000 && n<=0xee000-a) ||
        (a>=0xf0000 && a<0xfd000 && n<=0xfd000-a)) { assert(paused); return; }
#endif
    assert(paused && a >= M6_STORE_LO && a <= M6_STORE_HI && n <= M6_STORE_HI-a);
}
#if COMPUTE_LIB6
static unsigned reads6, bytes6;
#endif
static int store_read(uint32_t a, void *p, unsigned n)
{
#if COMPUTE_LIB6
    ++reads6;
    bytes6+=n;
#endif
    nor_range(a, n);
    if (fail_read || (fail_read_after && !--fail_read_after)) return -1;
    memcpy(p, nor+a, n);
    return 0;
}
#if COMPUTE_LIB6
static unsigned wear[256], prefix_cut;
#endif
static int nor_command(unsigned a, const uint8_t *src, unsigned n)
{
    nor_range(a, n);
    unsigned cut = ++mutations == cut_at;
#if COMPUTE_LIB6
    if (!src) ++wear[a>>12];
    if (src) assert((a&4095)+n<=3840);
    if (cut && prefix_cut && n>prefix_cut) n=prefix_cut;
#endif
    for (unsigned i = 0; i < n; ++i) {
        uint8_t mask = !cut || fraction == 3 ? 255 : fraction == 0 ? 0 :
            fraction == 1 ? (i < n/2 ? 255 : 0) : ((i & 1) ? 0x55 : 0xaa);
        if (src) nor[a+i] &= (uint8_t)(src[i] | ~mask);
        else nor[a+i] |= mask;
    }
    return cut ? -1 : 0;
}
static int store_erase(uint32_t a)
{
    assert(!(a & 4095));
    return nor_command(a, NULL, 4096);
}
static int store_program(uint32_t a, const void *p, unsigned n)
{
    const uint8_t *src = p;
    while (n) {
        unsigned part = 256 - (a & 255);
        if (part > n) part = n;
        if (nor_command(a, src, part)) return -1;
        a += part;
        src += part;
        n -= part;
    }
    return 0;
}

#if COMPUTE_M7
static int prefs_read(uint32_t *word) {return store_read(PANEL_PREFS_LO,word,4);}
static int prefs_write(uint32_t word) {
    return store_erase(PANEL_PREFS_LO) || (word!=UINT32_MAX && store_program(PANEL_PREFS_LO,&word,4));
}
static void model_midi_reset(void);
static int prefs_write_eq(uint32_t marker,const MasterEqPrefs *eq)
{
    if (!eq) model_midi_reset();
    return prefs_write(marker);
}
static void master_eq_prefs_read(void) {}
static int master_eq_prefs_write(void) { return 0; }
static int llp_read(unsigned a, void *p, unsigned n) { return store_read(a,p,n); }
static int llp_program(unsigned a, const void *p, unsigned n) { return store_program(a,p,n); }
static int llp_erase(unsigned a) { return store_erase(a); }
#endif
