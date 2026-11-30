/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#include "sd_card.h"

#include <errno.h>
#include <string.h>
#include <strings.h>

#include <ff.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sdhc.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/storage/disk_access.h>

#define SD_SLOT DT_NODELABEL(sd_slot)
#define SD_INITIAL_CLOCK_HZ 400000

static FATFS fatfs;
static struct fs_mount_t volume = {
    .type = FS_FATFS,
    .fs_data = &fatfs,
    .mnt_point = PICOCALC_SD_ROOT,
    .flags = FS_MOUNT_FLAG_USE_DISK_ACCESS | FS_MOUNT_FLAG_NO_FORMAT | FS_MOUNT_FLAG_READ_ONLY,
};
static bool mounted;

static int prime_sd_bus(void)
{
    const struct device *slot = DEVICE_DT_GET(SD_SLOT);
    const struct device *spi = DEVICE_DT_GET(DT_BUS(SD_SLOT));
    static const struct gpio_dt_spec cs = SPI_CS_GPIOS_DT_SPEC_GET(SD_SLOT);
    static const struct spi_config cfg = {
        .frequency = SD_INITIAL_CLOCK_HZ,
        .operation = SPI_WORD_SET(8),
    };
    uint8_t idle_bytes[10];
    struct spi_buf tx = {.buf = idle_bytes, .len = sizeof(idle_bytes)};
    const struct spi_buf_set tx_set = {.buffers = &tx, .count = 1};

    if (!device_is_ready(slot) || !device_is_ready(spi)) {
        return -ENODEV;
    }
    int ret = sdhc_card_present(slot);

    if (ret <= 0) {
        return ret < 0 ? ret : -ENOMEDIUM;
    }

    /* PL022 drives GPIO CS from its DT polarity, so send the initial
     * 80 idle clocks with GPIO CS explicitly deasserted.
     */
    ret = gpio_pin_set_dt(&cs, 0);
    if (ret < 0) {
        return ret;
    }
    memset(idle_bytes, 0xff, sizeof(idle_bytes));
    return spi_write(spi, &cfg, &tx_set);
}

int picocalc_sd_mount(void)
{
    if (mounted) {
        return 0;
    }

    int ret = prime_sd_bus();

    if (ret == 0) {
        ret = fs_mount(&volume);
        if (ret < 0) {
            /* FatFs can initialize the disk before rejecting its filesystem. */
            f_mount(NULL, PICOCALC_SD_ROOT + 1, 0);
            if (disk_access_status(PICOCALC_SD_DISK) == DISK_STATUS_OK) {
                disk_access_ioctl(PICOCALC_SD_DISK, DISK_IOCTL_CTRL_DEINIT, NULL);
            }
        }
    }
    mounted = (ret == 0);
    return ret;
}

int picocalc_sd_unmount(void)
{
    if (!mounted) {
        return 0;
    }

    int ret = fs_unmount(&volume);

    mounted = (ret != 0);
    return ret;
}

enum picocalc_sd_script_type picocalc_sd_script_type(const char *name)
{
    const char *extension = strrchr(name, '.');

    if (extension && strcasecmp(extension, ".bc") == 0) {
        return PICOCALC_SD_BC_SCRIPT;
    }
    if (extension && strcasecmp(extension, ".dc") == 0) {
        return PICOCALC_SD_DC_SCRIPT;
    }
    return PICOCALC_SD_NOT_SCRIPT;
}

int picocalc_sd_read_page(const char *path, size_t offset, struct fs_dirent *entries,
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
            picocalc_sd_script_type(entry.name) == PICOCALC_SD_NOT_SCRIPT) {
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

int picocalc_sd_read_script(const char *path, char *text, size_t capacity)
{
    if (capacity < 2 || picocalc_sd_script_type(path) == PICOCALC_SD_NOT_SCRIPT) {
        return -EINVAL;
    }

    struct fs_file_t file;
    size_t used = 0;
    size_t limit = capacity - 2;

    fs_file_t_init(&file);
    int ret = fs_open(&file, path, FS_O_READ);

    if (ret < 0) {
        return ret;
    }

    while (used < limit) {
        ssize_t received = fs_read(&file, text + used, limit - used);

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

    if (ret < 0 || close_ret < 0) {
        return ret < 0 ? ret : close_ret;
    }
    if (memchr(text, '\0', used)) {
        return -EINVAL;
    }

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
