/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT sitronix_st7365p

#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/display/mipi_display.h>
#include <zephyr/drivers/display.h>
#include <zephyr/drivers/mipi_dbi.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/version.h>

#define ST7365P_FRMCTR1 0xB1
#define ST7365P_DICCTRL 0xB4
#define ST7365P_ETMOD 0xB7
#define ST7365P_CECTRL1 0xB9
#define ST7365P_PWCTRL1 0xC0
#define ST7365P_PWCTRL2 0xC1
#define ST7365P_PWCTRL3 0xC2
#define ST7365P_VMCTRL 0xC5
#define ST7365P_PGAMCTRL 0xE0
#define ST7365P_NGAMCTRL 0xE1
#define ST7365P_COMMAND_SET_CONTROL 0xF0
#define ST7365P_RGB565_BYTES_PER_PIXEL 2U
#define ST7365P_RGB666_BYTES_PER_PIXEL 3U
#define ST7365P_COLOR_MODE_RGB565 0x65
#define ST7365P_MAX_SPI_WIDTH 320U
#define ST7365P_RESET_PULSE_MS 10
#define ST7365P_RESET_RECOVERY_MS 150
#define ST7365P_SLEEP_OUT_MS 120

#if ZEPHYR_VERSION_CODE >= ZEPHYR_VERSION(4, 5, 99)
typedef pixel_format_t st7365p_pixel_format_t;
static const pixel_format_t rgb565_formats[] = {PIXEL_FORMAT_RGB_565, 0};
static const pixel_format_t rgb888_formats[] = {PIXEL_FORMAT_RGB_888, 0};
#else
typedef enum display_pixel_format st7365p_pixel_format_t;
#endif

struct st7365p_config {
    const struct device *bus;
    struct mipi_dbi_config dbi;
    const uint8_t *init_sequence;
    size_t init_length;
    uint16_t width;
    uint16_t height;
    uint8_t address_mode;
    uint8_t color_mode;
    uint8_t frmctr1[1];
    uint8_t dicctrl[1];
    uint8_t etmod[1];
    uint8_t cectrl1[2];
    uint8_t pwctrl1[2];
    uint8_t pwctrl2[1];
    uint8_t pwctrl3[1];
    uint8_t vmctrl[1];
    uint8_t pgamctrl[14];
    uint8_t ngamctrl[14];
    bool inversion;
};

static int end_transfer(const struct st7365p_config *config, int status)
{
    int ret = mipi_dbi_release(config->bus, &config->dbi);

    return status < 0 ? status : ret;
}

static int command(const struct st7365p_config *config, uint8_t opcode,
                   const uint8_t *parameters, size_t length)
{
    int ret = mipi_dbi_command_write(config->bus, &config->dbi, opcode, parameters, length);

    return end_transfer(config, ret);
}

static int st7365p_blanking_on(const struct device *dev)
{
    return command(dev->config, MIPI_DCS_SET_DISPLAY_OFF, NULL, 0);
}

static int st7365p_blanking_off(const struct device *dev)
{
    return command(dev->config, MIPI_DCS_SET_DISPLAY_ON, NULL, 0);
}

static int set_window(const struct st7365p_config *config, uint16_t x, uint16_t y,
                      uint16_t width, uint16_t height)
{
    uint8_t range[4];

    sys_put_be16(x, range);
    sys_put_be16(x + width - 1, range + 2);
    int ret = command(config, MIPI_DCS_SET_COLUMN_ADDRESS, range, sizeof(range));

    if (ret == 0) {
        sys_put_be16(y, range);
        sys_put_be16(y + height - 1, range + 2);
        ret = command(config, MIPI_DCS_SET_PAGE_ADDRESS, range, sizeof(range));
    }
    return ret;
}

static st7365p_pixel_format_t input_format(const struct st7365p_config *config)
{
    return config->color_mode == ST7365P_COLOR_MODE_RGB565 ? PIXEL_FORMAT_RGB_565
                                                          : PIXEL_FORMAT_RGB_888;
}

static int write_rgb565(const struct st7365p_config *config,
                         const struct display_buffer_descriptor *desc, const uint8_t *pixels,
                         size_t stride)
{
    uint8_t packed[ST7365P_MAX_SPI_WIDTH * 2];
    struct display_buffer_descriptor transfer = {
        .width = desc->width,
        .height = 1,
        .pitch = desc->width,
        .buf_size = desc->width * 2U,
    };

    for (uint16_t row = 0; row < desc->height; row++, pixels += stride) {
        for (size_t col = 0; col < desc->width; col++) {
            uint16_t value = sys_get_le16(pixels + col * 2);

            /* Match the panel's BGR address mode and send the high byte first. */
            if (config->address_mode & MIPI_DCS_ADDRESS_MODE_BGR) {
                value = ((value & 0x001FU) << 11) | (value & 0x07E0U) | (value >> 11);
            }
            sys_put_be16(value, packed + col * 2);
        }
        transfer.frame_incomplete = desc->frame_incomplete || row + 1 < desc->height;
        int ret = mipi_dbi_write_display(config->bus, &config->dbi, packed, &transfer,
                                         PIXEL_FORMAT_RGB_565X);

        if (ret < 0) {
            return ret;
        }
    }
    return 0;
}

static int st7365p_write(const struct device *dev, uint16_t x, uint16_t y,
                         const struct display_buffer_descriptor *desc, const void *buf)
{
    const struct st7365p_config *config = dev->config;
    const bool rgb565 = config->color_mode == ST7365P_COLOR_MODE_RGB565;
    const size_t bytes_per_pixel = rgb565 ? ST7365P_RGB565_BYTES_PER_PIXEL
                                         : ST7365P_RGB666_BYTES_PER_PIXEL;
    const size_t row_bytes = desc->width * bytes_per_pixel;
    const size_t stride = desc->pitch * bytes_per_pixel;

    if (!buf || !desc->width || !desc->height || desc->pitch < desc->width ||
        x >= config->width || y >= config->height ||
        desc->width > config->width - x || desc->height > config->height - y ||
        (uint64_t)(desc->height - 1) * stride + row_bytes > desc->buf_size) {
        return -EINVAL;
    }

    int ret = set_window(config, x, y, desc->width, desc->height);

    if (ret < 0) {
        return ret;
    }

    /* Keep CS asserted from RAMWR through the last pixel byte. */
    ret = mipi_dbi_command_write(config->bus, &config->dbi, MIPI_DCS_WRITE_MEMORY_START,
                                 NULL, 0);
    if (ret == 0 && rgb565) {
        return end_transfer(config, write_rgb565(config, desc, buf, stride));
    }
    const uint8_t *pixels = buf;
    struct display_buffer_descriptor transfer = *desc;

    transfer.pitch = desc->width;
    transfer.height = desc->pitch == desc->width ? desc->height : 1;
    transfer.buf_size = row_bytes * transfer.height;

    for (uint16_t row = 0; ret == 0 && row < desc->height; row += transfer.height) {
        transfer.frame_incomplete = desc->frame_incomplete || row + transfer.height < desc->height;
        ret = mipi_dbi_write_display(config->bus, &config->dbi, pixels + row * stride,
                                     &transfer, PIXEL_FORMAT_RGB_888);
    }
    return end_transfer(config, ret);
}

static void st7365p_get_capabilities(const struct device *dev, struct display_capabilities *caps)
{
    const struct st7365p_config *config = dev->config;
    const st7365p_pixel_format_t format = input_format(config);

    *caps = (struct display_capabilities) {
        .x_resolution = config->width,
        .y_resolution = config->height,
#if ZEPHYR_VERSION_CODE >= ZEPHYR_VERSION(4, 5, 99)
        .supported_pixel_formats = format == PIXEL_FORMAT_RGB_565 ? rgb565_formats
                                                                 : rgb888_formats,
#else
        .supported_pixel_formats = format,
#endif
        .current_pixel_format = format,
        .current_orientation = DISPLAY_ORIENTATION_NORMAL,
    };
}

static int st7365p_set_pixel_format(const struct device *dev, st7365p_pixel_format_t format)
{
    return format == input_format(dev->config) ? 0 : -ENOTSUP;
}

static int set_extended_commands(const struct st7365p_config *config, bool enabled)
{
    const uint8_t first = enabled ? 0xC3 : 0x3C;
    const uint8_t second = enabled ? 0x96 : 0x69;
    int ret = command(config, ST7365P_COMMAND_SET_CONTROL, &first, 1);

    if (ret == 0) {
        ret = command(config, ST7365P_COMMAND_SET_CONTROL, &second, 1);
    }
    return ret;
}

static int configure_extended_registers(const struct st7365p_config *config)
{
    const struct {
        uint8_t opcode;
        const uint8_t *parameters;
        size_t length;
    } registers[] = {
        {ST7365P_FRMCTR1, config->frmctr1, sizeof(config->frmctr1)},
        {ST7365P_DICCTRL, config->dicctrl, sizeof(config->dicctrl)},
        {ST7365P_ETMOD, config->etmod, sizeof(config->etmod)},
        {ST7365P_CECTRL1, config->cectrl1, sizeof(config->cectrl1)},
        {ST7365P_PWCTRL1, config->pwctrl1, sizeof(config->pwctrl1)},
        {ST7365P_PWCTRL2, config->pwctrl2, sizeof(config->pwctrl2)},
        {ST7365P_PWCTRL3, config->pwctrl3, sizeof(config->pwctrl3)},
        {ST7365P_VMCTRL, config->vmctrl, sizeof(config->vmctrl)},
        {ST7365P_PGAMCTRL, config->pgamctrl, sizeof(config->pgamctrl)},
        {ST7365P_NGAMCTRL, config->ngamctrl, sizeof(config->ngamctrl)},
    };
    int ret = set_extended_commands(config, true);

    if (ret < 0) {
        return ret;
    }
    for (size_t i = 0; ret == 0 && i < ARRAY_SIZE(registers); i++) {
        ret = command(config, registers[i].opcode, registers[i].parameters, registers[i].length);
    }

    for (size_t offset = 0; ret == 0 && offset < config->init_length;) {
        const uint8_t *entry = config->init_sequence + offset;

        if (config->init_length - offset < 2 || entry[1] > config->init_length - offset - 2) {
            ret = -EINVAL;
            break;
        }
        ret = command(config, entry[0], entry + 2, entry[1]);
        offset += 2 + entry[1];
    }

    int lock_ret = set_extended_commands(config, false);

    return ret < 0 ? ret : lock_ret;
}

static int st7365p_init(const struct device *dev)
{
    const struct st7365p_config *config = dev->config;

    if (!device_is_ready(config->bus)) {
        return -ENODEV;
    }

    int ret = mipi_dbi_reset(config->bus, ST7365P_RESET_PULSE_MS);

    if (ret < 0 && ret != -ENOTSUP) {
        return ret;
    }
    k_msleep(ST7365P_RESET_RECOVERY_MS);
    ret = command(config, MIPI_DCS_SOFT_RESET, NULL, 0);
    if (ret < 0) {
        return ret;
    }
    k_msleep(ST7365P_RESET_RECOVERY_MS);
    ret = command(config, MIPI_DCS_EXIT_SLEEP_MODE, NULL, 0);
    if (ret < 0) {
        return ret;
    }
    k_msleep(ST7365P_SLEEP_OUT_MS);

    ret = configure_extended_registers(config);
    if (ret < 0) {
        return ret;
    }

    ret = command(config, MIPI_DCS_SET_ADDRESS_MODE, &config->address_mode, 1);
    if (ret == 0) {
        ret = command(config, MIPI_DCS_SET_PIXEL_FORMAT, &config->color_mode, 1);
    }
    if (ret == 0) {
        ret = command(config, config->inversion ? MIPI_DCS_ENTER_INVERT_MODE
                                                : MIPI_DCS_EXIT_INVERT_MODE, NULL, 0);
    }
    return ret;
}

static DEVICE_API(display, st7365p_api) = {
    .blanking_on = st7365p_blanking_on,
    .blanking_off = st7365p_blanking_off,
    .write = st7365p_write,
    .get_capabilities = st7365p_get_capabilities,
    .set_pixel_format = st7365p_set_pixel_format,
};

#define ST7365P_DEFINE(inst)                                                                  \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, frmctr1) == 1, "frmctr1 requires 1 byte(s)");       \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, dicctrl) == 1, "dicctrl requires 1 byte(s)");       \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, pwctrl1) == 2, "pwctrl1 requires 2 byte(s)");       \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, pwctrl2) == 1, "pwctrl2 requires 1 byte(s)");       \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, vmctrl) == 1, "vmctrl requires 1 byte(s)");         \
    BUILD_ASSERT(DT_INST_PROP(inst, width) <= ST7365P_MAX_SPI_WIDTH);                         \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, etmod) == 1);                                         \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, cectrl1) == 2);                                       \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, pwctrl3) == 1);                                       \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, pgamctrl) == 14);                                     \
    BUILD_ASSERT(DT_INST_PROP_LEN(inst, ngamctrl) == 14);                                     \
    static const uint8_t st7365p_init_##inst[] = DT_INST_PROP(inst, init_sequence);             \
    static const struct st7365p_config st7365p_config_##inst = {                                \
        .bus = DEVICE_DT_GET(DT_INST_PARENT(inst)),                                            \
        .dbi = MIPI_DBI_CONFIG_DT_INST(inst, SPI_OP_MODE_CONTROLLER | SPI_WORD_SET(8) |         \
                                      SPI_LOCK_ON | SPI_HOLD_ON_CS, 0),                       \
        .init_sequence = st7365p_init_##inst,                                                  \
        .init_length = sizeof(st7365p_init_##inst),                                             \
        .width = DT_INST_PROP(inst, width),                                                    \
        .height = DT_INST_PROP(inst, height),                                                  \
        .address_mode = DT_INST_PROP(inst, address_mode),                                      \
        .color_mode = DT_INST_PROP(inst, color_mode),                                         \
        .frmctr1 = DT_INST_PROP(inst, frmctr1),                                             \
        .dicctrl = DT_INST_PROP(inst, dicctrl),                                             \
        .etmod = DT_INST_PROP(inst, etmod),                                                   \
        .cectrl1 = DT_INST_PROP(inst, cectrl1),                                               \
        .pwctrl1 = DT_INST_PROP(inst, pwctrl1),                                             \
        .pwctrl2 = DT_INST_PROP(inst, pwctrl2),                                             \
        .pwctrl3 = DT_INST_PROP(inst, pwctrl3),                                               \
        .vmctrl = DT_INST_PROP(inst, vmctrl),                                               \
        .pgamctrl = DT_INST_PROP(inst, pgamctrl),                                             \
        .ngamctrl = DT_INST_PROP(inst, ngamctrl),                                             \
        .inversion = DT_INST_PROP(inst, display_inversion),                                    \
    };                                                                                        \
    DEVICE_DT_INST_DEFINE(inst, st7365p_init, NULL, NULL, &st7365p_config_##inst, POST_KERNEL,   \
                          CONFIG_DISPLAY_INIT_PRIORITY, &st7365p_api);

DT_INST_FOREACH_STATUS_OKAY(ST7365P_DEFINE)
