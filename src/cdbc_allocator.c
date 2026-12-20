/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */

#include "cdbc_internal.h"

cdbc_allocator_t cdbc_alloc_g = {
    malloc, calloc, realloc, free
};

void cdbc_set_allocator(const cdbc_allocator_t *alloc) {
    if (alloc) {
        cdbc_alloc_g = *alloc;
    } else {
        cdbc_alloc_g.malloc  = malloc;
        cdbc_alloc_g.calloc  = calloc;
        cdbc_alloc_g.realloc = realloc;
        cdbc_alloc_g.free    = free;
    }
}
