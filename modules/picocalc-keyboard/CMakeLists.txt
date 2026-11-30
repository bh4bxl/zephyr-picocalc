# Copyright (c) 2026 BH4BXL
# SPDX-License-Identifier: MIT

if(CONFIG_INPUT AND CONFIG_I2C AND CONFIG_DT_HAS_PICOCALC_KEYBOARD_ENABLED)
    zephyr_include_directories(include)
    zephyr_library()
    zephyr_library_sources(drivers/input/input_picocalc_keyboard.c)
endif()
