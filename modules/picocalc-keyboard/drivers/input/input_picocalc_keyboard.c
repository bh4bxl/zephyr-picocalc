/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT picocalc_keyboard

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/input/input.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

#include <picocalc_keyboard.h>

LOG_MODULE_REGISTER(picocalc_keyboard, LOG_LEVEL_INF);

#define KB_REG_VERSION 0x01
#define KB_REG_KEY 0x04
#define KB_REG_FIFO 0x09
#define KB_REG_BATTERY 0x0b
#define KB_BATTERY_PERCENT_MASK 0x7f
#define KB_BATTERY_CHARGING_MASK 0x80
#define KB_BATTERY_POLL_INTERVAL_MS 10000
#define KB_COUNT_MASK 0x1f

#define KB_EVENT_DOWN 0x01
#define KB_EVENT_HOLD 0x02
#define KB_EVENT_UP 0x03

#define KB_REG_DELAY_MS 16
#define KB_POLL_INTERVAL_MS 10
#define KB_RETRY_MIN_MS 50
#define KB_RETRY_MAX_MS 1000
#define KB_STACK_SIZE 1024
#define KB_THREAD_PRIORITY 8

struct picocalc_keyboard_config {
    struct i2c_dt_spec i2c;
};

struct picocalc_keyboard_data {
    struct k_thread thread;
    K_KERNEL_STACK_MEMBER(stack, KB_STACK_SIZE);
    bool pressed[INPUT_KEY_COMPOSE + 1];
    atomic_t battery_status;
};

static int kb_read_register(const struct i2c_dt_spec *i2c, uint8_t reg,
                            uint8_t *buf, size_t len) {
    int ret = i2c_write_dt(i2c, &reg, 1);

    if (ret < 0) {
        return ret;
    }

    /* Required delay for keyboard MCU */
    k_sleep(K_MSEC(KB_REG_DELAY_MS));

    return i2c_read_dt(i2c, buf, len);
}

int picocalc_keyboard_battery_percent(const struct device *dev, bool *charging)
{
    const struct picocalc_keyboard_data *data = dev->data;
    int status = device_is_ready(dev) ? atomic_get(&data->battery_status) : -EAGAIN;

    *charging = status >= 0 && (status & KB_BATTERY_CHARGING_MASK) != 0;
    return status < 0 ? status : status & KB_BATTERY_PERCENT_MASK;
}

static void kb_poll_battery(const struct device *dev)
{
    const struct picocalc_keyboard_config *cfg = dev->config;
    struct picocalc_keyboard_data *data = dev->data;
    uint8_t reply[2];
    int status = -EAGAIN;

    if (kb_read_register(&cfg->i2c, KB_REG_BATTERY, reply, sizeof(reply)) == 0 &&
        reply[0] == KB_REG_BATTERY) {
        int level = reply[1] & KB_BATTERY_PERCENT_MASK;

        if (level <= 100) {
            status = reply[1];
        }
    }
    atomic_set(&data->battery_status, status);
}

static uint16_t kb_map_key(uint8_t key) {
    static const uint16_t letters[] = {
        INPUT_KEY_A, INPUT_KEY_B, INPUT_KEY_C, INPUT_KEY_D, INPUT_KEY_E,
        INPUT_KEY_F, INPUT_KEY_G, INPUT_KEY_H, INPUT_KEY_I, INPUT_KEY_J,
        INPUT_KEY_K, INPUT_KEY_L, INPUT_KEY_M, INPUT_KEY_N, INPUT_KEY_O,
        INPUT_KEY_P, INPUT_KEY_Q, INPUT_KEY_R, INPUT_KEY_S, INPUT_KEY_T,
        INPUT_KEY_U, INPUT_KEY_V, INPUT_KEY_W, INPUT_KEY_X, INPUT_KEY_Y,
        INPUT_KEY_Z,
    };
    static const uint16_t keycodes[UINT8_MAX + 1] = {
        [0x08] = INPUT_KEY_BACKSPACE,  [0x09] = INPUT_KEY_TAB,
        [0x0a] = INPUT_KEY_ENTER,      [0x0d] = INPUT_KEY_ENTER,
        [' '] = INPUT_KEY_SPACE,       ['\''] = INPUT_KEY_APOSTROPHE,
        ['"'] = INPUT_KEY_APOSTROPHE,  [','] = INPUT_KEY_COMMA,
        ['<'] = INPUT_KEY_COMMA,       ['-'] = INPUT_KEY_MINUS,
        ['_'] = INPUT_KEY_MINUS,       ['.'] = INPUT_KEY_DOT,
        ['>'] = INPUT_KEY_DOT,         ['/'] = INPUT_KEY_SLASH,
        ['?'] = INPUT_KEY_SLASH,       [';'] = INPUT_KEY_SEMICOLON,
        [':'] = INPUT_KEY_SEMICOLON,   ['='] = INPUT_KEY_EQUAL,
        ['+'] = INPUT_KEY_EQUAL,       ['['] = INPUT_KEY_LEFTBRACE,
        ['{'] = INPUT_KEY_LEFTBRACE,   ['\\'] = INPUT_KEY_BACKSLASH,
        ['|'] = INPUT_KEY_BACKSLASH,   [']'] = INPUT_KEY_RIGHTBRACE,
        ['}'] = INPUT_KEY_RIGHTBRACE,  ['`'] = INPUT_KEY_GRAVE,
        ['~'] = INPUT_KEY_GRAVE,       ['0'] = INPUT_KEY_0,
        [')'] = INPUT_KEY_0,           ['1'] = INPUT_KEY_1,
        ['!'] = INPUT_KEY_1,           ['2'] = INPUT_KEY_2,
        ['@'] = INPUT_KEY_2,           ['3'] = INPUT_KEY_3,
        ['#'] = INPUT_KEY_3,           ['4'] = INPUT_KEY_4,
        ['$'] = INPUT_KEY_4,           ['5'] = INPUT_KEY_5,
        ['%'] = INPUT_KEY_5,           ['6'] = INPUT_KEY_6,
        ['^'] = INPUT_KEY_6,           ['7'] = INPUT_KEY_7,
        ['&'] = INPUT_KEY_7,           ['8'] = INPUT_KEY_8,
        ['*'] = INPUT_KEY_8,           ['9'] = INPUT_KEY_9,
        ['('] = INPUT_KEY_9,           [0x81] = INPUT_KEY_F1,
        [0x82] = INPUT_KEY_F2,         [0x83] = INPUT_KEY_F3,
        [0x84] = INPUT_KEY_F4,         [0x85] = INPUT_KEY_F5,
        [0x86] = INPUT_KEY_F6,         [0x87] = INPUT_KEY_F7,
        [0x88] = INPUT_KEY_F8,         [0x89] = INPUT_KEY_F9,
        [0x90] = INPUT_KEY_F10,        [0x91] = INPUT_KEY_POWER,
        [0xa1] = INPUT_KEY_LEFTALT,    [0xa2] = INPUT_KEY_LEFTSHIFT,
        [0xa3] = INPUT_KEY_RIGHTSHIFT, [0xa4] = INPUT_KEY_COMPOSE,
        [0xa5] = INPUT_KEY_LEFTCTRL,   [0xb1] = INPUT_KEY_ESC,
        [0xb4] = INPUT_KEY_LEFT,       [0xb5] = INPUT_KEY_UP,
        [0xb6] = INPUT_KEY_DOWN,       [0xb7] = INPUT_KEY_RIGHT,
        [0xc1] = INPUT_KEY_CAPSLOCK,   [0xd0] = INPUT_KEY_PAUSE,
        [0xd1] = INPUT_KEY_INSERT,     [0xd2] = INPUT_KEY_HOME,
        [0xd4] = INPUT_KEY_DELETE,     [0xd5] = INPUT_KEY_END,
        [0xd6] = INPUT_KEY_PAGEUP,     [0xd7] = INPUT_KEY_PAGEDOWN,
    };

    if (key >= 'a' && key <= 'z') {
        return letters[key - 'a'];
    }
    if (key >= 'A' && key <= 'Z') {
        return letters[key - 'A'];
    }

    return keycodes[key];
}

static int kb_process_event(const struct device *dev, const uint8_t event[2]) {
    struct picocalc_keyboard_data *data = dev->data;
    uint8_t action = event[0];
    uint16_t code = kb_map_key(event[1]);
    bool down = action == KB_EVENT_DOWN || action == KB_EVENT_HOLD;
    int ret;

    if (!down && action != KB_EVENT_UP) {
        return 0;
    }
    if (code == INPUT_KEY_RESERVED || code >= ARRAY_SIZE(data->pressed)) {
        LOG_DBG("Unmapped key: 0x%02x", event[1]);
        return 0;
    }

    /* Normalize repeats and case changes to one press/release pair. */
    if (data->pressed[code] == down) {
        return 0;
    }

    ret = input_report_key(dev, code, down, true, K_FOREVER);
    if (ret < 0) {
        return ret;
    }

    data->pressed[code] = down;
    if (down) {
        /* Preserve the controller byte for consumers that need shifted text. */
        return input_report(dev, INPUT_EV_MSC, INPUT_MSC_SCAN, event[1], true,
                            K_FOREVER);
    }
    return 0;
}

static int kb_poll(const struct device *dev) {
    const struct picocalc_keyboard_config *cfg = dev->config;
    uint8_t status[2];
    uint8_t event[2];

    int ret = kb_read_register(&cfg->i2c, KB_REG_KEY, status, sizeof(status));
    if (ret < 0) {
        return ret;
    }

    uint8_t count = status[0] & KB_COUNT_MASK;

    for (uint8_t i = 0; i < count; i++) {
        ret = kb_read_register(&cfg->i2c, KB_REG_FIFO, event, sizeof(event));
        if (ret < 0) {
            return ret;
        }

        ret = kb_process_event(dev, event);
        if (ret < 0) {
            return ret;
        }
    }

    return 0;
}

static void kb_thread(void *p1, void *p2, void *p3) {
    const struct device *dev = p1;
    const struct picocalc_keyboard_config *cfg = dev->config;
    struct picocalc_keyboard_data *data = dev->data;
    int64_t next_battery_poll = 0;
    unsigned int delay_ms = KB_POLL_INTERVAL_MS;
    uint8_t version[2];

    ARG_UNUSED(p2);
    ARG_UNUSED(p3);

    int ret = kb_read_register(&cfg->i2c, KB_REG_VERSION, version, sizeof(version));

    if (ret == 0) {
        LOG_INF("PicoCalc keyboard BIOS version byte: 0x%02x", version[1]);
    } else {
        LOG_WRN("Keyboard BIOS version read failed: %d", ret);
    }

    while (true) {
        ret = kb_poll(dev);

        if (ret < 0) {
            if (delay_ms == KB_POLL_INTERVAL_MS) {
                LOG_WRN("Keyboard poll failed: %d; retrying", ret);
            }
            delay_ms = CLAMP(delay_ms * 2U, KB_RETRY_MIN_MS, KB_RETRY_MAX_MS);
        } else if (delay_ms != KB_POLL_INTERVAL_MS) {
            LOG_INF("Keyboard polling resumed");
            delay_ms = KB_POLL_INTERVAL_MS;
        }

        if (k_uptime_get() >= next_battery_poll) {
            if (ret < 0) {
                atomic_set(&data->battery_status, -EAGAIN);
            } else {
                kb_poll_battery(dev);
            }
            next_battery_poll = k_uptime_get() + KB_BATTERY_POLL_INTERVAL_MS;
        }

        k_sleep(K_MSEC(delay_ms));
    }
}

static int picocalc_keyboard_init(const struct device *dev) {
    const struct picocalc_keyboard_config *cfg = dev->config;
    struct picocalc_keyboard_data *data = dev->data;

    if (!i2c_is_ready_dt(&cfg->i2c)) {
        return -ENODEV;
    }

    atomic_set(&data->battery_status, -EAGAIN);
    k_tid_t tid = k_thread_create(
        &data->thread, data->stack, K_KERNEL_STACK_SIZEOF(data->stack),
        kb_thread, (void *)dev, NULL, NULL, KB_THREAD_PRIORITY, 0, K_NO_WAIT);

    k_thread_name_set(tid, "picocalc_kb");

    LOG_INF("PicoCalc keyboard initialized");
    return 0;
}

#define PICOCALC_KEYBOARD_DEFINE(inst)                                         \
    static struct picocalc_keyboard_data kb_data_##inst;                       \
    static const struct picocalc_keyboard_config kb_config_##inst = {          \
        .i2c = I2C_DT_SPEC_INST_GET(inst),                                     \
    };                                                                         \
    DEVICE_DT_INST_DEFINE(inst, picocalc_keyboard_init, NULL, &kb_data_##inst, \
                          &kb_config_##inst, POST_KERNEL,                      \
                          CONFIG_INPUT_INIT_PRIORITY, NULL);

DT_INST_FOREACH_STATUS_OKAY(PICOCALC_KEYBOARD_DEFINE)
