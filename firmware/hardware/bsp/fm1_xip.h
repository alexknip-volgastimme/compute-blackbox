/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* FM-1 XIP window: flash offset off (from app_dir_head) reads
 * at CPU address 0x02000000 + off - FM1_APP_BASE through the SFC/cache. Data
 * outside the plain (unencrypted) window reads decrypted: see
 * fm1_flash.h fl_plain_window_init. */
#pragma once
#include <stdint.h>
#include "fm1_cc.h"

#if COMPUTE_DUAL
extern unsigned compute_modern;
#define FM1_APP_BASE (compute_modern ? 0x6000u : 0x4000u)
#elif COMPUTE_MODERN
#define FM1_APP_BASE 0x6000u
#else
#define FM1_APP_BASE 0x4000u
#endif
#define FM1_XIP(off) (0x02000000u + (uint32_t)(off) - FM1_APP_BASE)

FM1_INLINE const uint8_t *fm1_xip_ptr(uint32_t off) { return (const uint8_t *)FM1_XIP(off); }
