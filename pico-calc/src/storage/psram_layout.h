/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_PSRAM_LAYOUT_H
#define PICOCALC_PSRAM_LAYOUT_H

#include <zephyr/sys/util.h>

#include "bc/bc_heap_sizes.h"
#include "worksheet_history.h"

#define PICOCALC_PSRAM_BC_HEAP_OFFSET ROUND_UP(WORKSHEET_HISTORY_PSRAM_BYTES, 256)
#define PICOCALC_PSRAM_DC_HEAP_OFFSET (PICOCALC_PSRAM_BC_HEAP_OFFSET + BC_HEAP_SIZE)
#define PICOCALC_PSRAM_PROTECTED_END (PICOCALC_PSRAM_DC_HEAP_OFFSET + DC_HEAP_SIZE)

#endif
