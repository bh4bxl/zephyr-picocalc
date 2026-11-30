/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#include "worksheet_history.h"

#include <errno.h>
#include <stdio.h>

#include <zephyr/devicetree.h>

#if DT_NODE_HAS_STATUS(DT_NODELABEL(psram), okay)
#include <zephyr/device.h>

#include <picocalc_psram.h>

#define PSRAM_NODE DT_NODELABEL(psram)

BUILD_ASSERT(DT_PROP(PSRAM_NODE, size_bytes) >= WORKSHEET_HISTORY_PSRAM_BYTES);

static const struct device *const psram = DEVICE_DT_GET(PSRAM_NODE);

static uint32_t history_offset(enum bc_worksheet_mode mode, unsigned int slot)
{
    return (mode * WORKSHEET_HISTORY_SLOTS + slot) * sizeof(struct worksheet_history_entry);
}
#endif

static struct {
    unsigned int oldest;
    unsigned int count;
} history[BC_WORKSHEET_MODE_COUNT];

unsigned int worksheet_history_count(enum bc_worksheet_mode mode)
{
    return history[mode].count;
}

int worksheet_history_append(enum bc_worksheet_mode mode, const char *description,
                             const char *output, bool failed)
{
#if DT_NODE_HAS_STATUS(DT_NODELABEL(psram), okay)
    struct worksheet_history_entry entry = {.failed = failed};
    /* The spare slot keeps an interrupted write from overwriting the oldest record. */
    unsigned int slot = (history[mode].oldest + history[mode].count) % WORKSHEET_HISTORY_SLOTS;

    snprintf(entry.description, sizeof(entry.description), "%s", description);
    snprintf(entry.output, sizeof(entry.output), "%s", output);
    int ret = picocalc_psram_write(psram, history_offset(mode, slot), &entry, sizeof(entry));

    if (ret == 0) {
        if (history[mode].count < WORKSHEET_HISTORY_ENTRIES) {
            history[mode].count++;
        } else {
            history[mode].oldest = (history[mode].oldest + 1) % WORKSHEET_HISTORY_SLOTS;
        }
    }
    return ret;
#else
    (void)mode;
    (void)description;
    (void)output;
    (void)failed;
    return -ENODEV;
#endif
}

int worksheet_history_read(enum bc_worksheet_mode mode, unsigned int index,
                           struct worksheet_history_entry *entry)
{
#if DT_NODE_HAS_STATUS(DT_NODELABEL(psram), okay)
    if (index >= history[mode].count) {
        return -EINVAL;
    }

    unsigned int slot = (history[mode].oldest + index) % WORKSHEET_HISTORY_SLOTS;
    int ret = picocalc_psram_read(psram, history_offset(mode, slot), entry, sizeof(*entry));

    if (ret == 0) {
        entry->description[sizeof(entry->description) - 1] = '\0';
        entry->output[sizeof(entry->output) - 1] = '\0';
    }
    return ret;
#else
    (void)mode;
    (void)index;
    (void)entry;
    return -ENODEV;
#endif
}
