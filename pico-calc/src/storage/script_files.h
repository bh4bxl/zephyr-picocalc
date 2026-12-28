/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_SCRIPT_FILES_H
#define PICOCALC_SCRIPT_FILES_H

#include <stdbool.h>
#include <stddef.h>

#include <zephyr/fs/fs.h>
#include <zephyr/devicetree.h>

#define INTERNAL_FLASH_ROOT DT_PROP(DT_NODELABEL(internal_flash), mount_point)

enum picocalc_script_type {
    PICOCALC_NOT_SCRIPT,
    PICOCALC_BC_SCRIPT,
    PICOCALC_DC_SCRIPT,
};

enum picocalc_script_type picocalc_script_type(const char *name);

/* Return a page of directories and calculator scripts, or a negative errno. */
int picocalc_script_read_page(const char *path, size_t offset, struct fs_dirent *entries,
                              size_t capacity, bool *more);

/* Load a complete script. Reserve two buffer bytes for a newline and NUL. */
int picocalc_script_read_script(const char *path, char *text, size_t capacity);

/* Return the raw script length before interpreter newline conversion. */
int picocalc_script_read_bytes(const char *path, char *text, size_t capacity);

/* Save by basename in the LittleFS root without replacing an existing file. */
int picocalc_script_save_to_flash(const char *path, const char *buffer, size_t bytes);

#endif
