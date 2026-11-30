/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_SD_CARD_H
#define PICOCALC_SD_CARD_H

#include <stdbool.h>
#include <stddef.h>

#include <zephyr/devicetree.h>
#include <zephyr/fs/fs.h>

#define PICOCALC_SD_DISK DT_PROP(DT_NODELABEL(sd_disk), disk_name)
#define PICOCALC_SD_ROOT "/" PICOCALC_SD_DISK ":"

enum picocalc_sd_script_type {
    PICOCALC_SD_NOT_SCRIPT,
    PICOCALC_SD_BC_SCRIPT,
    PICOCALC_SD_DC_SCRIPT,
};

int picocalc_sd_mount(void);
int picocalc_sd_unmount(void);
enum picocalc_sd_script_type picocalc_sd_script_type(const char *name);

/* Return a page of directories and calculator scripts, or a negative errno. */
int picocalc_sd_read_page(const char *path, size_t offset, struct fs_dirent *entries,
                          size_t capacity, bool *more);

/* Load a complete script. Reserve two buffer bytes for a newline and NUL. */
int picocalc_sd_read_script(const char *path, char *text, size_t capacity);

#endif
