/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_SD_CARD_H
#define PICOCALC_SD_CARD_H

#include <zephyr/devicetree.h>

#define PICOCALC_SD_DISK DT_PROP(DT_NODELABEL(sd_disk), disk_name)
#define PICOCALC_SD_ROOT "/" PICOCALC_SD_DISK ":"

int picocalc_sd_mount(void);
int picocalc_sd_unmount(void);

#endif
