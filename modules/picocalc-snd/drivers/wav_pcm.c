/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#include "wav_pcm.h"

#include <errno.h>
#include <string.h>

#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/util.h>

#define WAV_HEADER_SIZE 12
#define WAV_CHUNK_HEADER_SIZE 8
#define WAV_PCM_FORMAT_SIZE 16
#define WAV_FORMAT_PCM 1
#define WAV_MIN_SAMPLE_RATE 8000
#define WAV_MAX_SAMPLE_RATE 48000
#define PWM_FADE_MS 4

static int parse_wav(const uint8_t *wav, size_t length, struct wav_pcm *pcm)
{
    if (length < WAV_HEADER_SIZE || memcmp(wav, "RIFF", 4) != 0 ||
        memcmp(wav + 8, "WAVE", 4) != 0) {
        return -EINVAL;
    }

    uint32_t riff_size = sys_get_le32(wav + 4);

    if (riff_size < 4 || riff_size > length - WAV_CHUNK_HEADER_SIZE) {
        return -EINVAL;
    }

    const uint8_t *format = NULL;
    size_t sample_bytes = 0;
    size_t end = WAV_CHUNK_HEADER_SIZE + (size_t)riff_size;

    for (size_t offset = WAV_HEADER_SIZE; offset < end;) {
        if (end - offset < WAV_CHUNK_HEADER_SIZE) {
            return -EINVAL;
        }

        const uint8_t *chunk = wav + offset;
        uint32_t chunk_size = sys_get_le32(chunk + 4);

        offset += WAV_CHUNK_HEADER_SIZE;
        if (chunk_size > end - offset || (chunk_size & 1U) > end - offset - chunk_size) {
            return -EINVAL;
        }
        if (memcmp(chunk, "fmt ", 4) == 0 && !format) {
            if (chunk_size < WAV_PCM_FORMAT_SIZE) {
                return -EINVAL;
            }
            format = wav + offset;
        } else if (memcmp(chunk, "data", 4) == 0 && !pcm->samples) {
            pcm->samples = wav + offset;
            sample_bytes = chunk_size;
        }
        offset += (size_t)chunk_size + (chunk_size & 1U);
    }

    if (!format || !pcm->samples || !sample_bytes) {
        return -EINVAL;
    }
    pcm->channels = sys_get_le16(format + 2);
    pcm->rate = sys_get_le32(format + 4);
    pcm->frame_size = sys_get_le16(format + 12);
    pcm->bits = sys_get_le16(format + 14);

    if (sys_get_le16(format) != WAV_FORMAT_PCM || (pcm->channels != 1 && pcm->channels != 2) ||
        (pcm->bits != 8 && pcm->bits != 16) ||
        pcm->rate < WAV_MIN_SAMPLE_RATE || pcm->rate > WAV_MAX_SAMPLE_RATE) {
        return -ENOTSUP;
    }
    if (pcm->frame_size != pcm->channels * (pcm->bits / 8) ||
        sample_bytes % pcm->frame_size != 0) {
        return -EINVAL;
    }

    pcm->frames = sample_bytes / pcm->frame_size;
    return 0;
}

static int32_t sample_at(const struct wav_pcm *pcm, size_t frame, unsigned int channel)
{
    const uint8_t *sample = pcm->samples + frame * pcm->frame_size + channel * (pcm->bits / 8);

    return pcm->bits == 16 ? (int16_t)sys_get_le16(sample) : ((int32_t)*sample - 128) * 256;
}

static uint32_t pwm_level(const struct wav_pcm *pcm, size_t frame, uint32_t fraction,
                          unsigned int channel, uint16_t period)
{
    int32_t first = sample_at(pcm, frame, channel);
    int32_t next = sample_at(pcm, MIN(frame + 1, pcm->frames - 1), channel);
    int32_t sample = first + (next - first) * (int32_t)fraction / 32768;

    /* Leave headroom around the carrier midpoint on both channels. */
    return (uint32_t)(sample / 2 + 32768) * period / 65536;
}

static uint32_t scale_levels(uint32_t levels, uint32_t numerator, uint32_t denominator)
{
    uint32_t left = (levels & UINT16_MAX) * numerator / denominator;
    uint32_t right = (levels >> 16) * numerator / denominator;

    return left | (right << 16);
}

int wav_pcm_init(struct wav_pcm_stream *stream, const uint8_t *wav, size_t length,
                 uint32_t rate, uint16_t period, size_t max_frames)
{
    *stream = (struct wav_pcm_stream){.rate = rate, .period = period};
    int ret = parse_wav(wav, length, &stream->pcm);

    if (ret < 0) {
        return ret;
    }
    if (rate < WAV_MIN_SAMPLE_RATE || rate > WAV_MAX_SAMPLE_RATE + 100 || period == 0) {
        return -EINVAL;
    }

    stream->ramp = rate * PWM_FADE_MS / 1000;
    uint64_t frames = ((uint64_t)stream->pcm.frames * rate + stream->pcm.rate - 1) /
                      stream->pcm.rate;

    if (max_frames < 2 * stream->ramp || frames > max_frames - 2 * stream->ramp) {
        return -EFBIG;
    }
    stream->total = frames + 2 * stream->ramp;
    return 0;
}

static uint32_t current_levels(const struct wav_pcm_stream *stream)
{
    const struct wav_pcm *pcm = &stream->pcm;
    uint32_t fraction = stream->phase * 32768 / stream->rate;
    uint32_t left = pwm_level(pcm, stream->source_frame, fraction, 0, stream->period);
    uint32_t right = pcm->channels == 2
                         ? pwm_level(pcm, stream->source_frame, fraction, 1, stream->period)
                         : left;

    return left | (right << 16);
}

size_t wav_pcm_next(struct wav_pcm_stream *stream, uint32_t *output, size_t capacity)
{
    size_t count = MIN(capacity, stream->total - stream->offset);
    size_t fade_out = stream->total - stream->ramp;

    for (size_t i = 0; i < count; i++, stream->offset++) {
        if (stream->offset < stream->ramp) {
            output[i] = scale_levels(current_levels(stream), stream->offset, stream->ramp);
        } else if (stream->offset < fade_out) {
            stream->last = current_levels(stream);
            output[i] = stream->last;
            stream->phase += stream->pcm.rate;
            stream->source_frame += stream->phase / stream->rate;
            stream->phase %= stream->rate;
        } else {
            output[i] = scale_levels(stream->last, stream->total - stream->offset - 1,
                                     stream->ramp);
        }
    }
    return count;
}
