/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_PSRAM_H
#define PICOCALC_PSRAM_H

#include <stddef.h>
#include <stdint.h>

struct device;

/* Thread-context access to byte offsets in SPI PSRAM. The chip is probed on first use. */
int picocalc_psram_read(const struct device *dev, uint32_t offset, void *buffer, size_t length);
int picocalc_psram_write(const struct device *dev, uint32_t offset, const void *buffer,
                        size_t length);

#endif
