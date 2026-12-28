# Copyright (c) 2026 BH4BXL
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.28.0)

list(APPEND EXTRA_ZEPHYR_MODULES
    "${CMAKE_CURRENT_SOURCE_DIR}/../modules/picocalc-keyboard"
    "${CMAKE_CURRENT_SOURCE_DIR}/../modules/picocalc-snd"
    "${CMAKE_CURRENT_SOURCE_DIR}/../modules/picocalc-psram"
    "${CMAKE_CURRENT_SOURCE_DIR}/../modules/picocalc-st7365p"
)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(hello_world)

target_sources(app PRIVATE
    src/main.c
    src/storage/sd_card.c
    src/storage/script_files.c
    src/storage/psram_benchmark.c
    src/storage/worksheet_history.c
    src/ui/fonts/chicago_kare_18.c
    src/ui/graph.c
    src/ui/picocalc_ui.c
    src/ui/theme.c
)
if(CONFIG_SOC_SERIES_RP2350 AND CONFIG_FLASH_RPI_PICO)
    target_sources(app PRIVATE src/storage/rp2350_flash.c)
    zephyr_ld_options(-Wl,--wrap=flash_write_partial)
    # Keep the SPI0 DMA fill buffer independent of the flash XIP cache.
    zephyr_code_relocate(FILES ${ZEPHYR_BASE}/drivers/sdhc/sdhc_spi.c
                         LOCATION RAM_RODATA FILTER ".*sdhc_ones$")
    zephyr_ld_options(-Wl,--wrap=disk_read)
endif()

target_include_directories(app PRIVATE src)
generate_inc_file_for_target(app
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/error.wav"
    "${ZEPHYR_BINARY_DIR}/include/generated/picocalc_error_wav.inc"
)
add_subdirectory(src/bc)
