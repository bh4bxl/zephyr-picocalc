/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_WAV_PCM_H
#define PICOCALC_WAV_PCM_H

#include <stddef.h>
#include <stdint.h>

struct wav_pcm {
    const uint8_t *samples;
    size_t frames;
    uint32_t rate;
    uint16_t channels;
    uint16_t frame_size;
    uint16_t bits;
};

struct wav_pcm_stream {
    struct wav_pcm pcm;
    size_t total;
    size_t offset;
    size_t source_frame;
    size_t ramp;
    uint32_t phase;
    uint32_t rate;
    uint32_t last;
    uint16_t period;
};

int wav_pcm_init(struct wav_pcm_stream *stream, const uint8_t *wav, size_t length,
                 uint32_t rate, uint16_t period, size_t max_frames);
size_t wav_pcm_next(struct wav_pcm_stream *stream, uint32_t *output, size_t capacity);

#endif
