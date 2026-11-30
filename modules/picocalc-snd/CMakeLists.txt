# Copyright (c) 2026 BH4BXL
# SPDX-License-Identifier: MIT

if(CONFIG_PWM AND CONFIG_DMA AND CONFIG_DT_HAS_PICOCALC_PWM_SPEAKERS_ENABLED)
    zephyr_include_directories(include)
    zephyr_library()
    zephyr_library_sources(drivers/picocalc_snd.c drivers/wav_pcm.c)
endif()
