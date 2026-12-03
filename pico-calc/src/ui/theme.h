/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_UI_THEME_H
#define PICOCALC_UI_THEME_H

#include <stdint.h>
#include <lvgl.h>

LV_FONT_DECLARE(chicago_kare_18);

struct picocalc_theme_colors {
    uint32_t screen;
    uint32_t surface;
    uint32_t text;
    uint32_t title_bg;
    uint32_t title_text;
    uint32_t menu_bg;
    uint32_t menu_text;
    uint32_t menu_selection;
    uint32_t accent;
    uint32_t result;
    uint32_t error;
    uint32_t charging;
    uint32_t placeholder;
};

struct picocalc_theme {
    struct picocalc_theme_colors colors;
    struct {
        int title_height;
        int title_inset;
        int battery_text_width;
        int battery_icon_inset;
        int charging_icon_inset;
        int menu_height;
        int menu_inset;
        int menu_tab_height;
        int menu_tab_width;
        int menu_tab_gap;
        int menu_tab_top;
        int menu_tab_text_top;
        int menu_row_height;
        int menu_row_text_top;
        int menu_row_text_left;
        int menu_popup_width;
        int help_menu_popup_width;
        int menu_popup_padding;
        int menu_popup_vertical_inset;
        int history_height;
        int history_padding;
        int history_entry_gap;
        int history_scroll_step;
        int entry_padding;
        int entry_line_gap;
        int entry_radius;
        int input_width;
        int input_height;
        int input_bottom_inset;
        uint32_t cursor_blink_ms;
        int dialog_width;
        int dialog_height;
        int help_dialog_height;
        int dialog_body_top;
        int graph_height;
        int graph_input_height;
        int graph_padding;
        int graph_gap;
        int graph_line_width;
        int browser_padding;
        int browser_section_gap;
        int browser_row_height;
        int browser_row_text_top;
    } layout;
};

extern const struct picocalc_theme ui_theme;
extern const struct picocalc_theme_colors ui_dark_colors;

#endif
