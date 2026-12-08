/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_GRAPH_H
#define PICOCALC_GRAPH_H

#include <lvgl.h>

#include "theme.h"

void picocalc_graph_init(lv_obj_t *screen, const struct picocalc_theme *theme,
                         lv_style_t *system_font, lv_style_t *content_font);
void picocalc_graph_open(const struct picocalc_theme_colors *colors);
bool picocalc_graph_is_open(void);
bool picocalc_graph_handle_key(uint8_t key);

#endif
