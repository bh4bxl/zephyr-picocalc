# Copyright (c) 2026 BH4BXL
# SPDX-License-Identifier: MIT

if(CONFIG_DISPLAY AND CONFIG_MIPI_DBI AND CONFIG_DT_HAS_SITRONIX_ST7365P_ENABLED)
    zephyr_library()
    zephyr_library_sources(drivers/display_st7365p.c)
endif()
