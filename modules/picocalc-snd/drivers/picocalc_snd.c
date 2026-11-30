/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT picocalc_pwm_speakers

#include <errno.h>

#include <hardware/structs/pwm.h>
#include <zephyr/device.h>
#include <zephyr/devicetree/dma.h>
#include <zephyr/drivers/dma.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/clock.h>
#include <zephyr/sys/util.h>

#include <picocalc_snd.h>

#include "wav_pcm.h"

LOG_MODULE_REGISTER(picocalc_snd, CONFIG_LOG_DEFAULT_LEVEL);

#define PICOCALC_SND_INIT_PRIORITY 90
/* Room for a 250 ms clip at 48 kHz and the ramps at each end. */
#define PWM_MAX_CLIP_FRAMES 12400
#define PWM_BLOCK_FRAMES 256

struct picocalc_snd_config {
    struct pwm_dt_spec left;
    struct pwm_dt_spec right;
    const struct device *dma;
    uint32_t channel;
    uint32_t slot;
};

struct picocalc_snd_data {
    volatile uint32_t *compare;
    atomic_t playing;
    uint32_t rate;
    uint16_t period;
    struct wav_pcm_stream stream;
    uint8_t next;
    size_t next_count;
    uint32_t frames[2][PWM_BLOCK_FRAMES];
};

static void playback_done(const struct device *dma, void *user_data, uint32_t channel,
                          int status)
{
    struct picocalc_snd_data *data = user_data;

    if (status >= 0 && data->next_count > 0) {
        uint8_t next = data->next;

        /* The RP2350 DMA driver starts the next transfer in dma_reload(). */
        status = dma_reload(dma, channel, (uintptr_t)data->frames[next],
                            (uintptr_t)data->compare, data->next_count * sizeof(uint32_t));
        if (status == 0) {
            /* Refill the just-completed buffer while the other one is playing. */
            data->next = next ^ 1;
            data->next_count = wav_pcm_next(&data->stream, data->frames[data->next],
                                           PWM_BLOCK_FRAMES);
            return;
        }
    }

    *data->compare = 0;
    atomic_clear(&data->playing);
    if (status < 0) {
        LOG_ERR("Speaker DMA failed: %d", status);
    }
}

int picocalc_snd_play_wav(const struct device *dev, const uint8_t *wav, size_t length)
{
    const struct picocalc_snd_config *config = dev->config;
    struct picocalc_snd_data *data = dev->data;

    if (!device_is_ready(dev)) {
        return -ENODEV;
    }
    if (!wav) {
        return -EINVAL;
    }
    if (!atomic_cas(&data->playing, 0, 1)) {
        return -EBUSY;
    }

    int ret = wav_pcm_init(&data->stream, wav, length, data->rate, data->period,
                           PWM_MAX_CLIP_FRAMES);

    if (ret == 0) {
        size_t count = wav_pcm_next(&data->stream, data->frames[0], PWM_BLOCK_FRAMES);

        data->next = 1;
        data->next_count = wav_pcm_next(&data->stream, data->frames[1], PWM_BLOCK_FRAMES);
        struct dma_block_config block = {
            .source_address = (uintptr_t)data->frames[0],
            .dest_address = (uintptr_t)data->compare,
            .block_size = count * sizeof(uint32_t),
            .source_addr_adj = DMA_ADDR_ADJ_INCREMENT,
            .dest_addr_adj = DMA_ADDR_ADJ_NO_CHANGE,
        };
        struct dma_config dma = {
            .dma_slot = config->slot,
            .channel_direction = MEMORY_TO_PERIPHERAL,
            .source_data_size = sizeof(uint32_t),
            .dest_data_size = sizeof(uint32_t),
            .block_count = 1,
            .head_block = &block,
            .dma_callback = playback_done,
            .user_data = data,
        };

        ret = dma_config(config->dma, config->channel, &dma);
        if (ret == 0) {
            ret = dma_start(config->dma, config->channel);
        }
    }
    if (ret < 0) {
        *data->compare = 0;
        atomic_clear(&data->playing);
    }
    return ret;
}

static int picocalc_snd_init(const struct device *dev)
{
    const struct picocalc_snd_config *config = dev->config;
    struct picocalc_snd_data *data = dev->data;
    uint64_t clock;

    if (!pwm_is_ready_dt(&config->left) || !pwm_is_ready_dt(&config->right) ||
        !device_is_ready(config->dma)) {
        return -ENODEV;
    }
    if (config->left.dev != config->right.dev || config->left.period != config->right.period ||
        config->left.flags != PWM_POLARITY_NORMAL || config->right.flags != PWM_POLARITY_NORMAL) {
        return -EINVAL;
    }
    int ret = pwm_get_cycles_per_sec(config->left.dev, config->left.channel, &clock);

    if (ret < 0) {
        return ret;
    }

    uint64_t period = DIV_ROUND_CLOSEST(clock * config->left.period, NSEC_PER_SEC);

    if (period == 0 || period > UINT16_MAX) {
        return -EINVAL;
    }
    data->period = period;
    data->rate = DIV_ROUND_CLOSEST(clock, period);
    data->compare = &pwm_hw->slice[config->left.channel / 2].cc;

    ret = pwm_set_cycles(config->left.dev, config->left.channel, data->period, 0,
                         config->left.flags);
    if (ret == 0) {
        ret = pwm_set_cycles(config->right.dev, config->right.channel, data->period, 0,
                             config->right.flags);
    }
    if (ret < 0) {
        return ret;
    }

    uint32_t dma_mask = BIT(config->channel);

    ret = dma_request_channel(config->dma, &dma_mask);
    return ret < 0 ? ret : 0;
}

#define PICOCALC_SND_DEFINE(inst)                                                              \
    BUILD_ASSERT(DT_INST_PWMS_CHANNEL_BY_NAME(inst, left) % 2 == 0 &&                           \
                 DT_INST_PWMS_CHANNEL_BY_NAME(inst, left) + 1 ==                              \
                     DT_INST_PWMS_CHANNEL_BY_NAME(inst, right),                               \
                 "Speaker PWM pins must be A and B on the same slice");                       \
    static const struct picocalc_snd_config snd_config_##inst = {                             \
        .left = PWM_DT_SPEC_INST_GET_BY_NAME(inst, left),                                     \
        .right = PWM_DT_SPEC_INST_GET_BY_NAME(inst, right),                                   \
        .dma = DEVICE_DT_GET(DT_INST_DMAS_CTLR(inst)),                                        \
        .channel = DT_INST_DMAS_CELL_BY_IDX(inst, 0, channel),                                 \
        .slot = DT_INST_DMAS_CELL_BY_IDX(inst, 0, slot),                                       \
    };                                                                                        \
    static struct picocalc_snd_data snd_data_##inst;                                           \
    DEVICE_DT_INST_DEFINE(inst, picocalc_snd_init, NULL, &snd_data_##inst, &snd_config_##inst,   \
                          POST_KERNEL, PICOCALC_SND_INIT_PRIORITY, NULL);

DT_INST_FOREACH_STATUS_OKAY(PICOCALC_SND_DEFINE)
