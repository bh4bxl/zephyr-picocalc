# Copyright (c) 2026 BH4BXL
# SPDX-License-Identifier: MIT

add_library(picocalc_bc STATIC)
target_link_libraries(picocalc_bc PRIVATE zephyr_interface)
target_link_libraries(app PRIVATE picocalc_bc)
target_include_directories(picocalc_bc PRIVATE . .. upstream/include)
target_compile_definitions(picocalc_bc PRIVATE
    BC_PICOCALC
    BC_ENABLED=1
    DC_ENABLED=1
    BC_ENABLE_EXTRA_MATH=0
    BC_ENABLE_HISTORY=0
    BC_ENABLE_NLS=0
    BC_NO_COMPUTED_GOTO
    NDEBUG
    malloc=bc_port_malloc
    realloc=bc_port_realloc
    free=bc_port_free
    strdup=bc_port_strdup
)
target_sources(picocalc_bc PRIVATE
    bc_port.c
    upstream/gen/lib.c
    upstream/src/bc_lex.c
    upstream/src/bc_parse.c
    upstream/src/data.c
    upstream/src/dc_lex.c
    upstream/src/dc_parse.c
    upstream/src/file.c
    upstream/src/lang.c
    upstream/src/lex.c
    upstream/src/num.c
    upstream/src/parse.c
    upstream/src/program.c
    upstream/src/vector.c
    upstream/src/vm.c
)
