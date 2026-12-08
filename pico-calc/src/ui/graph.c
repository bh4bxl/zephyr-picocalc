/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#include "graph.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/sys/util.h>

#include "bc/bc_worksheet.h"
#include "keyboard_key.h"

#define GRAPH_EXPRESSION_LENGTH 128
#define GRAPH_SAMPLE_COUNT 145
#define GRAPH_INITIAL_RANGE 10000
#define GRAPH_MIN_RANGE 125
#define GRAPH_MAX_RANGE 640000
#define GRAPH_CENTER_LIMIT 10000000

static struct {
    const struct picocalc_theme *theme;
    const struct picocalc_theme_colors *colors;
    lv_obj_t *dialog;
    lv_obj_t *input;
    lv_obj_t *message;
    lv_obj_t *window;
    lv_obj_t *equation;
    lv_obj_t *plot;
    lv_obj_t *range_label;
    int range;
    int center_x;
    int center_y;
    double samples[GRAPH_SAMPLE_COUNT];
} graph;

static bool expression_allowed(const char *expr)
{
    static const char *const names[] = {
        "x", "sqrt", "s", "c", "a", "l", "e", "j",
        "sin", "cos", "atan", "log", "exp",
    };

    if (*expr == '\0' || strstr(expr, "/*") || strstr(expr, "++") || strstr(expr, "--")) {
        return false;
    }
    while (*expr) {
        if (islower((unsigned char)*expr)) {
            size_t length = strspn(expr, "abcdefghijklmnopqrstuvwxyz");
            bool allowed = false;

            for (size_t i = 0; i < ARRAY_SIZE(names); i++) {
                if (strlen(names[i]) == length && strncmp(expr, names[i], length) == 0) {
                    allowed = true;
                    break;
                }
            }
            if (!allowed) {
                return false;
            }
            expr += length;
        } else if (strchr("0123456789 .+-*/%^(),", *expr)) {
            expr++;
        } else {
            return false;
        }
    }
    return true;
}

/* Convert fixed-point coordinates to decimal without float printf support. */
static void format_coordinate(char *text, size_t capacity, int coordinate)
{
    snprintf(text, capacity, "%s%d.%03d", coordinate < 0 ? "-" : "", abs(coordinate) / 1000,
             abs(coordinate) % 1000);
}

static bool sample_graph(const char *expr)
{
    char statement[GRAPH_EXPRESSION_LENGTH + 32];
    char output[96];
    char center[16];
    unsigned int valid = 0;

    for (int i = 0; i < GRAPH_SAMPLE_COUNT; i++) {
        graph.samples[i] = NAN;
    }

    /* Aliases use the BC math library's radian and natural logarithm functions. */
    static const char aliases[] =
        "define sin(t) { return(s(t)); }\n"
        "define cos(t) { return(c(t)); }\n"
        "define atan(t) { return(a(t)); }\n"
        "define log(t) { return(l(t)); }\n"
        "define exp(t) { return(e(t)); }\n";

    /* A fresh session bounds memory across edits and zoom operations. */
    bc_worksheet_reset_graph();
    if (bc_worksheet_eval(BC_WORKSHEET_GRAPH, aliases, output, sizeof(output)) != BC_WORKSHEET_OK) {
        return false;
    }

    format_coordinate(center, sizeof(center), graph.center_x);
    snprintf(statement, sizeof(statement), "i=-1; r=%d.%03d; b=%s\n",
             graph.range / 1000, graph.range % 1000, center);
    if (bc_worksheet_eval(BC_WORKSHEET_GRAPH, statement, output, sizeof(output)) != BC_WORKSHEET_OK) {
        return false;
    }

    /* Reuse the same BC constants for every sample. */
    snprintf(statement, sizeof(statement), "i+=1; x=b+(2*i-%d)*r/%d; (%s)\n",
             GRAPH_SAMPLE_COUNT - 1, GRAPH_SAMPLE_COUNT - 1, expr);
    for (int i = 0; i < GRAPH_SAMPLE_COUNT; i++) {
        char *end;

        if (bc_worksheet_eval(BC_WORKSHEET_GRAPH, statement, output, sizeof(output)) ==
            BC_WORKSHEET_OK) {
            const double value = strtod(output, &end);

            if (end != output && *end == '\0' && isfinite(value)) {
                /* Bound off-screen values before projecting them to pixels. */
                const double y = (value * 1000 - graph.center_y) / graph.range;

                graph.samples[i] = CLAMP(y, -1000000.0, 1000000.0);
                valid++;
            }
        }
    }
    return valid > 0;
}

static void draw_graph(lv_event_t *event)
{
    lv_area_t area;
    lv_draw_line_dsc_t line;
    lv_layer_t *layer = lv_event_get_layer(event);

    lv_obj_get_coords(graph.plot, &area);
    const double mid = (area.y1 + area.y2) / 2.0;
    const double height = (area.y2 - area.y1) / 2.0;
    const double step = (double)(area.x2 - area.x1) / (GRAPH_SAMPLE_COUNT - 1);
    const double center = (area.x1 + area.x2) / 2.0;
    const double origin_x = center - graph.center_x * (area.x2 - center) / graph.range;
    const double origin_y = mid + graph.center_y * height / graph.range;

    lv_draw_line_dsc_init(&line);
    line.width = 1;
    line.color = lv_color_hex(graph.colors->placeholder);
    if (abs(graph.center_y) <= graph.range) {
        line.p1 = (lv_point_precise_t){area.x1, origin_y};
        line.p2 = (lv_point_precise_t){area.x2, origin_y};
        lv_draw_line(layer, &line);
    }
    if (abs(graph.center_x) <= graph.range) {
        line.p1 = (lv_point_precise_t){origin_x, area.y1};
        line.p2 = (lv_point_precise_t){origin_x, area.y2};
        lv_draw_line(layer, &line);
    }

    line.width = graph.theme->layout.graph_line_width;
    line.color = lv_color_hex(graph.colors->accent);
    for (int i = 1; i < GRAPH_SAMPLE_COUNT; i++) {
        const double y1 = graph.samples[i - 1];
        const double y2 = graph.samples[i];
        double x1 = area.x1 + (i - 1) * step;
        double x2 = x1 + step;

        if (!isfinite(y1) || !isfinite(y2) || (fabs(y1) > 1 && fabs(y2) > 1)) {
            continue;
        }
        const double clipped1 = CLAMP(y1, -1.0, 1.0);
        const double clipped2 = CLAMP(y2, -1.0, 1.0);

        if (clipped1 != y1) {
            x1 += step * (clipped1 - y1) / (y2 - y1);
        }
        if (clipped2 != y2) {
            x2 -= step * (y2 - clipped2) / (y2 - y1);
        }
        line.p1 = (lv_point_precise_t){x1, mid - clipped1 * height};
        line.p2 = (lv_point_precise_t){x2, mid - clipped2 * height};
        lv_draw_line(layer, &line);
    }
}

static void update_range(const char *message)
{
    char x_min[16], x_max[16], y_min[16], y_max[16];

    format_coordinate(x_min, sizeof(x_min), graph.center_x - graph.range);
    format_coordinate(x_max, sizeof(x_max), graph.center_x + graph.range);
    format_coordinate(y_min, sizeof(y_min), graph.center_y - graph.range);
    format_coordinate(y_max, sizeof(y_max), graph.center_y + graph.range);
    lv_label_set_text_fmt(graph.range_label, "Axes: X %s to %s\nY %s to %s%s",
                          x_min, x_max, y_min, y_max, message);
    lv_obj_invalidate(graph.plot);
}

static lv_obj_t *create_panel(lv_obj_t *screen, int height)
{
    lv_obj_t *panel = lv_obj_create(screen);

    lv_obj_set_size(panel, graph.theme->layout.dialog_width, height);
    lv_obj_center(panel);
    lv_obj_set_scrollable(panel, false);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(panel, graph.theme->layout.graph_padding, 0);
    lv_obj_set_style_pad_row(panel, graph.theme->layout.graph_gap, 0);
    lv_obj_set_hidden(panel, true);
    return panel;
}

static lv_obj_t *create_label(lv_obj_t *panel, const char *text)
{
    lv_obj_t *label = lv_label_create(panel);

    lv_obj_set_width(label, LV_PCT(100));
    lv_label_set_text(label, text);
    return label;
}

void picocalc_graph_init(lv_obj_t *screen, const struct picocalc_theme *theme,
                         lv_style_t *system_font, lv_style_t *content_font)
{
    graph.theme = theme;
    graph.dialog = create_panel(screen, theme->layout.graph_input_height);
    lv_obj_t *heading = create_label(graph.dialog, "Graph equation");
    lv_obj_add_style(heading, system_font, LV_PART_MAIN);
    graph.input = lv_textarea_create(graph.dialog);
    lv_obj_add_style(graph.input, content_font, LV_PART_MAIN);
    lv_obj_set_size(graph.input, LV_PCT(100), theme->layout.input_height);
    lv_textarea_set_one_line(graph.input, true);
    lv_textarea_set_max_length(graph.input, GRAPH_EXPRESSION_LENGTH);
    lv_textarea_set_placeholder_text(graph.input, "y = x^2");
    graph.message = create_label(graph.dialog, "");
    lv_obj_add_style(graph.message, system_font, LV_PART_MAIN);

    graph.window = create_panel(screen, theme->layout.graph_height);
    graph.equation = create_label(graph.window, "");
    lv_obj_add_style(graph.equation, content_font, LV_PART_MAIN);
    lv_label_set_long_mode(graph.equation, LV_LABEL_LONG_DOT);
    graph.plot = lv_obj_create(graph.window);
    lv_obj_remove_style_all(graph.plot);
    lv_obj_set_width(graph.plot, LV_PCT(100));
    lv_obj_set_flex_grow(graph.plot, 1);
    lv_obj_set_scrollable(graph.plot, false);
    lv_obj_add_event_cb(graph.plot, draw_graph, LV_EVENT_DRAW_MAIN, NULL);
    graph.range_label = create_label(graph.window, "");
    lv_obj_add_style(graph.range_label, system_font, LV_PART_MAIN);
    lv_obj_t *hint = create_label(graph.window, "Arrows Pan   +/- Zoom   Esc Exit");
    lv_obj_add_style(hint, system_font, LV_PART_MAIN);
}

void picocalc_graph_open(const struct picocalc_theme_colors *colors)
{
    graph.colors = colors;
    lv_obj_set_style_text_color(graph.dialog, lv_color_hex(colors->text), 0);
    lv_obj_set_style_bg_color(graph.dialog, lv_color_hex(colors->surface), 0);
    lv_obj_set_style_text_color(graph.window, lv_color_hex(colors->text), 0);
    lv_obj_set_style_bg_color(graph.window, lv_color_hex(colors->surface), 0);
    lv_obj_set_style_text_color(graph.input, lv_color_hex(colors->text), 0);
    lv_obj_set_style_bg_color(graph.input, lv_color_hex(colors->screen), 0);
    lv_obj_set_style_border_color(graph.input, lv_color_hex(colors->accent), 0);
    lv_obj_set_style_border_color(graph.input, lv_color_hex(colors->accent),
                                  LV_PART_CURSOR | LV_STATE_FOCUSED);
    lv_obj_set_state(graph.input, LV_STATE_FOCUSED, true);
    lv_label_set_text(graph.message, "Use x. Enter to plot, Esc to cancel.");
    lv_obj_set_hidden(graph.dialog, false);
}

static const char *graph_expression(void)
{
    const char *expr = lv_textarea_get_text(graph.input);

    expr += strspn(expr, " ");
    if (expr[0] == 'y') {
        const char *equals = expr + 1 + strspn(expr + 1, " ");

        if (*equals == '=') {
            expr = equals + 1;
        }
    }
    return expr + strspn(expr, " ");
}

bool picocalc_graph_is_open(void)
{
    return !lv_obj_is_hidden(graph.dialog) || !lv_obj_is_hidden(graph.window);
}

static void move_view(uint8_t key)
{
    const int step = graph.range / 4;
    int range = graph.range;
    int x = graph.center_x;
    int y = graph.center_y;

    switch (key) {
    case KEY_LEFT:
        x = MAX(x - step, -GRAPH_CENTER_LIMIT);
        break;
    case KEY_RIGHT:
        x = MIN(x + step, GRAPH_CENTER_LIMIT);
        break;
    case KEY_UP:
        y = MIN(y + step, GRAPH_CENTER_LIMIT);
        break;
    case KEY_DOWN:
        y = MAX(y - step, -GRAPH_CENTER_LIMIT);
        break;
    case '+':
        range = MAX(range / 2, GRAPH_MIN_RANGE);
        break;
    case '-':
        range = MIN(range * 2, GRAPH_MAX_RANGE);
        break;
    default:
        return;
    }

    if (range != graph.range || x != graph.center_x || y != graph.center_y) {
        graph.range = range;
        graph.center_x = x;
        graph.center_y = y;
        const bool valid = sample_graph(graph_expression());

        update_range(valid ? "" : "\nNo values");
    }
}

bool picocalc_graph_handle_key(uint8_t key)
{
    if (!lv_obj_is_hidden(graph.window)) {
        if (key == KEY_ESCAPE) {
            lv_obj_set_hidden(graph.window, true);
        } else {
            move_view(key);
        }
    } else if (!lv_obj_is_hidden(graph.dialog)) {
        if (key == KEY_ESCAPE) {
            lv_obj_set_hidden(graph.dialog, true);
        } else if (key == '\r' || key == '\n') {
            const char *expr = graph_expression();

            if (!expression_allowed(expr)) {
                lv_label_set_text(graph.message, "Enter a function of x.");
            } else {
                graph.range = GRAPH_INITIAL_RANGE;
                graph.center_x = 0;
                graph.center_y = 0;
                if (sample_graph(expr)) {
                    lv_label_set_text_fmt(graph.equation, "y = %s", expr);
                    update_range("");
                    lv_obj_set_hidden(graph.dialog, true);
                    lv_obj_set_hidden(graph.window, false);
                } else {
                    lv_label_set_text(graph.message, "No numeric values. Check the equation.");
                }
            }
        } else if (key == '\b') {
            lv_textarea_delete_char(graph.input);
        } else if (key == KEY_LEFT) {
            lv_textarea_cursor_left(graph.input);
        } else if (key == KEY_RIGHT) {
            lv_textarea_cursor_right(graph.input);
        } else if (key >= ' ' && key <= '~') {
            lv_textarea_add_char(graph.input, key);
        }
    } else {
        return false;
    }
    return true;
}
