/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* Minimal JSON parser for libcdbc data files.
 * Only handles the subset we need: objects, arrays, strings, integers.
 * Not a general-purpose parser -- designed for trusted data files. */

#ifndef CDBC_JSON_H
#define CDBC_JSON_H

#include <stdbool.h>
#include <stddef.h>

typedef enum {
    CDBC_JSON_NULL,
    CDBC_JSON_BOOL,
    CDBC_JSON_INT,
    CDBC_JSON_STRING,
    CDBC_JSON_ARRAY,
    CDBC_JSON_OBJECT,
} cdbc_json_type_t;

typedef struct cdbc_json cdbc_json_t;

struct cdbc_json {
    cdbc_json_type_t type;
    char            *key;           /* owned, NULL for array elements */
    union {
        bool         bool_val;
        long         int_val;
        char        *str_val;       /* owned */
        struct {
            cdbc_json_t *items;     /* owned array */
            int          count;
        } arr;
    };
    cdbc_json_t     *next;          /* sibling in object/array */
};

/* Parse JSON text. Returns root node or NULL on error. */
cdbc_json_t* cdbc_json_parse(const char *text, size_t len);

/* Free a parsed JSON tree. */
void cdbc_json_free(cdbc_json_t *node);

/* Lookup helpers for objects. */
const cdbc_json_t* cdbc_json_get(const cdbc_json_t *obj, const char *key);
const char*        cdbc_json_get_str(const cdbc_json_t *obj, const char *key);
long               cdbc_json_get_int(const cdbc_json_t *obj, const char *key, long def);

/* Array iteration. */
int                cdbc_json_array_count(const cdbc_json_t *arr);
const cdbc_json_t* cdbc_json_array_get(const cdbc_json_t *arr, int index);

#endif /* CDBC_JSON_H */
