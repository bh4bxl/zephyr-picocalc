/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_UI_H
#define PICOCALC_UI_H

#include <stdbool.h>
#include <stdint.h>

struct picocalc_theme;

/* The theme must remain valid while the UI is in use. */
void picocalc_ui_init(const struct picocalc_theme *theme);
void picocalc_ui_handle_key(uint8_t key);
void picocalc_ui_set_battery(int percent, bool charging);
void picocalc_ui_update(void);

#endif
