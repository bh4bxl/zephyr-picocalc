/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_PSRAM_BENCHMARK_H
#define PICOCALC_PSRAM_BENCHMARK_H

#include <stdbool.h>
#include <stdint.h>

struct picocalc_psram_benchmark {
    uint32_t bytes_verified;
    uint32_t write_kib_per_sec;
    uint32_t read_kib_per_sec;
    uint32_t failed_offset;
};

typedef void (*picocalc_psram_progress_cb)(bool reading, uint32_t bytes_done, uint32_t total);

/* Overwrites and verifies the final 1 MiB of PSRAM. Progress runs on the calling thread. */
int picocalc_psram_benchmark(struct picocalc_psram_benchmark *result,
                            picocalc_psram_progress_cb progress);

#endif
