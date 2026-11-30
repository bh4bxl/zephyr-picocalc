/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_BC_WORKSHEET_H
#define PICOCALC_BC_WORKSHEET_H

#include <stddef.h>

enum bc_worksheet_mode {
    BC_WORKSHEET_BC,
    BC_WORKSHEET_DC,
    BC_WORKSHEET_MODE_COUNT,
    BC_WORKSHEET_GRAPH = BC_WORKSHEET_MODE_COUNT,
    BC_SESSION_COUNT,
};

enum bc_worksheet_result {
    BC_WORKSHEET_OK,
    BC_WORKSHEET_ERROR,
    BC_WORKSHEET_QUIT,
};

/* Select the resident BC or DC session on the UI thread. Returns a negative errno on failure. */
int bc_worksheet_activate(enum bc_worksheet_mode mode);

/* Evaluate on the UI thread. Each mode has an independent persistent session. */
enum bc_worksheet_result bc_worksheet_eval(enum bc_worksheet_mode mode, const char *text,
                                           char *output, size_t capacity);

/* Discard the temporary plotting session. Call on the UI thread. */
void bc_worksheet_reset_graph(void);

/* Borrow script storage on the UI thread. Valid until plotting starts again. */
char *bc_worksheet_script_buffer(size_t *capacity);

#endif
