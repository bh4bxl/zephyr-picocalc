/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#ifndef PICOCALC_BC_PORT_H
#define PICOCALC_BC_PORT_H

#include "bc_worksheet.h"

#include <stdbool.h>
#include <stddef.h>
#include <status.h>

char *bc_port_strdup(const char *text);
void bc_port_reset_heap(void);
bool bc_port_is_graph(void);
void bc_port_write(const char *text, size_t length);
void bc_port_step(void);
bool bc_vm_worksheet_is_initialized(enum bc_worksheet_mode mode);
BcStatus bc_vm_worksheet_eval(enum bc_worksheet_mode mode, const char *text);

#endif
