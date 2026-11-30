/*
 * Copyright (c) 2026 BH4BXL
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/display.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#include <picocalc_keyboard.h>

#include "ui/picocalc_ui.h"
#include "ui/theme.h"

LOG_MODULE_REGISTER(picocalc_lvgl, LOG_LEVEL_INF);

#define DISPLAY_NODE DT_CHOSEN(zephyr_display)
#define KEYBOARD_NODE DT_NODELABEL(keyboard)

K_MSGQ_DEFINE(keyboard_text, sizeof(uint8_t), 64, 1);

static void keyboard_event(struct input_event *event, void *user_data)
{
    ARG_UNUSED(user_data);

    if (event->type == INPUT_EV_KEY) {
        LOG_INF("Keyboard code %u %s", event->code,
                event->value ? "pressed" : "released");
    } else if (event->type == INPUT_EV_MSC && event->code == INPUT_MSC_SCAN) {
        uint8_t key = event->value;

        if (k_msgq_put(&keyboard_text, &key, K_NO_WAIT) != 0) {
            LOG_WRN_RATELIMIT("Keyboard text queue is full");
        }
    }
}

INPUT_CALLBACK_DEFINE(DEVICE_DT_GET(KEYBOARD_NODE), keyboard_event, NULL);

int main(void)
{
    const struct device *display = DEVICE_DT_GET(DISPLAY_NODE);
    const struct device *keyboard = DEVICE_DT_GET(KEYBOARD_NODE);

    if (!device_is_ready(display)) {
        LOG_ERR("Display device is not ready");
        return 0;
    }

    LOG_INF("Display ready");

    picocalc_ui_init(&ui_theme);
    display_blanking_off(display);

    while (1) {
        uint8_t key;
        bool charging;

        while (k_msgq_get(&keyboard_text, &key, K_NO_WAIT) == 0) {
            picocalc_ui_handle_key(key);
        }
        int percent = picocalc_keyboard_battery_percent(keyboard, &charging);

        picocalc_ui_set_battery(percent, charging);
        picocalc_ui_update();
        k_sleep(K_MSEC(20));
    }

    return 0;
}
