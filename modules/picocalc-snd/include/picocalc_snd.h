/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_SND_H
#define PICOCALC_SND_H

#include <stddef.h>
#include <stdint.h>

struct device;

/* Start playback from thread context. WAV data must remain valid and unchanged
 * throughout playback. The function returns -EBUSY if playback is in progress.
 */
int picocalc_snd_play_wav(const struct device *dev, const uint8_t *wav, size_t length);

#endif
