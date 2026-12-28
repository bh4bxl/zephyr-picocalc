/*
 * Copyright (c) 2026 BH4BXL
 *
 * SPDX-License-Identifier: MIT
 */

#include "picocalc_ui.h"
#include "graph.h"
#include "keyboard_key.h"
#include "theme.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <lvgl.h>
#include <zephyr/device.h>
#include <zephyr/logging/log.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/util.h>
#include <zephyr/version.h>

#include <picocalc_snd.h>

#include "bc/bc_worksheet.h"
#include "storage/sd_card.h"
#include "storage/script_files.h"
#include "storage/psram_benchmark.h"
#include "storage/worksheet_history.h"

LOG_MODULE_DECLARE(picocalc_lvgl, LOG_LEVEL_INF);

#define THEME_SETTINGS_KEY "picocalc/theme"
#define FONTS_SETTINGS_KEY "picocalc/fonts"
#define MAX_EXPRESSION_LENGTH 128
#define HISTORY_VIEW_ENTRIES 4
#define BROWSER_PAGE_SIZE 5
#define BROWSER_PATH_CAPACITY 512
static const uint8_t error_wav[] = {
#include <picocalc_error_wav.inc>
};

enum file_menu_item {
    FILE_BC,
    FILE_DC,
    FILE_GRAPH,
    FILE_OPEN,
    FILE_ITEM_COUNT,
};

enum help_menu_item {
    HELP_BC,
    HELP_DC,
    HELP_ABOUT,
    HELP_PSRAM_BENCHMARK,
    HELP_ITEM_COUNT,
};

enum menu_index {
    MENU_FILE,
    MENU_SETTING,
    MENU_HELP,
};

enum setting_menu_item {
    SETTING_THEME,
    SETTING_FONT,
    SETTING_ITEM_COUNT,
};

enum ui_font {
    FONT_ZEPHYR = 0,
    FONT_CHICAGO_KARE = 1,
    FONT_COUNT,
};

enum font_role {
    FONT_SYSTEM,
    FONT_CONTENT,
    FONT_ROLE_COUNT,
};

enum theme_choice {
    THEME_LIGHT = 0,
    THEME_DARK = 1,
    THEME_COUNT,
};

enum palette_style {
    STYLE_SCREEN,
    STYLE_SURFACE,
    STYLE_TEXT,
    STYLE_TITLE,
    STYLE_MENU_BAR,
    STYLE_MENU_ITEM,
    STYLE_ACCENT,
    STYLE_RESULT,
    STYLE_ERROR,
    STYLE_CHARGING,
    STYLE_PLACEHOLDER,
    STYLE_COUNT,
};

static const struct {
    const char *title;
    const char *items[FILE_ITEM_COUNT];
    unsigned int item_count;
} menus[] = {
    [MENU_FILE] = {"File", {"BC", "DC", "Graph", "Open"}, FILE_ITEM_COUNT},
    [MENU_SETTING] = {"Setting", {"Theme", "Font"}, SETTING_ITEM_COUNT},
    [MENU_HELP] = {"Help", {"BC", "DC", "About", "PSRAM Benchmark"}, HELP_ITEM_COUNT},
};

static const char bc_help_text[] =
    "Up/Down scroll. Esc closes.\n\n"
    "Math library\n"
    "s(x)  Sine\n"
    "c(x)  Cosine\n"
    "a(x)  Arctangent\n"
    "l(x)  Natural logarithm\n"
    "e(x)  Exponential\n"
    "j(n,x)  Bessel function J of order n\n"
    "Angles are in radians.\n"
    "pi = 4*a(1)\n"
    "Euler's number = e(1)\n"
    "Base-10 log = l(x)/l(10)\n\n"
    "Built-in functions\n"
    "sqrt(x)  Square root\n"
    "abs(x)  Absolute value\n"
    "length(x)  Number of digits\n"
    "scale(x)  Decimal places in x\n"
    "modexp(x,y,m)  x^y modulo m\n"
    "divmod(x,y,r[])  Quotient and remainder\n"
    "is_number(x), is_string(x)  Type checks\n"
    "asciify(x)  Convert to an ASCII string\n"
    "maxibase(), maxobase(), maxscale()  Limits\n"
    "line_length()  Output line width\n"
    "global_stacks(), leading_zero()  Settings";

static const char dc_help_text[] =
    "Up/Down scroll. Esc closes.\n\n"
    "Enter numbers first, then the operator.\n"
    "2 3 + p  Prints 5\n"
    "10 k 1 3 / p  Prints .3333333333\n"
    "_4 2 * p  Prints -8\n"
    "The stack persists between lines.\n\n"
    "Arithmetic\n"
    "+ - * / % ^  Arithmetic operators\n"
    "v  Square root\n"
    "k  Set decimal places\n"
    "K  Push current decimal places\n\n"
    "Stack\n"
    "p  Print the top value\n"
    "f  Print the whole stack\n"
    "d  Duplicate the top value\n"
    "r  Swap the top two values\n"
    "z  Push the stack depth\n"
    "c  Clear the stack\n\n"
    "Registers and macros\n"
    "5sa  Pop 5 into register a\n"
    "la p  Copy and print register a\n"
    "[2 3 + p]x  Run a macro\n"
    "q  Reset the session when entered on its own";

static const struct picocalc_theme *active_theme;
static lv_style_t palette_styles[STYLE_COUNT];
static lv_style_t font_styles[FONT_ROLE_COUNT];
static uint8_t current_theme = THEME_LIGHT;
static uint8_t current_fonts[FONT_ROLE_COUNT] = {FONT_ZEPHYR, FONT_ZEPHYR};
static const char *const theme_names[] = {"Light", "Dark"};
static const char *const font_names[] = {"Zephyr", "Chicago-Kare"};
static struct {
    bool open;
    enum setting_menu_item item;
    unsigned int row;
    uint8_t fonts[FONT_ROLE_COUNT];
} setting_dialog;
static lv_obj_t *histories[BC_WORKSHEET_MODE_COUNT];
static struct {
    unsigned int first;
    bool use_sram;
} history_views[BC_WORKSHEET_MODE_COUNT];
static char drafts[BC_WORKSHEET_MODE_COUNT][MAX_EXPRESSION_LENGTH + 1];
static enum bc_worksheet_mode worksheet_mode = BC_WORKSHEET_BC;
static lv_obj_t *title;
static lv_obj_t *input;
static lv_obj_t *battery_text;
static lv_obj_t *battery_icon;
static lv_obj_t *charging_icon;
static lv_obj_t *menu_titles[ARRAY_SIZE(menus)];
static lv_obj_t *menu_popup;
static lv_obj_t *menu_items[ARRAY_SIZE(menus[0].items)];
static lv_obj_t *detail;
static lv_obj_t *detail_title;
static lv_obj_t *detail_body;
static unsigned int selected_menu;
static unsigned int selected_item;
static bool menu_open;
static const struct picocalc_theme_colors *active_colors;

struct browser_location {
    const char *name;
    size_t root_length;
    char path[BROWSER_PATH_CAPACITY];
    size_t offset;
    unsigned int selected;
};

enum { BROWSER_SD_CARD, BROWSER_INTERNAL_FLASH };

static struct browser_location browser_locations[] = {
    [BROWSER_SD_CARD] = {"SD card", sizeof(PICOCALC_SD_ROOT) - 1, PICOCALC_SD_ROOT "/"},
    [BROWSER_INTERNAL_FLASH] = {
        "Internal flash", sizeof(INTERNAL_FLASH_ROOT) - 1, INTERNAL_FLASH_ROOT "/"
    },
};

static struct {
    lv_obj_t *panel;
    lv_obj_t *path_label;
    lv_obj_t *rows[BROWSER_PAGE_SIZE];
    lv_obj_t *footer;
    struct browser_location *location;
    struct fs_dirent entries[BROWSER_PAGE_SIZE];
    size_t offset;
    unsigned int count;
    unsigned int selected;
    bool more;
    bool mounted;
    bool confirm_delete;
} browser;

static void browser_run_script(const char *path, const char *name);

static void apply_palette(const struct picocalc_theme_colors *colors)
{
    active_colors = colors;
    lv_style_set_bg_color(&palette_styles[STYLE_SCREEN], lv_color_hex(colors->screen));
    lv_style_set_bg_color(&palette_styles[STYLE_SURFACE], lv_color_hex(colors->surface));
    lv_style_set_text_color(&palette_styles[STYLE_TEXT], lv_color_hex(colors->text));
    lv_style_set_bg_color(&palette_styles[STYLE_TITLE], lv_color_hex(colors->title_bg));
    lv_style_set_text_color(&palette_styles[STYLE_TITLE], lv_color_hex(colors->title_text));
    lv_style_set_bg_color(&palette_styles[STYLE_MENU_BAR], lv_color_hex(colors->menu_bg));
    lv_style_set_bg_color(&palette_styles[STYLE_MENU_ITEM], lv_color_hex(colors->menu_selection));
    lv_style_set_text_color(&palette_styles[STYLE_MENU_ITEM], lv_color_hex(colors->menu_text));
    lv_style_set_border_color(&palette_styles[STYLE_ACCENT], lv_color_hex(colors->accent));
    lv_style_set_text_color(&palette_styles[STYLE_RESULT], lv_color_hex(colors->result));
    lv_style_set_text_color(&palette_styles[STYLE_ERROR], lv_color_hex(colors->error));
    lv_style_set_text_color(&palette_styles[STYLE_CHARGING], lv_color_hex(colors->charging));
    lv_style_set_text_color(&palette_styles[STYLE_PLACEHOLDER], lv_color_hex(colors->placeholder));
    lv_obj_report_style_change(NULL);
}

static lv_obj_t *add_label(lv_obj_t *parent, const char *text, enum palette_style style)
{
    lv_obj_t *label = lv_label_create(parent);

    lv_label_set_text(label, text);
    lv_obj_add_style(label, &palette_styles[style], LV_PART_MAIN);
    lv_obj_add_style(label, &font_styles[FONT_SYSTEM], LV_PART_MAIN);
    return label;
}

static void browser_update_selection(void)
{
    bool selected_file = browser.location && browser.count > 0 &&
                         browser.entries[browser.selected].type == FS_DIR_ENTRY_FILE;

    const char *hint = "Enter: Open  Esc: Close";

    if (selected_file) {
        hint = browser.location == &browser_locations[BROWSER_SD_CARD]
                   ? "Enter: Run  F2: Copy to flash"
                   : "Enter: Run  Del: Delete";
    } else if (browser.location) {
        hint = "Enter: Open  Left: Back  Esc: Close";
    }
    lv_label_set_text(browser.footer, hint);
    for (unsigned int i = 0; i < ARRAY_SIZE(browser.rows); i++) {
        lv_obj_set_style_bg_opa(browser.rows[i],
                               i == browser.selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

static bool browser_retry_sd(int error)
{
    if (browser.location != &browser_locations[BROWSER_SD_CARD] ||
        (error != -ENOENT && error != -EIO && error != -ENOTDIR)) {
        return false;
    }

    /* Discard the cached FAT window before retrying the same absolute path. */
    if (picocalc_sd_unmount() < 0) {
        return false;
    }
    browser.mounted = picocalc_sd_mount() == 0;
    return browser.mounted;
}

static int browser_load_page(size_t offset, unsigned int selected)
{
    struct browser_location *location = browser.location;
    int ret = picocalc_script_read_page(location->path, offset, browser.entries,
                                       ARRAY_SIZE(browser.entries), &browser.more);

    if (browser_retry_sd(ret)) {
        ret = picocalc_script_read_page(location->path, offset, browser.entries,
                                        ARRAY_SIZE(browser.entries), &browser.more);
    }
    browser.offset = offset;
    browser.count = ret > 0 ? ret : 0;
    browser.selected = browser.count > 0 ? MIN(selected, browser.count - 1) : 0;
    lv_label_set_text_fmt(browser.path_label, "%s  %s", location->name,
                          location->path + location->root_length);

    for (unsigned int i = 0; i < ARRAY_SIZE(browser.rows); i++) {
        lv_obj_set_hidden(browser.rows[i], i >= browser.count);
        if (i < browser.count) {
            const struct fs_dirent *entry = &browser.entries[i];

            lv_label_set_text_fmt(browser.rows[i], "%s%s",
                                  entry->type == FS_DIR_ENTRY_DIR ? "/ " : "", entry->name);
        }
    }
    browser_update_selection();

    if (ret < 0) {
        lv_label_set_text_fmt(browser.footer, "Could not read folder (%d)", ret);
    } else if (browser.count == 0) {
        lv_label_set_text(browser.footer, "No scripts or folders. Left: Back");
    }
    return ret;
}

static void browser_leave_location(void)
{
    if (browser.mounted) {
        browser.location->offset = browser.offset;
        browser.location->selected = browser.selected;
        if (browser.location == &browser_locations[BROWSER_SD_CARD]) {
            int ret = picocalc_sd_unmount();

            if (ret < 0) {
                LOG_WRN("Could not unmount SD card: %d", ret);
            }
        }
    }
    browser.location = NULL;
    browser.mounted = false;
}

static void browser_show_locations(unsigned int selected)
{
    browser.selected = selected;
    browser.count = ARRAY_SIZE(browser_locations);
    lv_label_set_text(browser.path_label, "Choose a location");
    for (unsigned int i = 0; i < ARRAY_SIZE(browser.rows); i++) {
        lv_obj_set_hidden(browser.rows[i], i >= browser.count);
        if (i < browser.count) {
            lv_label_set_text(browser.rows[i], browser_locations[i].name);
        }
    }
    browser_update_selection();
}

static void browser_open(void)
{
    browser_show_locations(BROWSER_SD_CARD);
    lv_obj_set_hidden(browser.panel, false);
}

static void browser_enter_location(unsigned int index)
{
    struct browser_location *location = &browser_locations[index];
    int ret = index == BROWSER_SD_CARD ? picocalc_sd_mount() : 0;

    browser.location = location;
    browser.mounted = ret == 0;
    if (browser.mounted) {
        ret = browser_load_page(location->offset, location->selected);
        if (browser.mounted && (ret == -ENOENT || ret == -ENOTDIR) &&
            location->path[location->root_length + 1]) {
            location->path[location->root_length + 1] = '\0';
            browser_load_page(0, 0);
        } else if (ret == 0 && browser.offset > 0) {
            browser_load_page(0, 0);
        }
        return;
    }

    lv_label_set_text(browser.path_label, location->name);
    for (unsigned int i = 0; i < ARRAY_SIZE(browser.rows); i++) {
        lv_obj_set_hidden(browser.rows[i], true);
    }
    if (ret == -ENOMEDIUM) {
        lv_label_set_text(browser.footer, "Insert SD card. Left: Back");
    } else {
        lv_label_set_text_fmt(browser.footer, "SD mount failed (%d). Left: Back", ret);
    }
}

static void browser_close(void)
{
    browser_leave_location();
    lv_obj_set_hidden(browser.panel, true);
}

static void browser_copy_file(const char *path)
{
    size_t capacity;
    char *buffer = bc_worksheet_script_buffer(&capacity);
    int bytes = picocalc_script_read_bytes(path, buffer, capacity);

    if (browser_retry_sd(bytes)) {
        bytes = picocalc_script_read_bytes(path, buffer, capacity);
    }
    int ret = bytes;
    if (bytes >= 0) {
        /* Release the SD bus before flash programming takes XIP offline. */
        ret = picocalc_sd_unmount();
        if (ret == 0) {
            ret = picocalc_script_save_to_flash(path, buffer, bytes);
            browser.location->offset = browser.offset;
            browser.location->selected = browser.selected;
            browser_enter_location(BROWSER_SD_CARD);
            if (!browser.mounted) {
                lv_label_set_text(browser.footer, ret == 0 ? "Copied. SD offline. Left: Back"
                                                           : "Copy failed. SD offline. Left: Back");
                return;
            }
        }
    }

    if (ret == 0) {
        lv_label_set_text(browser.footer, "Copied to internal flash");
    } else if (ret == -EFBIG) {
        lv_label_set_text(browser.footer, "Script exceeds 16 KiB");
    } else if (ret == -EILSEQ) {
        lv_label_set_text(browser.footer, "Script contains NUL bytes");
    } else if (ret == -EEXIST) {
        lv_label_set_text(browser.footer, "File already exists in flash");
    } else if (ret == -ENOSPC) {
        lv_label_set_text(browser.footer, "Internal flash is full");
    } else {
        lv_label_set_text_fmt(browser.footer, "Copy failed (%d)", ret);
    }
}

static void browser_delete_file(const char *path)
{
    int ret = fs_unlink(path);

    if (ret < 0) {
        lv_label_set_text_fmt(browser.footer, "Delete failed (%d)", ret);
        return;
    }
    if (browser_load_page(browser.offset, browser.selected) == 0 && browser.offset > 0) {
        browser_load_page(browser.offset - BROWSER_PAGE_SIZE, BROWSER_PAGE_SIZE - 1);
    }
}

static void browser_handle_key(uint8_t key)
{
    bool enter = key == '\r' || key == '\n';
    bool deleting = browser.confirm_delete;

    if (deleting) {
        if (!enter) {
            if (key == KEY_ESCAPE) {
                browser.confirm_delete = false;
                browser_update_selection();
            }
            return;
        }
        browser.confirm_delete = false;
    } else if (key == KEY_ESCAPE) {
        browser_close();
        return;
    }

    bool open = enter || key == KEY_RIGHT;
    struct browser_location *location = browser.location;

    if (!location) {
        if (key == KEY_UP && browser.selected > 0) {
            browser.selected--;
            browser_update_selection();
        } else if (key == KEY_DOWN && browser.selected + 1 < browser.count) {
            browser.selected++;
            browser_update_selection();
        } else if (open) {
            browser_enter_location(browser.selected);
        }
        return;
    }

    if (key == KEY_LEFT || key == '\b') {
        if (!browser.mounted || location->path[location->root_length + 1] == '\0') {
            unsigned int selected = location - browser_locations;

            browser_leave_location();
            browser_show_locations(selected);
        } else {
            char *slash = strrchr(location->path, '/');

            slash[slash == location->path + location->root_length ? 1 : 0] = '\0';
            browser_load_page(0, 0);
        }
    } else if (!browser.mounted) {
        return;
    } else if (key == KEY_UP && browser.selected > 0) {
        browser.selected--;
        browser_update_selection();
    } else if (key == KEY_UP && browser.offset > 0) {
        browser_load_page(browser.offset - BROWSER_PAGE_SIZE, BROWSER_PAGE_SIZE - 1);
    } else if (key == KEY_DOWN && browser.selected + 1 < browser.count) {
        browser.selected++;
        browser_update_selection();
    } else if (key == KEY_DOWN && browser.more) {
        browser_load_page(browser.offset + BROWSER_PAGE_SIZE, 0);
    } else if ((open || key == KEY_F2 || key == KEY_DELETE) && browser.count > 0) {
        const struct fs_dirent *entry = &browser.entries[browser.selected];
        bool file = entry->type == FS_DIR_ENTRY_FILE;
        bool internal = location == &browser_locations[BROWSER_INTERNAL_FLASH];

        if (key == KEY_DELETE) {
            if (file && internal) {
                browser.confirm_delete = true;
                lv_label_set_text(browser.footer, "Delete? Enter: Yes  Esc: No");
            }
            return;
        }
        if ((key == KEY_F2 && (!file || internal)) || (key == KEY_RIGHT && file)) {
            return;
        }

        char path[BROWSER_PATH_CAPACITY];
        const char *separator = location->path[strlen(location->path) - 1] == '/' ? "" : "/";
        int length = snprintf(path, sizeof(path), "%s%s%s", location->path, separator, entry->name);

        if (length < 0 || (size_t)length >= sizeof(path)) {
            lv_label_set_text(browser.footer, "Path is too long");
            return;
        }
        if (deleting) {
            browser_delete_file(path);
        } else if (key == KEY_F2) {
            browser_copy_file(path);
        } else if (entry->type == FS_DIR_ENTRY_DIR) {
            strcpy(location->path, path);
            browser_load_page(0, 0);
        } else {
            browser_run_script(path, entry->name);
        }
    }
}

static void create_browser(lv_obj_t *screen)
{
    const int bars_height = active_theme->layout.title_height + active_theme->layout.menu_height;

    browser.panel = lv_obj_create(screen);
    lv_obj_set_size(browser.panel, active_theme->layout.dialog_width, LV_SIZE_CONTENT);
    lv_obj_align(browser.panel, LV_ALIGN_TOP_MID, 0,
                 bars_height + active_theme->layout.browser_section_gap);
    lv_obj_add_style(browser.panel, &palette_styles[STYLE_SURFACE], LV_PART_MAIN);
    lv_obj_set_flex_flow(browser.panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(browser.panel, active_theme->layout.browser_padding, 0);
    lv_obj_set_style_pad_row(browser.panel, active_theme->layout.browser_section_gap, 0);
    lv_obj_set_scrollable(browser.panel, false);

    add_label(browser.panel, "Open Script", STYLE_RESULT);
    browser.path_label = add_label(browser.panel, "", STYLE_TEXT);
    lv_obj_set_width(browser.path_label, LV_PCT(100));
    lv_label_set_long_mode(browser.path_label, LV_LABEL_LONG_MODE_DOTS);

    lv_obj_t *rows = lv_obj_create(browser.panel);

    lv_obj_set_size(rows, LV_PCT(100),
                    active_theme->layout.browser_row_height * ARRAY_SIZE(browser.rows));
    lv_obj_set_style_bg_opa(rows, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(rows, 0, 0);
    lv_obj_set_style_pad_all(rows, 0, 0);
    lv_obj_set_scrollable(rows, false);

    for (unsigned int i = 0; i < ARRAY_SIZE(browser.rows); i++) {
        lv_obj_t *row = add_label(rows, "", STYLE_MENU_ITEM);

        browser.rows[i] = row;
        lv_obj_set_size(row, LV_PCT(100), active_theme->layout.browser_row_height);
        lv_label_set_long_mode(row, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_style_pad_top(row, active_theme->layout.browser_row_text_top, 0);
        lv_obj_set_style_pad_left(row, active_theme->layout.menu_row_text_left, 0);
        lv_obj_set_y(row, active_theme->layout.browser_row_height * i);
    }

    browser.footer = add_label(browser.panel, "", STYLE_TEXT);
    lv_obj_set_width(browser.footer, LV_PCT(100));
    lv_label_set_long_mode(browser.footer, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_hidden(browser.panel, true);
}

static int select_worksheet(enum bc_worksheet_mode mode)
{
    int ret = bc_worksheet_activate(mode);

    if (ret < 0 || worksheet_mode == mode) {
        return ret;
    }

    strcpy(drafts[worksheet_mode], lv_textarea_get_text(input));
    lv_obj_set_hidden(histories[worksheet_mode], true);
    worksheet_mode = mode;
    lv_obj_set_hidden(histories[worksheet_mode], false);
    lv_label_set_text(title, mode == BC_WORKSHEET_BC ? "PicoCalc CAS(BC)" : "PicoCalc CAS(DC)");
    lv_textarea_set_placeholder_text(input, mode == BC_WORKSHEET_BC ? "Enter a bc expression"
                                                                  : "Enter dc commands");
    lv_textarea_set_text(input, drafts[worksheet_mode]);
    return 0;
}

static void update_menu(void)
{
    lv_obj_set_hidden(menu_popup, !menu_open);
    for (unsigned int i = 0; i < ARRAY_SIZE(menus); i++) {
        lv_obj_set_style_bg_opa(menu_titles[i],
                               menu_open && i == selected_menu ? LV_OPA_COVER : LV_OPA_TRANSP,
                               0);
    }
    if (!menu_open) {
        return;
    }

    lv_obj_set_width(menu_popup, selected_menu == MENU_HELP
                                     ? active_theme->layout.help_menu_popup_width
                                     : active_theme->layout.menu_popup_width);
    lv_obj_set_x(menu_popup, active_theme->layout.menu_inset +
                 (active_theme->layout.menu_tab_width + active_theme->layout.menu_tab_gap) * selected_menu);
    lv_obj_set_height(menu_popup, active_theme->layout.menu_popup_vertical_inset +
                      active_theme->layout.menu_row_height * menus[selected_menu].item_count);
    for (unsigned int i = 0; i < ARRAY_SIZE(menu_items); i++) {
        bool visible = i < menus[selected_menu].item_count;

        lv_obj_set_hidden(menu_items[i], !visible);
        if (visible) {
            lv_label_set_text(menu_items[i], menus[selected_menu].items[i]);
            lv_obj_set_style_bg_opa(menu_items[i],
                                   i == selected_item ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        }
    }
}

static void show_psram_progress(bool reading, uint32_t bytes_done, uint32_t total)
{
    lv_label_set_text_fmt(detail_body, "%s PSRAM\n%u / %u KiB",
                          reading ? "Reading and verifying" : "Writing",
                          bytes_done / 1024U, total / 1024U);
    lv_refr_now(NULL);
}

static void show_psram_benchmark(void)
{
    struct picocalc_psram_benchmark result;

    lv_obj_set_height(detail, active_theme->layout.help_dialog_height);
    lv_obj_set_scrollable(detail, false);
    lv_label_set_text(detail_title, "PSRAM Benchmark");
    lv_label_set_text(detail_body, "Starting benchmark...");
    lv_obj_set_hidden(detail, false);
    lv_obj_scroll_to_y(detail, 0, LV_ANIM_OFF);
    int ret = picocalc_psram_benchmark(&result, show_psram_progress);

    if (ret == 0) {
        lv_label_set_text_fmt(detail_body, "Verified last %u MiB\nWrite: %u KiB/s\n"
                                          "Read: %u KiB/s\nEsc to close",
                              result.bytes_verified / (1024U * 1024U),
                              result.write_kib_per_sec, result.read_kib_per_sec);
    } else if (ret == -ENODEV) {
        lv_label_set_text(detail_body, "PSRAM not detected.\nEsc to close");
    } else if (ret == -EILSEQ) {
        lv_label_set_text_fmt(detail_body, "Data mismatch at 0x%06x.\nEsc to close",
                              result.failed_offset);
    } else {
        lv_label_set_text_fmt(detail_body, "PSRAM transfer failed (%d).\nEsc to close", ret);
    }
}

static void apply_fonts(void)
{
    for (unsigned int i = 0; i < FONT_ROLE_COUNT; i++) {
        const lv_font_t *font = current_fonts[i] == FONT_CHICAGO_KARE
                                    ? &chicago_kare_18 : LV_FONT_DEFAULT;

        lv_style_set_text_font(&font_styles[i], font);
        lv_obj_report_style_change(&font_styles[i]);
    }
}

static void load_preferences(void)
{
    int ret = settings_subsys_init();

    if (ret < 0) {
        LOG_WRN("Could not initialize settings (%d)", ret);
        return;
    }

    uint8_t theme;
    uint8_t fonts[FONT_ROLE_COUNT];

    if (settings_load_one(THEME_SETTINGS_KEY, &theme, sizeof(theme)) == sizeof(theme) &&
        theme < THEME_COUNT) {
        current_theme = theme;
        LOG_INF("Restored theme: %s", theme_names[theme]);
    }
    if (settings_load_one(FONTS_SETTINGS_KEY, fonts, sizeof(fonts)) == sizeof(fonts) &&
        fonts[FONT_SYSTEM] < FONT_COUNT && fonts[FONT_CONTENT] < FONT_COUNT) {
        memcpy(current_fonts, fonts, sizeof(fonts));
    }
}

static bool save_preference(const char *key, const uint8_t *value, size_t size)
{
    uint8_t saved[FONT_ROLE_COUNT];
    int ret = settings_save_one(key, value, size);

    if (ret < 0) {
        LOG_WRN("Could not save %s (%d)", key, ret);
        return false;
    }

    ssize_t length = settings_load_one(key, saved, size);

    if (length != (ssize_t)size || memcmp(value, saved, size) != 0) {
        LOG_WRN("Could not verify %s (size %zd)", key, length);
        return false;
    }
    return true;
}

static void update_setting_dialog(void)
{
    const char *first = setting_dialog.row == 0 ? ">" : " ";
    const char *second = setting_dialog.row == 1 ? ">" : " ";

    if (setting_dialog.item == SETTING_THEME) {
        lv_label_set_text_fmt(detail_body, "%s Light\n%s Dark\n\nUp/Down select\nEnter save   Esc cancel",
                              first, second);
    } else {
        lv_label_set_text_fmt(detail_body,
                              "%s System: %s\n%s Content: %s\n\nUp/Down select\nLeft/Right change font\n"
                              "Enter save   Esc cancel",
                              first, font_names[setting_dialog.fonts[FONT_SYSTEM]],
                              second, font_names[setting_dialog.fonts[FONT_CONTENT]]);
    }
}

static void open_setting_dialog(enum setting_menu_item item)
{
    setting_dialog.open = true;
    setting_dialog.item = item;
    setting_dialog.row = item == SETTING_THEME ? current_theme : FONT_SYSTEM;
    memcpy(setting_dialog.fonts, current_fonts, sizeof(current_fonts));
    lv_obj_set_height(detail, active_theme->layout.help_dialog_height);
    lv_obj_set_scrollable(detail, false);
    lv_label_set_text(detail_title, menus[MENU_SETTING].items[item]);
    update_setting_dialog();
    lv_obj_set_hidden(detail, false);
    lv_obj_scroll_to_y(detail, 0, LV_ANIM_OFF);
}

static void handle_setting_key(uint8_t key)
{
    if (key == KEY_ESCAPE) {
        setting_dialog.open = false;
        lv_obj_set_hidden(detail, true);
    } else if (key == KEY_UP || key == KEY_DOWN) {
        setting_dialog.row = 1 - setting_dialog.row;
        update_setting_dialog();
    } else if (setting_dialog.item == SETTING_FONT && (key == KEY_LEFT || key == KEY_RIGHT)) {
        uint8_t *font = &setting_dialog.fonts[setting_dialog.row];

        *font = (*font + (key == KEY_RIGHT ? 1 : FONT_COUNT - 1)) % FONT_COUNT;
        update_setting_dialog();
    } else if (key == '\r' || key == '\n') {
        bool saved;

        if (setting_dialog.item == SETTING_THEME) {
            uint8_t theme = setting_dialog.row;

            saved = save_preference(THEME_SETTINGS_KEY, &theme, sizeof(theme));
            if (saved) {
                current_theme = theme;
                apply_palette(theme == THEME_DARK ? &ui_dark_colors : &active_theme->colors);
                LOG_INF("Saved theme: %s", theme_names[theme]);
            }
        } else {
            saved = save_preference(FONTS_SETTINGS_KEY, setting_dialog.fonts,
                                    sizeof(setting_dialog.fonts));
            if (saved) {
                memcpy(current_fonts, setting_dialog.fonts, sizeof(current_fonts));
                apply_fonts();
            }
        }
        if (saved) {
            setting_dialog.open = false;
            lv_obj_set_hidden(detail, true);
        } else {
            lv_label_set_text(detail_body, "Could not save settings.\nEnter retry   Esc cancel");
        }
    }
}

static void activate_menu_item(void)
{
    menu_open = false;
    update_menu();

    if (selected_menu == MENU_SETTING) {
        open_setting_dialog(selected_item);
        return;
    }

    if (selected_menu == MENU_FILE && selected_item == FILE_OPEN) {
        browser_open();
        return;
    }

    if (selected_menu == MENU_FILE && (selected_item == FILE_BC || selected_item == FILE_DC)) {
        int ret = select_worksheet(selected_item == FILE_BC ? BC_WORKSHEET_BC : BC_WORKSHEET_DC);

        if (ret < 0) {
            lv_obj_set_height(detail, active_theme->layout.dialog_height);
            lv_obj_set_scrollable(detail, false);
            lv_label_set_text(detail_title, "Worksheet switch failed");
            lv_label_set_text_fmt(detail_body, "PSRAM session error (%d).\nEsc to close", ret);
            lv_obj_set_hidden(detail, false);
            lv_obj_scroll_to_y(detail, 0, LV_ANIM_OFF);
        }
        return;
    }

    if (selected_menu == MENU_FILE && selected_item == FILE_GRAPH) {
        picocalc_graph_open(active_colors);
        return;
    }

    if (selected_menu == MENU_HELP && selected_item == HELP_PSRAM_BENCHMARK) {
        show_psram_benchmark();
        return;
    }

    bool show_reference = selected_menu == MENU_HELP && selected_item != HELP_ABOUT;

    lv_obj_set_height(detail, active_theme->layout.help_dialog_height);
    lv_obj_set_scrollable(detail, show_reference);
    if (show_reference) {
        bool dc_help = selected_item == HELP_DC;

        lv_label_set_text(detail_title, dc_help ? "DC Commands" : "BC Functions");
        lv_label_set_text_static(detail_body, dc_help ? dc_help_text : bc_help_text);
    } else {
        lv_label_set_text(detail_title, "PicoCalc CAS");
        lv_label_set_text_fmt(detail_body,
                              "Calculator worksheet for PicoCalc.\n"
                              "Zephyr " KERNEL_VERSION_STRING "\n"
                              "LVGL %d.%d.%d\n"
                              "Press Esc to return.",
                              LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
    }
    lv_obj_set_hidden(detail, false);
    lv_obj_update_layout(detail);
    lv_obj_scroll_to_y(detail, 0, LV_ANIM_OFF);
}

static void handle_menu_key(uint8_t key)
{
    switch (key) {
    case KEY_ESCAPE:
        menu_open = false;
        break;
    case KEY_LEFT:
        selected_menu = (selected_menu + ARRAY_SIZE(menus) - 1) % ARRAY_SIZE(menus);
        selected_item = 0;
        break;
    case KEY_RIGHT:
        selected_menu = (selected_menu + 1) % ARRAY_SIZE(menus);
        selected_item = 0;
        break;
    case KEY_UP:
        selected_item = (selected_item + menus[selected_menu].item_count - 1) %
                        menus[selected_menu].item_count;
        break;
    case KEY_DOWN:
        selected_item = (selected_item + 1) % menus[selected_menu].item_count;
        break;
    case '\r':
    case '\n':
        activate_menu_item();
        return;
    default:
        return;
    }
    update_menu();
}

static void create_menus(lv_obj_t *screen)
{
    lv_obj_t *bar = lv_obj_create(screen);

    lv_obj_set_size(bar, LV_PCT(100), active_theme->layout.menu_height);
    lv_obj_set_pos(bar, 0, active_theme->layout.title_height);
    lv_obj_add_style(bar, &palette_styles[STYLE_MENU_BAR], LV_PART_MAIN);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 0, 0);
    lv_obj_set_scrollable(bar, false);

    for (unsigned int i = 0; i < ARRAY_SIZE(menus); i++) {
        int tab_x = active_theme->layout.menu_inset +
                    (active_theme->layout.menu_tab_width + active_theme->layout.menu_tab_gap) * i;

        menu_titles[i] = add_label(bar, menus[i].title, STYLE_MENU_ITEM);
        lv_obj_set_pos(menu_titles[i], tab_x, active_theme->layout.menu_tab_top);
        lv_obj_set_size(menu_titles[i], active_theme->layout.menu_tab_width,
                        active_theme->layout.menu_tab_height);
        lv_obj_set_style_pad_top(menu_titles[i], active_theme->layout.menu_tab_text_top, 0);
        lv_obj_set_style_text_align(menu_titles[i], LV_TEXT_ALIGN_CENTER, 0);
    }

    lv_obj_t *hint = add_label(bar, "Esc: Menu", STYLE_MENU_ITEM);
    lv_obj_align(hint, LV_ALIGN_RIGHT_MID, -active_theme->layout.menu_inset, 0);

    menu_popup = lv_obj_create(screen);
    lv_obj_set_width(menu_popup, active_theme->layout.menu_popup_width);
    lv_obj_set_y(menu_popup, active_theme->layout.title_height + active_theme->layout.menu_height);
    lv_obj_add_style(menu_popup, &palette_styles[STYLE_SURFACE], LV_PART_MAIN);
    lv_obj_add_style(menu_popup, &palette_styles[STYLE_ACCENT], LV_PART_MAIN);
    lv_obj_set_style_pad_all(menu_popup, active_theme->layout.menu_popup_padding, 0);
    lv_obj_set_scrollable(menu_popup, false);

    for (unsigned int i = 0; i < ARRAY_SIZE(menu_items); i++) {
        menu_items[i] = add_label(menu_popup, "", STYLE_MENU_ITEM);
        lv_obj_set_pos(menu_items[i], 0, active_theme->layout.menu_row_height * i);
        lv_obj_set_size(menu_items[i], LV_PCT(100), active_theme->layout.menu_row_height);
        lv_obj_set_style_pad_top(menu_items[i], active_theme->layout.menu_row_text_top, 0);
        lv_obj_set_style_pad_left(menu_items[i], active_theme->layout.menu_row_text_left, 0);
    }
    update_menu();
}

static lv_obj_t *add_history_entry(const char *description)
{
    lv_obj_t *history = histories[worksheet_mode];

    if (lv_obj_get_child_count(history) >= WORKSHEET_HISTORY_ENTRIES) {
        lv_obj_delete(lv_obj_get_child(history, 0));
    }

    lv_obj_t *entry = lv_obj_create(history);

    lv_obj_set_size(entry, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(entry, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(entry, active_theme->layout.entry_padding, 0);
    lv_obj_set_style_pad_row(entry, active_theme->layout.entry_line_gap, 0);
    lv_obj_set_style_radius(entry, active_theme->layout.entry_radius, 0);
    lv_obj_set_style_border_width(entry, 0, 0);
    lv_obj_add_style(entry, &palette_styles[STYLE_SURFACE], LV_PART_MAIN);
    lv_obj_set_scrollable(entry, false);

    lv_obj_t *question = add_label(entry, description, STYLE_TEXT);
    lv_obj_add_style(question, &font_styles[FONT_CONTENT], LV_PART_MAIN);
    lv_obj_set_width(question, LV_PCT(100));
    lv_label_set_long_mode(question, LV_LABEL_LONG_MODE_WRAP);

    return entry;
}

static void scroll_to_entry(lv_obj_t *entry)
{
    lv_obj_update_layout(histories[worksheet_mode]);
    lv_obj_scroll_to_view(entry, LV_ANIM_OFF);
}

static void add_history_result(lv_obj_t *entry, const char *text, bool failed)
{
    if (*text) {
        lv_obj_t *result = add_label(entry, text, failed ? STYLE_ERROR : STYLE_RESULT);

        lv_obj_add_style(result, &font_styles[FONT_CONTENT], LV_PART_MAIN);
        lv_obj_set_width(result, LV_PCT(100));
        lv_label_set_long_mode(result, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_align(result, LV_TEXT_ALIGN_RIGHT, 0);
    }
}

static unsigned int newest_history_view(void)
{
    unsigned int count = worksheet_history_count(worksheet_mode);

    return count > HISTORY_VIEW_ENTRIES ? count - HISTORY_VIEW_ENTRIES : 0;
}

static void show_history_view(unsigned int first, bool bottom)
{
    lv_obj_t *history = histories[worksheet_mode];
    unsigned int end = MIN(first + HISTORY_VIEW_ENTRIES, worksheet_history_count(worksheet_mode));
    struct worksheet_history_entry record;

    lv_obj_clean(history);
    history_views[worksheet_mode].first = first;
    for (unsigned int i = first; i < end; i++) {
        int ret = worksheet_history_read(worksheet_mode, i, &record);

        if (ret < 0) {
            lv_obj_t *entry = add_history_entry("Could not read PSRAM history");

            add_history_result(entry, "Try scrolling again.", true);
            LOG_WRN_RATELIMIT("Could not read PSRAM history: %d", ret);
            break;
        }
        lv_obj_t *entry = add_history_entry(record.description);

        add_history_result(entry, record.output, record.failed);
    }
    lv_obj_update_layout(history);
    lv_obj_scroll_to_y(history, bottom ? lv_obj_get_scroll_bottom(history) +
                                            lv_obj_get_scroll_y(history) : 0, LV_ANIM_OFF);
}

static void scroll_history(bool up)
{
    lv_obj_t *history = histories[worksheet_mode];
    unsigned int first = history_views[worksheet_mode].first;
    unsigned int newest = newest_history_view();
    int step = active_theme->layout.history_scroll_step;

    if (!history_views[worksheet_mode].use_sram) {
        if (up && first > 0 && lv_obj_get_scroll_top(history) <= 0) {
            show_history_view(first > HISTORY_VIEW_ENTRIES - 1
                                  ? first - (HISTORY_VIEW_ENTRIES - 1) : 0, true);
            return;
        }
        if (!up && first < newest && lv_obj_get_scroll_bottom(history) <= 0) {
            show_history_view(MIN(first + HISTORY_VIEW_ENTRIES - 1, newest), false);
            return;
        }
    }
    lv_obj_scroll_by(history, 0, up ? step : -step, LV_ANIM_OFF);
}

static void evaluate_entry(lv_obj_t *entry, const char *description, const char *statement,
                           bool show_reset)
{
    static char answer[WORKSHEET_HISTORY_OUTPUT_CAPACITY];
    enum bc_worksheet_result status = bc_worksheet_eval(worksheet_mode, statement,
                                                       answer, sizeof(answer));
    const char *result_text = answer;
    bool failed = status == BC_WORKSHEET_ERROR;

    if (failed) {
        int ret = picocalc_snd_play_wav(DEVICE_DT_GET(DT_NODELABEL(speakers)), error_wav,
                                      sizeof(error_wav));

        if (ret < 0 && ret != -EBUSY) {
            LOG_WRN_RATELIMIT("Could not play calculation error sound: %d", ret);
        }
    }

    if (show_reset && status == BC_WORKSHEET_QUIT && *result_text == '\0') {
        result_text = "Session reset";
    }
    while (*result_text == '\n') {
        result_text++;
    }

    if (!history_views[worksheet_mode].use_sram) {
        int ret = worksheet_history_append(worksheet_mode, description, result_text, failed);

        if (ret == 0) {
            show_history_view(newest_history_view(), true);
            return;
        }
        history_views[worksheet_mode].use_sram = true;
        LOG_WRN("Using SRAM for worksheet history: %d", ret);
    }
    add_history_result(entry, result_text, failed);
    scroll_to_entry(entry);
}

static void submit_expression(void)
{
    const char *expression = lv_textarea_get_text(input);

    while (isspace((unsigned char)*expression)) {
        expression++;
    }
    if (*expression == '\0') {
        return;
    }

    char statement[MAX_EXPRESSION_LENGTH + 2];

    snprintf(statement, sizeof(statement), "%s\n", expression);
    lv_obj_t *entry = add_history_entry(expression);

    evaluate_entry(entry, expression, statement, true);
    lv_textarea_set_text(input, "");
}

static void browser_run_script(const char *path, const char *name)
{
    size_t capacity;
    char *script = bc_worksheet_script_buffer(&capacity);
    enum bc_worksheet_mode mode = picocalc_script_type(name) == PICOCALC_DC_SCRIPT
                                  ? BC_WORKSHEET_DC : BC_WORKSHEET_BC;
    int ret = picocalc_script_read_script(path, script, capacity);

    if (browser_retry_sd(ret)) {
        ret = picocalc_script_read_script(path, script, capacity);
    }
    if (ret == -ENOENT && browser.mounted &&
        browser.location == &browser_locations[BROWSER_SD_CARD]) {
        int count = browser_load_page(browser.offset, browser.selected);

        if (count == 0 && browser.offset > 0) {
            count = browser_load_page(0, 0);
        }
        if (count > 0) {
            lv_label_set_text(browser.footer, "File missing. List refreshed");
        }
        return;
    }
    if (ret < 0) {
        if (ret == -EFBIG) {
            lv_label_set_text(browser.footer, "Script exceeds 16 KiB");
        } else if (ret == -EILSEQ) {
            lv_label_set_text(browser.footer, "Script contains NUL bytes");
        } else {
            lv_label_set_text_fmt(browser.footer, "Could not load script (%d)", ret);
        }
        return;
    }

    char description[WORKSHEET_HISTORY_DESCRIPTION_CAPACITY];

    snprintf(description, sizeof(description), "load '%s' file", name);
    ret = select_worksheet(mode);
    if (ret < 0) {
        lv_label_set_text_fmt(browser.footer, "PSRAM session error (%d)", ret);
        return;
    }
    browser_close();
    lv_obj_t *entry = add_history_entry(description);

    scroll_to_entry(entry);
    lv_refr_now(NULL);
    evaluate_entry(entry, description, script, false);
}

static lv_obj_t *create_history(lv_obj_t *screen)
{
    lv_obj_t *history = lv_obj_create(screen);

    lv_obj_set_size(history, LV_PCT(100), active_theme->layout.history_height);
    lv_obj_align(history, LV_ALIGN_TOP_MID, 0,
                 active_theme->layout.title_height + active_theme->layout.menu_height);
    lv_obj_set_flex_flow(history, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(history, LV_DIR_VER);
    lv_obj_set_style_bg_opa(history, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(history, 0, 0);
    lv_obj_set_style_radius(history, 0, 0);
    lv_obj_set_style_pad_all(history, active_theme->layout.history_padding, 0);
    lv_obj_set_style_pad_row(history, active_theme->layout.history_entry_gap, 0);
    return history;
}

void picocalc_ui_init(const struct picocalc_theme *theme)
{
    lv_obj_t *screen = lv_screen_active();

    active_theme = theme;
    for (unsigned int i = 0; i < ARRAY_SIZE(palette_styles); i++) {
        lv_style_init(&palette_styles[i]);
    }
    for (unsigned int i = 0; i < ARRAY_SIZE(font_styles); i++) {
        lv_style_init(&font_styles[i]);
    }
    load_preferences();
    apply_fonts();
    apply_palette(current_theme == THEME_DARK ? &ui_dark_colors : &theme->colors);

    lv_obj_add_style(screen, &palette_styles[STYLE_SCREEN], LV_PART_MAIN);
    lv_obj_set_scrollable(screen, false);

    lv_obj_t *header = lv_obj_create(screen);

    lv_obj_set_size(header, LV_PCT(100), active_theme->layout.title_height);
    lv_obj_align(header, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_add_style(header, &palette_styles[STYLE_TITLE], LV_PART_MAIN);
    lv_obj_set_style_radius(header, 0, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_all(header, 0, 0);
    lv_obj_set_scrollable(header, false);

    title = add_label(header, "PicoCalc CAS(BC)", STYLE_TITLE);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, active_theme->layout.title_inset, 0);

    battery_text = add_label(header, "--%", STYLE_TITLE);
    lv_obj_set_width(battery_text, active_theme->layout.battery_text_width);
    lv_obj_set_style_text_align(battery_text, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(battery_text, LV_ALIGN_RIGHT_MID, -active_theme->layout.title_inset, 0);

    battery_icon = add_label(header, LV_SYMBOL_BATTERY_EMPTY, STYLE_TITLE);
    lv_obj_set_style_text_font(battery_icon, LV_FONT_DEFAULT, 0);
    lv_obj_align(battery_icon, LV_ALIGN_RIGHT_MID, -active_theme->layout.battery_icon_inset, 0);
    charging_icon = add_label(header, LV_SYMBOL_CHARGE, STYLE_CHARGING);
    lv_obj_set_style_text_font(charging_icon, LV_FONT_DEFAULT, 0);
    lv_obj_align(charging_icon, LV_ALIGN_RIGHT_MID, -active_theme->layout.charging_icon_inset, 0);
    lv_obj_set_hidden(charging_icon, true);

    histories[BC_WORKSHEET_BC] = create_history(screen);
    histories[BC_WORKSHEET_DC] = create_history(screen);
    lv_obj_set_hidden(histories[BC_WORKSHEET_DC], true);

    input = lv_textarea_create(screen);
    lv_obj_add_style(input, &font_styles[FONT_CONTENT], LV_PART_MAIN);
    lv_textarea_set_one_line(input, true);
    lv_textarea_set_max_length(input, MAX_EXPRESSION_LENGTH);
    lv_textarea_set_placeholder_text(input, "Enter a bc expression");
    lv_obj_set_size(input, active_theme->layout.input_width, active_theme->layout.input_height);
    lv_obj_align(input, LV_ALIGN_BOTTOM_MID, 0, -active_theme->layout.input_bottom_inset);
    lv_obj_add_style(input, &palette_styles[STYLE_SURFACE], LV_PART_MAIN);
    lv_obj_add_style(input, &palette_styles[STYLE_TEXT], LV_PART_MAIN);
    lv_obj_add_style(input, &palette_styles[STYLE_PLACEHOLDER], LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_style(input, &palette_styles[STYLE_ACCENT], LV_PART_MAIN);
    lv_obj_add_style(input, &palette_styles[STYLE_ACCENT], LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_style_anim_duration(input, active_theme->layout.cursor_blink_ms,
                                   LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_state(input, LV_STATE_FOCUSED, true);

    detail = lv_obj_create(screen);
    lv_obj_set_size(detail, active_theme->layout.dialog_width, active_theme->layout.dialog_height);
    lv_obj_center(detail);
    lv_obj_add_style(detail, &palette_styles[STYLE_SURFACE], LV_PART_MAIN);
    lv_obj_set_scroll_dir(detail, LV_DIR_VER);
    lv_obj_set_scrollable(detail, false);
    detail_title = add_label(detail, "", STYLE_RESULT);
    detail_body = add_label(detail, "", STYLE_TEXT);
    lv_obj_set_width(detail_body, LV_PCT(100));
    lv_obj_align(detail_body, LV_ALIGN_TOP_LEFT, 0, active_theme->layout.dialog_body_top);
    lv_obj_set_hidden(detail, true);

    create_browser(screen);
    create_menus(screen);
    picocalc_graph_init(screen, active_theme, &font_styles[FONT_SYSTEM],
                        &font_styles[FONT_CONTENT]);
}

void picocalc_ui_handle_key(uint8_t key)
{
    if (picocalc_graph_handle_key(key)) {
        lv_obj_set_state(input, LV_STATE_FOCUSED, !picocalc_graph_is_open());
        return;
    }

    if (menu_open) {
        handle_menu_key(key);
    } else if (setting_dialog.open) {
        handle_setting_key(key);
    } else if (!lv_obj_is_hidden(browser.panel)) {
        browser_handle_key(key);
    } else if (!lv_obj_is_hidden(detail)) {
        if (key == KEY_ESCAPE || key == '\r' || key == '\n') {
            lv_obj_set_hidden(detail, true);
        } else if (key == KEY_UP || key == KEY_DOWN) {
            int step = active_theme->layout.history_scroll_step;

            lv_obj_scroll_by(detail, 0, key == KEY_UP ? step : -step, LV_ANIM_OFF);
        }
    } else if (key == KEY_ESCAPE) {
        selected_menu = MENU_FILE;
        selected_item = 0;
        menu_open = true;
        update_menu();
    } else if (key == '\b') {
        lv_textarea_delete_char(input);
    } else if (key == '\r' || key == '\n') {
        submit_expression();
    } else if (key == KEY_LEFT) {
        lv_textarea_cursor_left(input);
    } else if (key == KEY_RIGHT) {
        lv_textarea_cursor_right(input);
    } else if (key == KEY_UP || key == KEY_DOWN) {
        scroll_history(key == KEY_UP);
    } else if (key >= ' ' && key <= '~') {
        lv_textarea_add_char(input, key);
    }

    lv_obj_set_state(input, LV_STATE_FOCUSED,
                     !menu_open && !picocalc_graph_is_open() && lv_obj_is_hidden(detail) && lv_obj_is_hidden(browser.panel));
}

void picocalc_ui_set_battery(int percent, bool charging)
{
    static const char *const icons[] = {
        LV_SYMBOL_BATTERY_EMPTY, LV_SYMBOL_BATTERY_1, LV_SYMBOL_BATTERY_2,
        LV_SYMBOL_BATTERY_3, LV_SYMBOL_BATTERY_FULL,
    };
    static int displayed_percent = -1;
    static bool displayed_charging;

    if (percent < 0 || percent > 100) {
        percent = -1;
        charging = false;
    }
    if (percent == displayed_percent && charging == displayed_charging) {
        return;
    }
    displayed_percent = percent;
    displayed_charging = charging;

    if (percent < 0) {
        lv_label_set_text(battery_text, "--%");
    } else {
        lv_label_set_text_fmt(battery_text, "%d%%", percent);
    }

    lv_label_set_text(battery_icon, charging || percent < 0
                                      ? LV_SYMBOL_BATTERY_EMPTY : icons[(percent + 12) / 25]);
    lv_obj_set_hidden(charging_icon, !charging);
}

void picocalc_ui_update(void)
{
    lv_timer_handler();
}
