/*
 * Copyright (c) 2026 BH4BXL
 * SPDX-License-Identifier: MIT
 */

#include "bc_heap_sizes.h"
#include "bc_port.h"
#include "bc_worksheet.h"

#include <errno.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/sys/sys_heap.h>

#include <vm.h>

#if DT_NODE_HAS_STATUS(DT_NODELABEL(psram), okay)
#include <zephyr/device.h>
#include <zephyr/sys/crc.h>

#include <picocalc_psram.h>

#include "storage/psram_layout.h"

#define PSRAM_NODE DT_NODELABEL(psram)

BUILD_ASSERT(DT_PROP(PSRAM_NODE, size_bytes) >= PICOCALC_PSRAM_PROTECTED_END);

static const struct device *const psram = DEVICE_DT_GET(PSRAM_NODE);
static const uint32_t session_offsets[BC_WORKSHEET_MODE_COUNT] = {
    [BC_WORKSHEET_BC] = PICOCALC_PSRAM_BC_HEAP_OFFSET,
    [BC_WORKSHEET_DC] = PICOCALC_PSRAM_DC_HEAP_OFFSET,
};
static uint32_t session_crc[BC_WORKSHEET_MODE_COUNT];
#endif
#define BC_INSTRUCTION_LIMIT 100000

#define BC_GRAPH_HEAP_SIZE (32 * 1024)
#define BC_SCRIPT_CAPACITY (16 * 1024 + 2)

static struct sys_heap heaps[BC_SESSION_COUNT];
/* Plotting and loading scripts are mutually exclusive on the UI thread. */
static union {
    _Alignas(void *) unsigned char graph_heap[BC_GRAPH_HEAP_SIZE];
    char script[BC_SCRIPT_CAPACITY];
} scratch;
/* Both interpreters must resume at the same address because their heaps contain pointers. */
static union {
    _Alignas(void *) unsigned char bc[BC_HEAP_SIZE];
    _Alignas(void *) unsigned char dc[DC_HEAP_SIZE];
} session_heap;
static enum bc_worksheet_mode resident = BC_SESSION_COUNT;

static const struct {
    unsigned char *memory;
    size_t size;
} heap_storage[BC_SESSION_COUNT] = {
    [BC_WORKSHEET_BC] = {session_heap.bc, sizeof(session_heap.bc)},
    [BC_WORKSHEET_DC] = {session_heap.dc, sizeof(session_heap.dc)},
    [BC_WORKSHEET_GRAPH] = {scratch.graph_heap, sizeof(scratch.graph_heap)},
};
static enum bc_worksheet_mode current_mode;
static char *output;
static size_t output_length;
static size_t output_capacity;
static unsigned int instructions_left;
static bool instruction_limit_hit;
static bool output_truncated;

static int save_session(enum bc_worksheet_mode mode)
{
#if DT_NODE_HAS_STATUS(DT_NODELABEL(psram), okay)
    const unsigned char *memory = heap_storage[mode].memory;
    const size_t size = heap_storage[mode].size;
    const uint32_t offset = session_offsets[mode];
    const uint32_t crc = crc32_ieee(memory, size);
    uint8_t buffer[256];
    int ret = picocalc_psram_write(psram, offset, memory, size);

    if (ret < 0) {
        return ret;
    }
    for (size_t i = 0; i < size; i += sizeof(buffer)) {
        size_t count = MIN(size - i, sizeof(buffer));

        ret = picocalc_psram_read(psram, offset + i, buffer, count);
        if (ret < 0) {
            return ret;
        }
        if (memcmp(buffer, memory + i, count) != 0) {
            return -EILSEQ;
        }
    }
    session_crc[mode] = crc;
    return 0;
#else
    (void)mode;
    return -ENODEV;
#endif
}

static int restore_session(enum bc_worksheet_mode mode)
{
#if DT_NODE_HAS_STATUS(DT_NODELABEL(psram), okay)
    unsigned char *memory = heap_storage[mode].memory;
    const size_t size = heap_storage[mode].size;
    int ret = picocalc_psram_read(psram, session_offsets[mode], memory, size);

    if (ret == 0 && crc32_ieee(memory, size) != session_crc[mode]) {
        return -EILSEQ;
    }
    return ret;
#else
    (void)mode;
    return -ENODEV;
#endif
}

int bc_worksheet_activate(enum bc_worksheet_mode mode)
{
    if ((unsigned int)mode >= BC_WORKSHEET_MODE_COUNT) {
        return -EINVAL;
    }
    if (resident == mode) {
        return 0;
    }

    enum bc_worksheet_mode previous = resident;
    bool had_session = previous != BC_SESSION_COUNT && bc_vm_worksheet_is_initialized(previous);

    if (had_session) {
        int ret = save_session(previous);

        if (ret < 0) {
            return ret;
        }
    }

    resident = BC_SESSION_COUNT;
    if (bc_vm_worksheet_is_initialized(mode)) {
        int ret = restore_session(mode);

        if (ret < 0) {
            /* A failed read may have overwritten part of the shared arena. */
            if (had_session && restore_session(previous) == 0) {
                resident = previous;
            }
            return ret;
        }
    }
    resident = mode;
    return 0;
}

bool bc_port_is_graph(void)
{
    return current_mode == BC_WORKSHEET_GRAPH;
}

char *bc_worksheet_script_buffer(size_t *capacity)
{
    bc_worksheet_reset_graph();
    *capacity = sizeof(scratch.script);
    return scratch.script;
}

void bc_port_reset_heap(void)
{
    sys_heap_init(&heaps[current_mode], heap_storage[current_mode].memory,
                  heap_storage[current_mode].size);
}

void *bc_port_malloc(size_t size)
{
    return sys_heap_alloc(&heaps[current_mode], size);
}

void *bc_port_realloc(void *ptr, size_t size)
{
    return sys_heap_realloc(&heaps[current_mode], ptr, size);
}

void bc_port_free(void *ptr)
{
    sys_heap_free(&heaps[current_mode], ptr);
}

char *bc_port_strdup(const char *text)
{
    size_t size = strlen(text) + 1;
    char *copy = bc_port_malloc(size);

    return copy ? memcpy(copy, text, size) : NULL;
}

void bc_port_write(const char *text, size_t length)
{
    size_t room = output_capacity - output_length - 1;

    if (length > room) {
        length = room;
        output_truncated = true;
    }
    memcpy(output + output_length, text, length);
    output_length += length;
}

void bc_port_step(void)
{
    if (instructions_left == 0) {
        instruction_limit_hit = true;
        vm->status = BC_STATUS_ERROR_EXEC;
        BC_JMP;
    }
    instructions_left--;
}

enum bc_worksheet_result bc_worksheet_eval(enum bc_worksheet_mode mode, const char *text,
                                           char *result, size_t capacity)
{
    if (capacity == 0 || (unsigned int)mode >= BC_SESSION_COUNT) {
        return BC_WORKSHEET_ERROR;
    }
    if (mode != BC_WORKSHEET_GRAPH) {
        int ret = bc_worksheet_activate(mode);

        if (ret < 0) {
            snprintf(result, capacity, "Could not switch interpreter in PSRAM (%d)", ret);
            return BC_WORKSHEET_ERROR;
        }
    }
    current_mode = mode;
    output = result;
    output_capacity = capacity;
    output_length = 0;
    instructions_left = BC_INSTRUCTION_LIMIT;
    instruction_limit_hit = false;
    output_truncated = false;

    BcStatus status = bc_vm_worksheet_eval(mode, text);

    if (instruction_limit_hit) {
        output_length = 0;
        output_truncated = false;
        bc_port_write("Calculation limit reached", strlen("Calculation limit reached"));
    } else {
        while (output_length && output[output_length - 1] == '\n') {
            output_length--;
        }
    }
    if (output_truncated && capacity >= 4) {
        if (output_length > capacity - 4) {
            output_length = capacity - 4;
        }
        memcpy(output + output_length, "...", 3);
        output_length += 3;
    }
    output[output_length] = '\0';

    if (status == BC_STATUS_QUIT) {
        return BC_WORKSHEET_QUIT;
    }
    return status == BC_STATUS_SUCCESS ? BC_WORKSHEET_OK : BC_WORKSHEET_ERROR;
}
