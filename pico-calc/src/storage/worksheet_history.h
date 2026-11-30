/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_WORKSHEET_HISTORY_H
#define PICOCALC_WORKSHEET_HISTORY_H

#include <stdbool.h>
#include <stdint.h>

#include <zephyr/fs/fs.h>

#include "bc/bc_worksheet.h"

#define WORKSHEET_HISTORY_ENTRIES 16
#define WORKSHEET_HISTORY_SLOTS (WORKSHEET_HISTORY_ENTRIES + 1)
#define WORKSHEET_HISTORY_OUTPUT_CAPACITY 1024
#define WORKSHEET_HISTORY_DESCRIPTION_CAPACITY (MAX_FILE_NAME + sizeof("load '' file"))

struct worksheet_history_entry {
    char description[WORKSHEET_HISTORY_DESCRIPTION_CAPACITY];
    char output[WORKSHEET_HISTORY_OUTPUT_CAPACITY];
    uint8_t failed;
};

#define WORKSHEET_HISTORY_PSRAM_BYTES \
    (BC_WORKSHEET_MODE_COUNT * WORKSHEET_HISTORY_SLOTS * sizeof(struct worksheet_history_entry))

unsigned int worksheet_history_count(enum bc_worksheet_mode mode);
int worksheet_history_append(enum bc_worksheet_mode mode, const char *description,
                             const char *output, bool failed);
int worksheet_history_read(enum bc_worksheet_mode mode, unsigned int index,
                           struct worksheet_history_entry *entry);

#endif
