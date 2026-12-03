/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#include "psram_benchmark.h"
#include "psram_layout.h"

#include <errno.h>

#include <zephyr/devicetree.h>

#if DT_NODE_HAS_STATUS(DT_NODELABEL(psram), okay)
#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>

#include <picocalc_psram.h>

LOG_MODULE_REGISTER(picocalc_psram_benchmark, CONFIG_LOG_DEFAULT_LEVEL);

#define PSRAM_NODE DT_NODELABEL(psram)
#define BENCHMARK_BYTES (4U * 1024U * 1024U)
#define BENCHMARK_START (DT_PROP(PSRAM_NODE, size_bytes) - BENCHMARK_BYTES)
#define BENCHMARK_CHUNK_BYTES 256U
#define PROGRESS_INTERVAL_BYTES (256U * 1024U)

BUILD_ASSERT(DT_PROP(PSRAM_NODE, size_bytes) >= PICOCALC_PSRAM_PROTECTED_END + BENCHMARK_BYTES);

static uint8_t pattern(uint32_t offset)
{
    return (uint8_t)(offset ^ (offset >> 8) ^ (offset >> 16));
}

static uint32_t rate(uint64_t cycles)
{
    const uint64_t elapsed_us = MAX(k_cyc_to_us_floor64(cycles), 1);

    return (BENCHMARK_BYTES / 1024) * 1000000ULL / elapsed_us;
}

static int verify_pattern(struct picocalc_psram_benchmark *result, uint32_t offset,
                          const uint8_t *buffer, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const uint32_t address = offset + i;
        const uint8_t expected = pattern(address);

        if (buffer[i] != expected) {
            result->failed_offset = address;
            LOG_ERR("PSRAM benchmark mismatch at 0x%06x: expected 0x%02x, got 0x%02x",
                    address, expected, buffer[i]);
            return -EILSEQ;
        }
    }
    return 0;
}
#endif

int picocalc_psram_benchmark(struct picocalc_psram_benchmark *result,
                            picocalc_psram_progress_cb progress)
{
#if DT_NODE_HAS_STATUS(DT_NODELABEL(psram), okay)
    const struct device *psram = DEVICE_DT_GET(PSRAM_NODE);
    uint8_t buffer[BENCHMARK_CHUNK_BYTES];
    uint64_t write_cycles = 0;
    uint64_t read_cycles = 0;

    for (uint32_t i = 0; i < BENCHMARK_BYTES; i += sizeof(buffer)) {
        const uint32_t offset = BENCHMARK_START + i;

        if (progress && i % PROGRESS_INTERVAL_BYTES == 0) {
            progress(false, i, BENCHMARK_BYTES);
        }
        for (size_t j = 0; j < sizeof(buffer); j++) {
            buffer[j] = pattern(offset + j);
        }
        const uint32_t start = k_cycle_get_32();
        int ret = picocalc_psram_write(psram, offset, buffer, sizeof(buffer));

        write_cycles += k_cycle_get_32() - start;
        if (ret < 0) {
            LOG_ERR("PSRAM benchmark write failed for block at 0x%06x: %d", offset, ret);
            return ret;
        }
    }
    for (uint32_t i = 0; i < BENCHMARK_BYTES; i += sizeof(buffer)) {
        const uint32_t offset = BENCHMARK_START + i;

        if (progress && i % PROGRESS_INTERVAL_BYTES == 0) {
            progress(true, i, BENCHMARK_BYTES);
        }
        const uint32_t start = k_cycle_get_32();
        int ret = picocalc_psram_read(psram, offset, buffer, sizeof(buffer));

        read_cycles += k_cycle_get_32() - start;
        if (ret < 0) {
            LOG_ERR("PSRAM benchmark read failed for block at 0x%06x: %d", offset, ret);
            return ret;
        }
        ret = verify_pattern(result, offset, buffer, sizeof(buffer));
        if (ret < 0) {
            return ret;
        }
    }

    result->bytes_verified = BENCHMARK_BYTES;
    result->write_kib_per_sec = rate(write_cycles);
    result->read_kib_per_sec = rate(read_cycles);
    return 0;
#else
    (void)result;
    (void)progress;
    return -ENODEV;
#endif
}
