/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#include "sd_card.h"

#include <errno.h>
#include <string.h>

#include <ff.h>
#include <diskio.h>
#include <zephyr/device.h>
#include <zephyr/drivers/sdhc.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/fs/fs.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/disk_access.h>

LOG_MODULE_REGISTER(picocalc_sd, LOG_LEVEL_INF);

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

#if defined(CONFIG_SOC_SERIES_RP2350) && defined(CONFIG_FLASH_RPI_PICO)
BUILD_ASSERT(FF_MIN_SS == 512 && FF_MAX_SS == 512);

DRESULT __real_disk_read(BYTE drive, BYTE *buffer, LBA_t sector, UINT count);

/* FatFs caches successful reads, including the boot sector and directory entries.
 * Validate each sector before it can become the current filesystem window.
 */
DRESULT __wrap_disk_read(BYTE drive, BYTE *buffer, LBA_t sector, UINT count)
{
    uint8_t check[FF_MAX_SS] __aligned(4);

    if (count == 0) {
        return RES_PARERR;
    }
    for (UINT i = 0; i < count; i++, sector++, buffer += FF_MAX_SS) {
        bool verified = false;

        for (int attempt = 0; attempt < 3; attempt++) {
            DRESULT result = __real_disk_read(drive, buffer, sector, 1);

            if (result == RES_OK) {
                result = __real_disk_read(drive, check, sector, 1);
            }
            if (result == RES_OK && memcmp(buffer, check, FF_MAX_SS) == 0) {
                verified = true;
                break;
            }
            if (result != RES_OK && result != RES_ERROR) {
                return result;
            }
            LOG_WRN("SD sector %lu failed verification, attempt %d (status %d)",
                    (unsigned long)sector, attempt + 1, result);
        }
        if (!verified) {
            return RES_ERROR;
        }
    }
    return RES_OK;
}
#endif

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

    for (int attempt = 1; attempt <= 2; attempt++) {
        int ret = prime_sd_bus();

        if (ret < 0) {
            LOG_WRN("SD bus preparation failed (%d)", ret);
            return ret;
        }
        memset(&fatfs, 0, sizeof(fatfs));
        ret = fs_mount(&volume);
        if (ret == 0) {
            mounted = true;
            return 0;
        }

        /* FatFs registers the volume before checking the partition table. */
        int status = disk_access_status(PICOCALC_SD_DISK);

        LOG_WRN("FAT mount attempt %d failed (%d), disk status %d, sector %lu, signature %02x%02x",
                attempt, ret, status, (unsigned long)fatfs.winsect, fatfs.win[511], fatfs.win[510]);
        f_mount(NULL, PICOCALC_SD_ROOT + 1, 0);
        if (status == DISK_STATUS_OK) {
            int err = disk_access_ioctl(PICOCALC_SD_DISK, DISK_IOCTL_CTRL_DEINIT, NULL);

            if (err < 0) {
                LOG_WRN("SD deinit failed (%d)", err);
                return ret;
            }
        }
        if (attempt == 2 || (ret != -ENODEV && ret != -EIO)) {
            return ret;
        }
        k_msleep(50);
    }
    return -EIO;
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
