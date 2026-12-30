// SPDX-License-Identifier: GPL-3.0-only
// AC791N Black Box SPL. PLL2 live-N update as observed by mystery2312/tbbr
// (fw_maison/fw6/clock.c). USB uses PLL3. Leave the ALNK, bus and SFC
// dividers alone. CPU1's idle mailbox loop and the CPU0 stack are in SRAM.
#define OC_PLL_CTL REG32(0x119a8u)
#define OC_PLL_N   REG32(0x119acu)
#define OC_DBG     REG32(0x1eee344u)
#define OC_CYCLES  REG32(0x1eee218u)

enum { CLOCK_OK, CLOCK_TREE, CLOCK_BUSY, CLOCK_SUPPLY, CLOCK_CACHE, CLOCK_SFC, CLOCK_VERIFY, CLOCK_RESET };
static const char *const clock_errors[]={0,"PLL2 config","Worker busy","Supply too low",
                                        "Cache busy","Flash busy","Clock unverified","OC reset: stock"};

// Count actual core cycles against TIMER4's independent 24 MHz crystal.
// Bracket with the same ordered reads at both ends. Counter wrap is harmless.
RAMINL unsigned measured_clock(void)
{
    unsigned start=T4_CNT, cycles=OC_CYCLES, end;
    do { end=T4_CNT; } while (end-start<96u*FM1_TICKS_PER_US);
    cycles=OC_CYCLES-cycles;
    return (cycles*FM1_TICKS_PER_US+(end-start)/2)/(end-start);
}
RAMINL int clock_matches(unsigned actual,unsigned requested)
{
    return actual+3>=requested && actual<=requested+3;
}
RAMINL void clock_settle(void)
{
    unsigned start=T4_CNT;
    while (T4_CNT-start<100u*FM1_TICKS_PER_US) {}
}

#if !COMPUTE_BARE
// IRQs off throughout. Never return into XIP with flash or its cache disabled.
// If the hardware doesn't reach the target, return PLL2 to nominal *in SRAM*.
static RAMFN unsigned pll2_transition(unsigned target,unsigned *actual)
{
    unsigned cache=CACHE_CON, start=T4_CNT;
    while (!(CACHE_CON&0x4000u))
        if (T4_CNT-start>=2400) return CLOCK_CACHE;
    CACHE_CON=cache&~0x300u;
    fl_csync();
    start=T4_CNT;
    while (SFC_CON&0x80000000u)
        if (T4_CNT-start>=2400) {
            CACHE_CON=cache;
            fl_csync();
            return CLOCK_SFC;
        }
    unsigned sfc=SFC_CON, base=OC_PLL_N&~0xfffu;
    SFC_CON=sfc&~1u;
    fl_csync();
    unsigned n=target==396 ? 295u : 268u;
    OC_PLL_N=base|n;
    fl_csync();
    clock_settle();
    *actual=measured_clock();
    unsigned ok=OC_PLL_N==(base|n) && clock_matches(*actual,target);
    if (!ok) {
        OC_PLL_N=base|268u;
        fl_csync();
        clock_settle();
        *actual=measured_clock();
    }
    SFC_CON=sfc;
    fl_csync();
    CACHE_CON=(CACHE_CON&~0x300u)|(cache&0x300u);
    fl_csync();
    return ok ? CLOCK_OK : CLOCK_VERIFY;
}

#endif
static RAMFN unsigned clock_sample(void) { return measured_clock(); }

// All callers are foreground. Only touch the three CPU0 performance-counter
// enable bits. Preserve the BSP's guard configuration and debug write lock.
static unsigned clock_counters(int enable)
{
    unsigned old=OC_DBG, locked=!(FM1_DBG_WR_EN&1);
    if (locked) FM1_DBG_WR_EN=0xe7;
    OC_DBG=(old&~7u)|enable;
    fl_csync();
    if (locked) FM1_DBG_WR_EN=0xe7;
    return old&7;
}
#if !COMPUTE_BARE
// A watchdog reset during a transition or the first second of playback
// makes the next boot recall the saved preset at stock speed.
enum { OC_PENDING=0x4f43504e, OC_BLOCKED=0x4f43424c };
static volatile struct { unsigned state, since; } clock_guard __attribute__((section(".noinit.clock")));
static void clock_healthy(void)
{
    if (clock_guard.state==OC_PENDING && fm1_ticks()-clock_guard.since>=1000000u*FM1_TICKS_PER_US)
        clock_guard.state=0;
}
static void clock_inspect(void)
{
    clock_guard.state=clock_guard.state==OC_PENDING ? OC_BLOCKED : 0;
    fm1_irq_off();
    unsigned debug=clock_counters(7);
    clock_actual_mhz=FL_FAR(clock_sample)();
    clock_counters(debug);
    fm1_irq_on();
    clock_domain=clock_matches(clock_actual_mhz,396) ? 396 : 360;
    if (!clock_matches(clock_actual_mhz,clock_domain)) clock_notice=clock_errors[CLOCK_VERIFY];
}

static void preset_clock_set(unsigned target)
{
    unsigned rc=CLOCK_OK;
    if (clock_guard.state==OC_BLOCKED && target==396) target=360;
    unsigned n=OC_PLL_N&0xfffu;
    // Only the known Black Box SPL configuration, with PLL2 live and the
    // multiplier corroborated by the independent core counter.
    if ((target!=360 && target!=396) || (OC_PLL_N&~0xfffu)!=0x07503000u ||
        !(OC_PLL_CTL&2) || (n!=268 && n!=295) ||
        !clock_matches(clock_actual_mhz,n==268 ? 360 : 396)) rc=CLOCK_TREE;
    else if (!clock_matches(clock_actual_mhz,target)) {
        fm1_irq_off();
        if (active_mode>=0 || worker_busy()) rc=CLOCK_BUSY;
        // Refuse levels below those of the stock SPL used in the reference.
        // Never program a regulator. Barred/retired CPU1 is also evidence of
        // a unit on which an increased clock should not be attempted.
        else if (target==396 && !worker_online()) rc=CLOCK_BUSY;
        else if (target==396 && (fm1_vdc14()<3 || fm1_sysvdd()<11)) rc=CLOCK_SUPPLY;
        else {
            unsigned debug=clock_counters(7);
            if (target==396) {
                clock_guard.since=fm1_ticks();
                clock_guard.state=OC_PENDING;
                fl_csync();
            }
            rc=FL_FAR(pll2_transition)(target,&clock_actual_mhz);
            if (rc==CLOCK_VERIFY) clock_guard.state=OC_BLOCKED;
            else if ((rc || target==360) && clock_guard.state==OC_PENDING) clock_guard.state=0;
            clock_counters(debug);
            clock_domain=clock_matches(clock_actual_mhz,396) ? 396 : 360;
        }
        fm1_irq_on();
    }
    clock_notice=clock_errors[rc ? rc : clock_guard.state==OC_BLOCKED ? CLOCK_RESET : CLOCK_OK];
}
#endif
