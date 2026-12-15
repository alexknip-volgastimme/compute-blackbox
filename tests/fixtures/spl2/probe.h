// SPDX-License-Identifier: GPL-3.0-only
#include "llfx.h"
#include "split.h"
typedef struct { int32_t peak, bias; } Send;
typedef struct { int32_t value, count; } Reply;
typedef struct { int32_t frames, peak, value, count; } Head;
