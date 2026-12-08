/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#include <hardware/flash.h>
#include <hardware/regs/addressmap.h>
#include <string.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(picocalc_flash, LOG_LEVEL_WRN);

/* The Zephyr Pico driver serializes flash access and locks interrupts.
 * Use the ROM-backed page program path for its RP2350 partial writes.
 * NOR programming leaves existing bits unchanged where the input is 0xff.
 */
void __wrap_flash_write_partial(uint32_t offset, const uint8_t *data, size_t size)
{
    uint8_t page[FLASH_PAGE_SIZE];
    uint32_t page_offset = offset % FLASH_PAGE_SIZE;

    memset(page, 0xff, sizeof(page));
    memcpy(page + page_offset, data, size);
    flash_range_program(offset - page_offset, page, sizeof(page));

    /* Compare at the same physical offset programmed by the ROM. */
    const uint8_t *physical = (const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + offset);

    if (memcmp(physical, data, size) != 0) {
        LOG_WRN("Flash program verification failed at offset 0x%06x (%zu bytes)", offset, size);
    }
}
