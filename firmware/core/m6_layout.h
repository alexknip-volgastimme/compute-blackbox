// SPDX-License-Identifier: GPL-3.0-only
// Both native SPLs map app_dir_head at the same virtual address.
#if COMPUTE_DUAL
extern unsigned compute_modern;
#define M6_APP_LO (compute_modern ? 0x6000u : 0x4000u)
#elif COMPUTE_MODERN
#define M6_APP_LO 0x6000u
#else
#define M6_APP_LO 0x4000u
#endif
#if COMPUTE_UNIFIED
#if COMPUTE_LIB6
#define M6_STORE_LO 0x54000u
#define STORE_LOW(a,n) (FL_IN(a,n,M6_STORE_LO,LLP_HI) || FL_IN(a,n,LLP_EXT_LO,LLP_EXT_HI))
#else
#define M6_STORE_LO 0x48000u
#define STORE_LOW(a,n) FL_IN(a,n,M6_STORE_LO,M6_STORE_HI)
#endif
// JLFS head, descriptor table, tool and nested cfg in the qualified M12 profile.
#define M6_APP_SLOT (M6_STORE_LO-M6_APP_LO-0x8c0u)
#define STORE_RANGE(a,n) (STORE_LOW(a,n) || FL_IN(a,n,0xa4000u,0xa5000u) || \
                          FL_IN(a,n,0xa6000u,0xba000u) || FL_IN(a,n,0xbf000u,0xdf000u) || \
                          FL_IN(a,n,0xe5000u,0xe6000u) || \
                          FL_IN(a,n,0xe7000u,0xee000u) || FL_IN(a,n,0xf0000u,0xfd000u))
// RAM driver only issues aligned sector erases or single-page programs.
// Bits correspond to sectors A0..BF, C0..DF and E0..FF. Test against the
// individual store, OTA, settings and LLP windows over all 256 sectors.
#define FL_HIGH_MASK(a) ((a)<0xc0000u ? 0x83ffffd0u : (a)<0xe0000u ? 0x7fffffffu : 0x1fff3fbfu)
#define UNIFIED_WRITE_OK(a,n) (FL_IN(a,n,M6_STORE_LO,LLP_WORK_HI) || \
    ((a)>=0xa4000u && (a)<0x100000u && (n)<=4096u-((a)&4095u) && \
    ((FL_HIGH_MASK(a)>>(((a)>>12)&31u))&1u)))
#else
#define M6_STORE_LO 0x40000u
#define STORE_RANGE(a,n) FL_IN(a,n,M6_STORE_LO,M6_STORE_HI)
#endif
#define M6_STORE_HI 0x90000u
#define M6_SECTOR   0x1000u
// Five pairs of M7 snapshot sectors. Both M6 updater stages stop below M6_STORE_LO.
#define LLP_LO M6_STORE_HI
#define LLP_HI (LLP_LO + 10*M6_SECTOR)

#define PANEL_PREFS_LO LLP_HI
#define PANEL_PREFS_HI (PANEL_PREFS_LO + M6_SECTOR)
#define LLP_EXT_LO PANEL_PREFS_HI
#define LLP_EXT_HI (LLP_EXT_LO + 6*M6_SECTOR)
#define LLP_WORK_LO LLP_EXT_HI
#define LLP_WORK_HI (LLP_WORK_LO + 2*M6_SECTOR)
