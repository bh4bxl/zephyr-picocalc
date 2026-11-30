# Copyright (c) 2026 BH4BXL
# SPDX-License-Identifier: MIT

zephyr_include_directories(include)
if(CONFIG_PIO_RPI_PICO AND CONFIG_DMA AND CONFIG_DT_HAS_PICOCALC_SPI_PSRAM_ENABLED)
    zephyr_library()
    zephyr_library_sources(drivers/picocalc_psram.c)
endif()
