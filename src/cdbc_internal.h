/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* Internal shared utilities. Not part of the public API. */

#ifndef CDBC_INTERNAL_H
#define CDBC_INTERNAL_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "cdbc/cdbc.h"

/* ── Allocator indirection ────────────────────────────────────────── */

extern cdbc_allocator_t cdbc_alloc_g;

#define cdbc_malloc(sz)        cdbc_alloc_g.malloc((sz))
#define cdbc_calloc(n, sz)     cdbc_alloc_g.calloc((n), (sz))
#define cdbc_realloc(ptr, sz)  cdbc_alloc_g.realloc((ptr), (sz))
#define cdbc_free(ptr)         cdbc_alloc_g.free((ptr))

/* Safe strdup that maps NULL to "" and checks allocation. */
static inline char* cdbc_dup_str(const char *s) {
    const char *src = s ? s : "";
    size_t len = strlen(src) + 1;
    char *out = (char *)cdbc_malloc(len);
    if (!out) return NULL;
    memcpy(out, src, len);
    return out;
}

/* ── Shared signal free (used by binary.c and compiler.c) ────────── */

static inline void cdbc_signal_free_fields(cdbc_signal_t *sig) {
    if (!sig) return;
    cdbc_free(sig->display_name);
    cdbc_free(sig->original_name);
    cdbc_free(sig->unit);
    if (sig->value_table) {
        for (int i = 0; i < sig->value_table_count; i++)
            cdbc_free(sig->value_table[i].label);
        cdbc_free(sig->value_table);
    }
}

/* ── Internal functions (not part of the public API) ──────────────── */

/* Individual data loaders — used by cdbc_init, exposed for tests. */
int  cdbc_load_signals(const char* path);
int  cdbc_load_signals_buffer(const char* text, size_t len);

/* Schema serialization — used internally by cdbc_schema_save. */
int  cdbc_schema_serialize(const cdbc_schema_t* schema, uint8_t** out_data, size_t* out_len);
void cdbc_buffer_free(uint8_t* data);

#endif /* CDBC_INTERNAL_H */
