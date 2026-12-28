/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#include "script_files.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(picocalc_scripts, LOG_LEVEL_INF);

enum picocalc_script_type picocalc_script_type(const char *name)
{
    const char *extension = strrchr(name, '.');

    if (extension && strcasecmp(extension, ".bc") == 0) {
        return PICOCALC_BC_SCRIPT;
    }
    if (extension && strcasecmp(extension, ".dc") == 0) {
        return PICOCALC_DC_SCRIPT;
    }
    return PICOCALC_NOT_SCRIPT;
}

int picocalc_script_read_page(const char *path, size_t offset, struct fs_dirent *entries,
                              size_t capacity, bool *more)
{
    struct fs_dir_t directory;
    struct fs_dirent entry;
    size_t count = 0;

    *more = false;
    fs_dir_t_init(&directory);
    int ret = fs_opendir(&directory, path);

    if (ret < 0) {
        return ret;
    }

    while (true) {
        ret = fs_readdir(&directory, &entry);
        if (ret < 0 || entry.name[0] == '\0') {
            break;
        }
        if (strcmp(entry.name, ".") == 0 || strcmp(entry.name, "..") == 0) {
            continue;
        }
        if (entry.type == FS_DIR_ENTRY_FILE &&
            picocalc_script_type(entry.name) == PICOCALC_NOT_SCRIPT) {
            continue;
        }
        if (offset > 0) {
            offset--;
            continue;
        }
        if (count == capacity) {
            *more = true;
            break;
        }
        entries[count++] = entry;
    }

    int close_ret = fs_closedir(&directory);

    if (ret < 0) {
        return ret;
    }
    return close_ret < 0 ? close_ret : (int)count;
}

int picocalc_script_read_bytes(const char *path, char *text, size_t capacity)
{
    if (capacity < 2 || picocalc_script_type(path) == PICOCALC_NOT_SCRIPT) {
        return -EINVAL;
    }

    struct fs_file_t file;
    size_t used = 0;
    size_t limit = capacity - 2;

    fs_file_t_init(&file);
    int ret = fs_open(&file, path, FS_O_READ);

    if (ret < 0) {
        LOG_ERR("Open %s failed (%d)", path, ret);
        return ret;
    }

    while (used < limit) {
        size_t request = limit - used;
        if (request > 512) {
            request = 512;
        }
        ssize_t received = fs_read(&file, text + used, request);

        if (received <= 0) {
            ret = received;
            break;
        }
        used += received;
    }
    if (ret == 0 && used == limit) {
        char extra;
        ssize_t received = fs_read(&file, &extra, 1);

        ret = received > 0 ? -EFBIG : received;
    }

    int close_ret = fs_close(&file);

    if (ret < 0) {
        LOG_ERR("Read %s at byte %zu failed (%d)", path, used, ret);
        return ret;
    }
    if (close_ret < 0) {
        LOG_ERR("Close %s failed (%d)", path, close_ret);
        return close_ret;
    }
    const char *nul = memchr(text, '\0', used);

    if (nul) {
        LOG_ERR("%s contains NUL at byte %zu of %zu", path, (size_t)(nul - text), used);
        return -EILSEQ;
    }
    return (int)used;
}

static int verify_copy(const char *path, const char *expected, size_t length)
{
    struct fs_file_t file;
    char chunk[256];
    size_t offset = 0;

    fs_file_t_init(&file);
    int ret = fs_open(&file, path, FS_O_READ);

    if (ret < 0) {
        return ret;
    }
    while (true) {
        ssize_t count = fs_read(&file, chunk, sizeof(chunk));

        if (count <= 0) {
            ret = count;
            break;
        }
        if ((size_t)count > length - offset || memcmp(expected + offset, chunk, count)) {
            ret = -EIO;
            break;
        }
        offset += count;
    }
    int close_ret = fs_close(&file);

    if (ret < 0 || close_ret < 0) {
        return ret < 0 ? ret : close_ret;
    }
    return offset == length ? 0 : -EIO;
}

int picocalc_script_save_to_flash(const char *path, const char *buffer, size_t bytes)
{
    const char *name = strrchr(path, '/');
    struct fs_dirent entry;
    char destination[sizeof(INTERNAL_FLASH_ROOT) + sizeof(entry.name)];
    static const char temporary[] = INTERNAL_FLASH_ROOT "/.picocalc-copy.tmp";

    if (!name || picocalc_script_type(name + 1) == PICOCALC_NOT_SCRIPT) {
        return -EINVAL;
    }
    int length = snprintf(destination, sizeof(destination), "%s%s", INTERNAL_FLASH_ROOT, name);

    if (length < 0 || (size_t)length >= sizeof(destination)) {
        return -ENAMETOOLONG;
    }
    int ret = fs_stat(destination, &entry);

    if (ret != -ENOENT) {
        return ret == 0 ? -EEXIST : ret;
    }

    struct fs_file_t target;

    fs_file_t_init(&target);
    ret = fs_open(&target, temporary, FS_O_CREATE | FS_O_WRITE | FS_O_TRUNC);
    if (ret < 0) {
        return ret;
    }
    ssize_t written = fs_write(&target, buffer, bytes);
    int close_ret = fs_close(&target);

    if (written < 0) {
        ret = written;
    } else if ((size_t)written != bytes) {
        ret = -EIO;
    } else {
        ret = close_ret;
    }

    if (ret == 0) {
        ret = verify_copy(temporary, buffer, bytes);
    }
    if (ret == 0) {
        ret = fs_rename(temporary, destination);
    }
    if (ret < 0) {
        fs_unlink(temporary);
    }
    return ret;
}

int picocalc_script_read_script(const char *path, char *text, size_t capacity)
{
    int bytes = picocalc_script_read_bytes(path, text, capacity);

    if (bytes < 0) {
        return bytes;
    }
    size_t used = bytes;

    /* Accept a UTF-8 BOM and normalize line endings from other systems. */
    size_t read_pos = used >= 3 && memcmp(text, "\xef\xbb\xbf", 3) == 0 ? 3 : 0;
    size_t write_pos = 0;

    while (read_pos < used) {
        char byte = text[read_pos++];

        if (byte == '\r') {
            if (read_pos < used && text[read_pos] == '\n') {
                read_pos++;
            }
            byte = '\n';
        }
        text[write_pos++] = byte;
    }
    if (write_pos > 0 && text[write_pos - 1] != '\n') {
        text[write_pos++] = '\n';
    }
    text[write_pos] = '\0';
    return 0;
}
