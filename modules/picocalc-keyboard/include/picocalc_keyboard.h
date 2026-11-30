/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_KEYBOARD_H
#define PICOCALC_KEYBOARD_H

#include <stdbool.h>

struct device;

/* Set charging and return the cached percentage (0–100), or -EAGAIN if unavailable. */
int picocalc_keyboard_battery_percent(const struct device *dev, bool *charging);

#endif
