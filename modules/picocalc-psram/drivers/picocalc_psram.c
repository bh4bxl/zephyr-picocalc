/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT picocalc_spi_psram

#include <errno.h>
#include <string.h>

#include <hardware/dma.h>
#include <hardware/gpio.h>
#include <zephyr/device.h>
#include <zephyr/devicetree/dma.h>
#include <zephyr/drivers/dma.h>
#include <zephyr/drivers/misc/pio_rpi_pico/pio_rpi_pico.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/barrier.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#include <picocalc_psram.h>

LOG_MODULE_REGISTER(picocalc_psram, CONFIG_LOG_DEFAULT_LEVEL);

#define PSRAM_READ 0x0b
#define PSRAM_WRITE 0x02
#define PSRAM_QUAD_READ 0xeb
#define PSRAM_QUAD_WRITE 0x38
#define PSRAM_QUAD_BURST_BYTES 128
#define PSRAM_QUAD_MID_BURST_BYTES 64
#define PSRAM_QUAD_FALLBACK_BYTES 32
#define PSRAM_QUAD_TX_WORDS DIV_ROUND_UP(7 + PSRAM_QUAD_BURST_BYTES, 4)
#define PSRAM_QUAD_DUMMY_CLOCKS 6
#define PSRAM_QUAD_IRQ_BASE 4
#define PSRAM_TRANSFER_TIMEOUT_US 1000
#define PSRAM_READ_ID 0x9f
#define PSRAM_RESET_ENABLE 0x66
#define PSRAM_RESET 0x99
#define PSRAM_GOOD_DIE 0x5d
#define PSRAM_HEADER_BYTES 4
#define PSRAM_READ_HEADER_BYTES (PSRAM_HEADER_BYTES + 1)
#define PSRAM_TRANSACTION_BYTES 12
#define PSRAM_BURST_BYTES (PSRAM_TRANSACTION_BYTES - PSRAM_READ_HEADER_BYTES)

struct psram_config {
    const struct device *pio_device;
    const struct device *dma;
    uint32_t tx_channel;
    uint32_t rx_channel;
    uint32_t size;
    unsigned int cs;
    unsigned int clock;
    unsigned int mosi;
    unsigned int miso;
};

struct psram_data {
    PIO pio;
    size_t sm;
    unsigned int program_offset;
    unsigned int quad_offset;
    pio_sm_config spi_settings;
    pio_sm_config quad_settings;
    uint32_t quad_tx[PSRAM_QUAD_TX_WORDS];
    size_t quad_burst_size;
    uint8_t quad_rx[PSRAM_QUAD_BURST_BYTES];
    bool quad;
    struct k_mutex lock;
    bool probed;
};

/*
 * Side-set bit 0 drives CS and bit 1 drives SCK. TX FIFO holds the bit
 * count minus one and up to three data words. RX auto-pushes full words;
 * the final PUSH returns the partial word (or a dummy word) after CS rises.
 * Preloading the entire transfer prevents CPU interrupts from extending CS low.
 */
static int transaction(const struct device *dev, const uint8_t *tx, uint8_t *rx, size_t length)
{
    struct psram_data *data = dev->data;
    PIO pio = data->pio;
    unsigned int sm = data->sm;

    pio_sm_clear_fifos(pio, sm);
    pio_sm_restart(pio, sm);
    pio_sm_exec(pio, sm, pio_encode_jmp(data->program_offset) | pio_encode_sideset(2, 1));
    pio_sm_put(pio, sm, length * 8 - 1);
    for (size_t offset = 0; offset < length; offset += 4) {
        uint8_t word[4] = {0};

        memcpy(word, tx + offset, MIN(length - offset, sizeof(word)));
        pio_sm_put(pio, sm, sys_get_be32(word));
    }

    const uint32_t start = k_cycle_get_32();

    pio_sm_set_enabled(pio, sm, true);
    for (size_t offset = 0; offset <= length; offset += 4) {
        while (pio_sm_is_rx_fifo_empty(pio, sm)) {
            if (k_cyc_to_us_floor32(k_cycle_get_32() - start) >= PSRAM_TRANSFER_TIMEOUT_US) {
                pio_sm_set_enabled(pio, sm, false);
                pio_sm_restart(pio, sm);
                pio_sm_exec(pio, sm, pio_encode_jmp(data->program_offset) |
                                     pio_encode_sideset(2, 1));
                return -ETIMEDOUT;
            }
        }
        uint32_t word = pio_sm_get(pio, sm);
        size_t bytes = MIN(length - offset, sizeof(word));

        if (rx && bytes) {
            uint8_t unpacked[4];

            sys_put_be32(word << ((sizeof(word) - bytes) * 8), unpacked);
            memcpy(rx + offset, unpacked, bytes);
        }
    }
    pio_sm_set_enabled(pio, sm, false);
    return 0;
}

static int transfer_burst(const struct device *dev, uint32_t offset, const uint8_t *source,
                          uint8_t *dest, size_t length)
{
    uint8_t tx[PSRAM_TRANSACTION_BYTES] = {
        source ? PSRAM_WRITE : PSRAM_READ, offset >> 16, offset >> 8, offset,
    };
    uint8_t rx[sizeof(tx)];
    const size_t header = source ? PSRAM_HEADER_BYTES : PSRAM_READ_HEADER_BYTES;

    if (source) {
        memcpy(tx + header, source, length);
    }
    int ret = transaction(dev, tx, dest ? rx : NULL, header + length);

    if (ret == 0 && dest) {
        memcpy(dest, rx + header, length);
    }
    return ret;
}

/* The Zephyr DMA allocator reserves both channels. Program their fixed PIO
 * endpoints once, then trigger transfers directly without completion IRQs.
 */
static void setup_quad_dma(const struct device *dev)
{
    const struct psram_config *config = dev->config;
    struct psram_data *data = dev->data;
    dma_channel_config tx = dma_channel_get_default_config(config->tx_channel);
    dma_channel_config rx = dma_channel_get_default_config(config->rx_channel);

    channel_config_set_dreq(&tx, pio_get_dreq(data->pio, data->sm, true));
    channel_config_set_transfer_data_size(&tx, DMA_SIZE_32);
    channel_config_set_read_increment(&tx, true);
    channel_config_set_write_increment(&tx, false);
    channel_config_set_high_priority(&tx, true);
    channel_config_set_irq_quiet(&tx, true);
    dma_channel_configure(config->tx_channel, &tx, &data->pio->txf[data->sm],
                          data->quad_tx, 0, false);

    channel_config_set_dreq(&rx, pio_get_dreq(data->pio, data->sm, false));
    channel_config_set_transfer_data_size(&rx, DMA_SIZE_8);
    channel_config_set_read_increment(&rx, false);
    channel_config_set_write_increment(&rx, true);
    channel_config_set_high_priority(&rx, true);
    channel_config_set_irq_quiet(&rx, true);
    dma_channel_configure(config->rx_channel, &rx, data->quad_rx,
                          &data->pio->rxf[data->sm], 0, false);
}

static uint32_t dma_status(uint32_t channel)
{
    return dma_hw->ch[channel].al1_ctrl;
}

static void abort_quad_dma(uint32_t channel)
{
    dma_channel_abort(channel);
    dma_hw->ch[channel].al1_ctrl |= DMA_CH0_CTRL_TRIG_READ_ERROR_BITS |
                                    DMA_CH0_CTRL_TRIG_WRITE_ERROR_BITS;
    dma_hw->intr = BIT(channel);
}

static void set_bus_mode(const struct device *dev, bool quad)
{
    const struct psram_config *config = dev->config;
    struct psram_data *data = dev->data;
    unsigned int offset = quad ? data->quad_offset : data->program_offset;
    const pio_sm_config *settings = quad ? &data->quad_settings : &data->spi_settings;

    gpio_set_outover(config->cs, GPIO_OVERRIDE_HIGH);
    pio_sm_init(data->pio, data->sm, offset, settings);
    pio_sm_set_consecutive_pindirs(data->pio, data->sm, config->mosi, 4, false);
    pio_sm_set_consecutive_pindirs(data->pio, data->sm, config->mosi, 1, true);
    pio_sm_exec(data->pio, data->sm, pio_encode_nop() | pio_encode_sideset(2, 1));
    gpio_set_outover(config->cs, GPIO_OVERRIDE_NORMAL);
    data->quad = quad;
}

static int quad_burst(const struct device *dev, uint32_t offset, const uint8_t *source,
                      uint8_t *dest, size_t length)
{
    const struct psram_config *config = dev->config;
    struct psram_data *data = dev->data;
    PIO pio = data->pio;
    unsigned int sm = data->sm;
    const unsigned int done_flag = PSRAM_QUAD_IRQ_BASE + sm;
    const size_t outputs = 3 + (source ? length : 0);

    /* The first TX word carries RX count, command and a 16-bit TX count.
     * The remaining words carry big-endian address and payload bytes.
     */
    const uint32_t receive_count = dest ? 2 * length - 1 : 0;
    const uint32_t command = source ? PSRAM_QUAD_WRITE : PSRAM_QUAD_READ;
    const size_t words = DIV_ROUND_UP(outputs, 4);

    data->quad_tx[0] = (receive_count << 24) | (command << 16) | (2 * outputs - 1);
    data->quad_tx[1] = offset << 8;
    if (source) {
        data->quad_tx[1] |= source[0];

        size_t i = 1;
        size_t word = 2;
        for (; i + 4 <= length; i += 4) {
            data->quad_tx[word++] = sys_get_be32(source + i);
        }
        if (i < length) {
            uint8_t tail[4] = {0};

            memcpy(tail, source + i, length - i);
            data->quad_tx[word] = sys_get_be32(tail);
        }
    }

    pio_sm_clear_fifos(pio, sm);
    pio_sm_restart(pio, sm);
    pio_sm_exec(pio, sm, pio_encode_jmp(data->quad_offset) | pio_encode_sideset(2, 1));
    pio_interrupt_clear(pio, done_flag);
    barrier_dmem_fence_full();
    if (dest) {
        dma_channel_set_write_addr(config->rx_channel, data->quad_rx, false);
        dma_channel_set_transfer_count(config->rx_channel, length, true);
    }
    dma_channel_set_read_addr(config->tx_channel, data->quad_tx, false);
    dma_channel_set_transfer_count(config->tx_channel, 1 + words, true);

    const uint32_t timeout = k_us_to_cyc_ceil32(PSRAM_TRANSFER_TIMEOUT_US);
    const uint32_t start = k_cycle_get_32();
    int ret = 0;

    pio_sm_set_enabled(pio, sm, true);
    for (;;) {
        uint32_t status = dma_status(config->tx_channel);

        if (dest) {
            status |= dma_status(config->rx_channel);
        }
        if (status & DMA_CH0_CTRL_TRIG_AHB_ERROR_BITS) {
            ret = -EIO;
            break;
        }
        if (!(status & DMA_CH0_CTRL_TRIG_BUSY_BITS) && pio_interrupt_get(pio, done_flag)) {
            break;
        }
        if (k_cycle_get_32() - start >= timeout) {
            ret = -ETIMEDOUT;
            break;
        }
    }

    pio_sm_set_enabled(pio, sm, false);
    if (ret < 0) {
        /* Release CS even if a stalled DMA left the state machine mid-burst. */
        set_bus_mode(dev, false);
        abort_quad_dma(config->tx_channel);
        abort_quad_dma(config->rx_channel);
        setup_quad_dma(dev);
        LOG_WRN("PSRAM quad DMA failed (%d), using single-bit SPI", ret);
    } else if (dest) {
        barrier_dmem_fence_full();
        memcpy(dest, data->quad_rx, length);
    }
    return ret;
}

static int probe_readback(const struct device *dev)
{
    const struct psram_config *config = dev->config;
    const uint32_t offset = config->size - 1;
    const uint8_t patterns[] = {0xa5, 0x5a};
    uint8_t saved;
    uint8_t readback;
    int ret = transfer_burst(dev, offset, NULL, &saved, 1);

    if (ret < 0) {
        return ret;
    }
    for (size_t i = 0; i < ARRAY_SIZE(patterns); i++) {
        ret = transfer_burst(dev, offset, &patterns[i], NULL, 1);
        if (ret == 0) {
            ret = transfer_burst(dev, offset, NULL, &readback, 1);
        }
        if (ret < 0 || readback != patterns[i]) {
            ret = ret < 0 ? ret : -ENODEV;
            break;
        }
    }
    int restore = transfer_burst(dev, offset, &saved, NULL, 1);

    return ret < 0 ? ret : restore;
}

static int probe_at_divider(const struct device *dev, unsigned int divider)
{
    struct psram_data *data = dev->data;
    const uint8_t reset_enable = PSRAM_RESET_ENABLE;
    const uint8_t reset = PSRAM_RESET;
    const uint8_t id_command[PSRAM_TRANSACTION_BYTES] = {PSRAM_READ_ID};
    uint8_t id[sizeof(id_command)];

    sm_config_set_clkdiv_int_frac8(&data->spi_settings, divider, 0);
    pio_sm_set_clkdiv_int_frac8(data->pio, data->sm, divider, 0);
    pio_sm_clkdiv_restart(data->pio, data->sm);
    int ret = transaction(dev, &reset_enable, NULL, 1);

    if (ret == 0) {
        k_busy_wait(50);
        ret = transaction(dev, &reset, NULL, 1);
    }
    if (ret == 0) {
        k_busy_wait(100);
        ret = transaction(dev, id_command, id, sizeof(id));
    }
    if (ret == 0 && id[5] != PSRAM_GOOD_DIE) {
        LOG_WRN("Unexpected PSRAM ID %02x %02x %02x at PIO divider %u",
                id[4], id[5], id[6], divider);
        ret = -ENODEV;
    }
    return ret;
}

static int spi_transfer_region(const struct device *dev, uint32_t offset,
                               const uint8_t *source, uint8_t *dest, size_t length)
{
    for (size_t i = 0; i < length;) {
        size_t count = MIN(length - i, MIN(PSRAM_BURST_BYTES, 32 - ((offset + i) % 32)));
        int ret = transfer_burst(dev, offset + i, source ? source + i : NULL,
                                  dest ? dest + i : NULL, count);

        if (ret < 0) {
            return ret;
        }
        i += count;
    }
    return 0;
}

static int try_quad_mode(const struct device *dev, bool spi_detected, size_t length,
                         unsigned int divider_halves)
{
    const struct psram_config *config = dev->config;
    struct psram_data *data = dev->data;
    const uint32_t offset = config->size - length;
    uint8_t saved[PSRAM_QUAD_BURST_BYTES];
    uint8_t readback[PSRAM_QUAD_BURST_BYTES];
    uint8_t pattern[PSRAM_QUAD_BURST_BYTES];
    int ret;

    if (spi_detected) {
        ret = spi_transfer_region(dev, offset, NULL, saved, length);
        if (ret < 0) {
            return ret;
        }
    }
    sm_config_set_clkdiv_int_frac8(&data->quad_settings, divider_halves / 2,
                                   (divider_halves % 2) * 128);
    set_bus_mode(dev, true);
    if (!spi_detected) {
        ret = quad_burst(dev, offset, NULL, saved, length);
        if (ret < 0) {
            return ret;
        }
    }
    for (unsigned int pass = 0; pass < 2; pass++) {
        for (size_t i = 0; i < length; i++) {
            pattern[i] = (i * 37) ^ (pass ? 0x5a : 0xa5);
        }
        ret = quad_burst(dev, offset, pattern, NULL, length);
        if (ret == 0) {
            ret = quad_burst(dev, offset, NULL, readback, length);
        }
        if (ret < 0 || memcmp(pattern, readback, length) != 0) {
            ret = ret < 0 ? ret : -EIO;
            break;
        }
    }
    int restore;

    if (spi_detected) {
        set_bus_mode(dev, false);
        if (ret == 0) {
            ret = spi_transfer_region(dev, offset, NULL, readback, length);
            if (ret == 0 && memcmp(pattern, readback, length) != 0) {
                ret = -EIO;
            }
        }
        restore = spi_transfer_region(dev, offset, saved, NULL, length);
    } else {
        restore = data->quad ? quad_burst(dev, offset, saved, NULL, length)
                             : spi_transfer_region(dev, offset, saved, NULL, length);
    }

    if (ret == 0 && restore == 0) {
        if (!data->quad) {
            set_bus_mode(dev, true);
        }
        data->quad_burst_size = length;
        LOG_INF("PSRAM using Quad SPI with DMA (%u-byte bursts, PIO divider %u.%u)",
                (unsigned int)length, divider_halves / 2, (divider_halves % 2) * 5);
        return 0;
    }

    if (data->quad) {
        set_bus_mode(dev, false);
    }
    LOG_WRN("PSRAM quad verification failed for %u-byte bursts at divider %u.%u (%d, restore %d)",
            (unsigned int)length, divider_halves / 2, (divider_halves % 2) * 5, ret, restore);
    return ret < 0 ? ret : restore;
}

static int probe(const struct device *dev)
{
    struct psram_data *data = dev->data;
    int ret = probe_at_divider(dev, 1);

    if (ret < 0) {
        ret = probe_at_divider(dev, 2);
        if (ret == -ENODEV) {
            ret = probe_readback(dev);
        }
        if (ret == 0) {
            LOG_INF("PSRAM using fallback SPI clock (PIO divider 2)");
        }
    }
    const struct psram_config *config = dev->config;
    bool spi_detected = ret == 0;

    /* Verify a full burst before choosing its size and clock divider. */
    int quad_ret = -ENOTSUP;

    static const struct {
        unsigned int bytes;
        unsigned int divider_halves;
    } quad_modes[] = {
        {PSRAM_QUAD_BURST_BYTES, 2},
        {PSRAM_QUAD_MID_BURST_BYTES, 2},
        {PSRAM_QUAD_MID_BURST_BYTES, 3},
        {PSRAM_QUAD_MID_BURST_BYTES, 4},
    };

    for (size_t i = 0; spi_detected && quad_ret < 0 && i < ARRAY_SIZE(quad_modes); i++) {
        if (config->size % quad_modes[i].bytes == 0) {
            quad_ret = try_quad_mode(dev, true, quad_modes[i].bytes, quad_modes[i].divider_halves);
        }
    }
    if (quad_ret < 0) {
        quad_ret = try_quad_mode(dev, spi_detected, PSRAM_QUAD_FALLBACK_BYTES, 4);
    }
    if (quad_ret == 0) {
        ret = 0;
    }
    data->probed = ret == 0;
    return ret;
}

static int transfer(const struct device *dev, uint32_t offset, const uint8_t *source,
                    uint8_t *dest, size_t length)
{
    if (!device_is_ready(dev)) {
        return -ENODEV;
    }
    const struct psram_config *config = dev->config;
    struct psram_data *data = dev->data;

    if (offset > config->size || length > config->size - offset ||
        (length && !source && !dest)) {
        return -EINVAL;
    }
    if (length == 0) {
        return 0;
    }

    k_mutex_lock(&data->lock, K_FOREVER);
    int ret = data->probed ? 0 : probe(dev);

    while (ret == 0 && length) {
        size_t boundary = data->quad ? data->quad_burst_size : 32;
        size_t burst = data->quad ? boundary : PSRAM_BURST_BYTES;
        size_t count = MIN(length, MIN(burst, boundary - (offset % boundary)));

        ret = data->quad ? quad_burst(dev, offset, source, dest, count)
                         : transfer_burst(dev, offset, source, dest, count);
        if (source) {
            source += count;
        } else {
            dest += count;
        }
        offset += count;
        length -= count;
    }
    k_mutex_unlock(&data->lock);
    return ret;
}

int picocalc_psram_read(const struct device *dev, uint32_t offset, void *buffer, size_t length)
{
    return transfer(dev, offset, NULL, buffer, length);
}

int picocalc_psram_write(const struct device *dev, uint32_t offset, const void *buffer,
                        size_t length)
{
    return transfer(dev, offset, buffer, NULL, length);
}

static int psram_init(const struct device *dev)
{
    const struct psram_config *config = dev->config;
    struct psram_data *data = dev->data;
    enum {
        SPI_BIT = 3,
        SPI_SAMPLE = 8,
        SPI_FINISH = 10,
        SPI_WRAP = 11,
        SPI_REFILL = 12,
    };
    /* Four PIO cycles per bit give 37.5 MHz at clk_sys = 150 MHz.
     * Sample on the second high cycle and extend SCK low at FIFO word boundaries.
     */
    const uint16_t instructions[] = {
        pio_encode_pull(false, true) | pio_encode_sideset(2, 1),
        pio_encode_mov(pio_x, pio_osr) | pio_encode_sideset(2, 1),
        pio_encode_pull(false, true) | pio_encode_sideset(2, 1),
        /* SPI_BIT */
        pio_encode_out(pio_pins, 1) | pio_encode_sideset(2, 0),
        pio_encode_jmp_not_osre(SPI_SAMPLE) | pio_encode_sideset(2, 2),
        pio_encode_in(pio_pins, 1) | pio_encode_sideset(2, 2),
        pio_encode_jmp_x_dec(SPI_REFILL) | pio_encode_sideset(2, 0),
        pio_encode_jmp(SPI_FINISH) | pio_encode_sideset(2, 0),
        /* SPI_SAMPLE */
        pio_encode_in(pio_pins, 1) | pio_encode_sideset(2, 2),
        pio_encode_jmp_x_dec(SPI_BIT) | pio_encode_sideset(2, 0),
        /* SPI_FINISH */
        pio_encode_nop() | pio_encode_sideset(2, 0),
        pio_encode_push(false, true) | pio_encode_sideset(2, 1),
        /* SPI_REFILL */
        pio_encode_pull(false, true) | pio_encode_sideset(2, 0),
        pio_encode_jmp(SPI_BIT) | pio_encode_sideset(2, 0),
    };
    const struct pio_program program = {
        .instructions = instructions,
        .length = ARRAY_SIZE(instructions),
        .origin = -1,
    };

    enum {
        QUAD_COMMAND = 3,
        QUAD_OUTPUT = 7,
        QUAD_DUMMY = 12,
        QUAD_INPUT = 14,
        QUAD_FINISH = 17,
    };
    /* 1-4-4: command on IO0, then quad address and data.
     * X holds the input nibble count minus one (zero for writes).
     * Y counts command bits, output nibbles, then the read dummy clocks.
     */
    const uint16_t quad_instructions[] = {
        pio_encode_out(pio_x, 8) | pio_encode_sideset(2, 1),
        pio_encode_set(pio_y, 7) | pio_encode_sideset(2, 1),
        pio_encode_set(pio_pindirs, 1) | pio_encode_sideset(2, 1),
        /* QUAD_COMMAND */
        pio_encode_out(pio_pins, 1) | pio_encode_sideset(2, 0) | pio_encode_delay(1),
        pio_encode_jmp_y_dec(QUAD_COMMAND) | pio_encode_sideset(2, 2) | pio_encode_delay(1),
        pio_encode_set(pio_pindirs, 15) | pio_encode_sideset(2, 0),
        pio_encode_out(pio_y, 16) | pio_encode_sideset(2, 0),
        /* QUAD_OUTPUT */
        pio_encode_out(pio_pins, 4) | pio_encode_sideset(2, 0) | pio_encode_delay(1),
        pio_encode_jmp_y_dec(QUAD_OUTPUT) | pio_encode_sideset(2, 2) | pio_encode_delay(1),
        pio_encode_jmp_not_x(QUAD_FINISH) | pio_encode_sideset(2, 0) | pio_encode_delay(1),
        pio_encode_set(pio_pindirs, 0) | pio_encode_sideset(2, 0),
        pio_encode_set(pio_y, PSRAM_QUAD_DUMMY_CLOCKS - 1) | pio_encode_sideset(2, 0),
        /* QUAD_DUMMY */
        pio_encode_nop() | pio_encode_sideset(2, 2) | pio_encode_delay(1),
        pio_encode_jmp_y_dec(QUAD_DUMMY) | pio_encode_sideset(2, 0) | pio_encode_delay(1),
        /* QUAD_INPUT */
        pio_encode_nop() | pio_encode_sideset(2, 2),
        pio_encode_in(pio_pins, 4) | pio_encode_sideset(2, 2),
        pio_encode_jmp_x_dec(QUAD_INPUT) | pio_encode_sideset(2, 0) | pio_encode_delay(1),
        /* QUAD_FINISH: release CS before notifying the CPU. */
        pio_encode_irq_set(true, PSRAM_QUAD_IRQ_BASE) | pio_encode_sideset(2, 1),
    };
    const struct pio_program quad_program = {
        .instructions = quad_instructions,
        .length = ARRAY_SIZE(quad_instructions),
        .origin = -1,
    };

    if (!device_is_ready(config->pio_device) || !device_is_ready(config->dma)) {
        return -ENODEV;
    }
    data->pio = pio_rpi_pico_get_pio(config->pio_device);
    if (!pio_can_add_program(data->pio, &program)) {
        return -ENOSPC;
    }
    int ret = pio_rpi_pico_allocate_sm(config->pio_device, &data->sm);

    if (ret < 0) {
        return ret;
    }
    ret = pio_add_program(data->pio, &program);
    if (ret < 0) {
        return ret;
    }
    data->program_offset = ret;

    ret = pio_add_program(data->pio, &quad_program);
    if (ret < 0) {
        return ret;
    }
    data->quad_offset = ret;

    uint32_t tx_mask = BIT(config->tx_channel);
    uint32_t rx_mask = BIT(config->rx_channel);

    ret = dma_request_channel(config->dma, &tx_mask);
    if (ret < 0) {
        return ret;
    }
    ret = dma_request_channel(config->dma, &rx_mask);
    if (ret < 0) {
        dma_release_channel(config->dma, config->tx_channel);
        return ret;
    }

    setup_quad_dma(dev);

    pio_sm_config sm_config = pio_get_default_sm_config();
    sm_config_set_wrap(&sm_config, data->program_offset, data->program_offset + SPI_WRAP);
    sm_config_set_sideset(&sm_config, 2, false, false);
    sm_config_set_sideset_pins(&sm_config, config->cs);
    sm_config_set_out_pins(&sm_config, config->mosi, 1);
    sm_config_set_in_pins(&sm_config, config->miso);
    sm_config_set_out_shift(&sm_config, false, false, 32);
    sm_config_set_in_shift(&sm_config, false, true, 32);
    data->spi_settings = sm_config;
    data->quad_settings = sm_config;
    sm_config_set_wrap(&data->quad_settings, data->quad_offset, data->quad_offset + QUAD_FINISH);
    sm_config_set_out_pins(&data->quad_settings, config->mosi, 4);
    sm_config_set_in_pins(&data->quad_settings, config->mosi);
    sm_config_set_set_pins(&data->quad_settings, config->mosi, 4);
    sm_config_set_out_shift(&data->quad_settings, false, true, 32);
    sm_config_set_in_shift(&data->quad_settings, false, true, 8);
    sm_config_set_clkdiv_int_frac8(&data->quad_settings, 2, 0);
    pio_sm_init(data->pio, data->sm, data->program_offset, &sm_config);

    pio_sm_set_pins_with_mask(data->pio, data->sm, BIT(config->cs),
                              BIT(config->cs) | BIT(config->clock) | BIT(config->mosi));
    pio_sm_set_consecutive_pindirs(data->pio, data->sm, config->cs, 2, true);
    pio_sm_set_consecutive_pindirs(data->pio, data->sm, config->mosi, 1, true);
    pio_sm_set_consecutive_pindirs(data->pio, data->sm, config->miso, 3, false);
    pio_sm_exec(data->pio, data->sm, pio_encode_nop() | pio_encode_sideset(2, 1));
    pio_gpio_init(data->pio, config->cs);
    pio_gpio_init(data->pio, config->clock);
    for (unsigned int pin = config->mosi; pin < config->mosi + 4; pin++) {
        pio_gpio_init(data->pio, pin);
    }
    k_mutex_init(&data->lock);
    k_busy_wait(150);
    return 0;
}

#define PICOCALC_PSRAM_DEFINE(inst)                                                            \
    BUILD_ASSERT(DT_INST_PROP(inst, clock_pin) == DT_INST_PROP(inst, cs_pin) + 1);                \
    BUILD_ASSERT(DT_INST_PROP(inst, miso_pin) == DT_INST_PROP(inst, mosi_pin) + 1);                \
    BUILD_ASSERT(DT_INST_PROP(inst, sio2_pin) == DT_INST_PROP(inst, mosi_pin) + 2);                \
    BUILD_ASSERT(DT_INST_PROP(inst, sio3_pin) == DT_INST_PROP(inst, mosi_pin) + 3);                \
    BUILD_ASSERT(DT_INST_PROP(inst, size_bytes) >= 32 &&                                        \
                 DT_INST_PROP(inst, size_bytes) <= BIT(24) &&                                   \
                 DT_INST_PROP(inst, size_bytes) % 32 == 0);                                     \
    static const struct psram_config psram_config_##inst = {                                     \
        .pio_device = DEVICE_DT_GET(DT_INST_PARENT(inst)),                                       \
        .dma = DEVICE_DT_GET(DT_INST_DMAS_CTLR_BY_NAME(inst, tx)),                                \
        .tx_channel = DT_INST_DMAS_CELL_BY_NAME(inst, tx, channel),                              \
        .rx_channel = DT_INST_DMAS_CELL_BY_NAME(inst, rx, channel),                              \
        .size = DT_INST_PROP(inst, size_bytes),                                                   \
        .cs = DT_INST_PROP(inst, cs_pin),                                                         \
        .clock = DT_INST_PROP(inst, clock_pin),                                                   \
        .mosi = DT_INST_PROP(inst, mosi_pin),                                                     \
        .miso = DT_INST_PROP(inst, miso_pin),                                                     \
    };                                                                                          \
    static struct psram_data psram_data_##inst;                                                  \
    DEVICE_DT_INST_DEFINE(inst, psram_init, NULL, &psram_data_##inst, &psram_config_##inst,       \
                          POST_KERNEL, 90, NULL);

DT_INST_FOREACH_STATUS_OKAY(PICOCALC_PSRAM_DEFINE)
