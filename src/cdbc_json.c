/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* Minimal JSON parser for libcdbc data files.
 * Hardened: depth limit, node limit, strtol advance check, keyword bounds. */

#include "cdbc_json.h"
#include "cdbc_internal.h"
#include <string.h>
#include <ctype.h>

#define CDBC_JSON_MAX_DEPTH 64
#define CDBC_JSON_MAX_NODES 100000

typedef struct {
    const char *p;
    const char *end;
    int         depth;
    int         nodes;
} jctx_t;

static size_t remaining(jctx_t *c) {
    return (c->p < c->end) ? (size_t)(c->end - c->p) : 0;
}

static void skip_ws(jctx_t *c) {
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' ||
           *c->p == '\n' || *c->p == '\r'))
        c->p++;
}

static char peek(jctx_t *c) {
    skip_ws(c);
    return (c->p < c->end) ? *c->p : '\0';
}

static bool eat(jctx_t *c, char ch) {
    skip_ws(c);
    if (c->p < c->end && *c->p == ch) { c->p++; return true; }
    return false;
}

static cdbc_json_t* alloc_node(jctx_t *c, cdbc_json_type_t type) {
    if (c->nodes >= CDBC_JSON_MAX_NODES) return NULL;
    cdbc_json_t *n = (cdbc_json_t *)cdbc_calloc(1, sizeof(cdbc_json_t));
    if (!n) return NULL;
    n->type = type;
    c->nodes++;
    return n;
}

static char* parse_string_val(jctx_t *c) {
    if (!eat(c, '"')) return NULL;
    const char *start = c->p;
    size_t len = 0;
    while (c->p < c->end && *c->p != '"') {
        if (*c->p == '\\' && c->p + 1 < c->end) { c->p += 2; len += 1; }
        else { c->p++; len++; }
    }
    /* require closing quote */
    if (c->p >= c->end) return NULL;

    if (len > 1024 * 1024) return NULL; /* 1MB string limit */

    char *s = (char *)cdbc_malloc(len + 1);
    if (!s) { eat(c, '"'); return NULL; }
    const char *r = start;
    size_t i = 0;
    while (r < c->p) {
        if (*r == '\\' && r + 1 < c->p) {
            r++;
            switch (*r) {
                case 'n': s[i++] = '\n'; break;
                case 't': s[i++] = '\t'; break;
                case '"': s[i++] = '"'; break;
                case '\\': s[i++] = '\\'; break;
                case '/': s[i++] = '/'; break;
                default: s[i++] = *r; break;
            }
            r++;
        } else {
            s[i++] = *r++;
        }
    }
    s[i] = '\0';

    eat(c, '"');
    return s;
}

static cdbc_json_t* parse_value(jctx_t *c);

static cdbc_json_t* parse_object(jctx_t *c) {
    if (c->depth >= CDBC_JSON_MAX_DEPTH) return NULL;
    if (!eat(c, '{')) return NULL;
    cdbc_json_t *obj = alloc_node(c, CDBC_JSON_OBJECT);
    if (!obj) return NULL;
    cdbc_json_t *tail = NULL;

    c->depth++;
    while (peek(c) != '}' && c->p < c->end) {
        char *key = parse_string_val(c);
        if (!key) break;
        if (!eat(c, ':')) { cdbc_free(key); break; }

        cdbc_json_t *val = parse_value(c);
        if (!val) { cdbc_free(key); cdbc_json_free(obj); c->depth--; return NULL; }
        val->key = key;

        if (!tail) { obj->arr.items = val; tail = val; }
        else { tail->next = val; tail = val; }
        obj->arr.count++;

        if (peek(c) != '}' && !eat(c, ',')) break;
    }
    c->depth--;
    if (!eat(c, '}')) { cdbc_json_free(obj); return NULL; }
    return obj;
}

static cdbc_json_t* parse_array(jctx_t *c) {
    if (c->depth >= CDBC_JSON_MAX_DEPTH) return NULL;
    if (!eat(c, '[')) return NULL;
    cdbc_json_t *arr = alloc_node(c, CDBC_JSON_ARRAY);
    if (!arr) return NULL;
    cdbc_json_t *tail = NULL;

    c->depth++;
    while (peek(c) != ']' && c->p < c->end) {
        cdbc_json_t *val = parse_value(c);
        if (!val) break;

        if (!tail) { arr->arr.items = val; tail = val; }
        else { tail->next = val; tail = val; }
        arr->arr.count++;

        if (peek(c) != ']' && !eat(c, ',')) break;
    }
    c->depth--;
    if (!eat(c, ']')) { cdbc_json_free(arr); return NULL; }
    return arr;
}

static cdbc_json_t* parse_value(jctx_t *c) {
    if (c->nodes >= CDBC_JSON_MAX_NODES) return NULL;
    char ch = peek(c);
    if (ch == '\0') return NULL;

    if (ch == '"') {
        cdbc_json_t *n = alloc_node(c, CDBC_JSON_STRING);
        if (!n) return NULL;
        n->str_val = parse_string_val(c);
        if (!n->str_val) { cdbc_free(n); return NULL; }
        return n;
    }
    if (ch == '{') return parse_object(c);
    if (ch == '[') return parse_array(c);
    if (ch == '-' || isdigit((unsigned char)ch)) {
        char *end;
        long val = strtol(c->p, &end, 10);
        if (end == c->p) return NULL; /* non-advancing — malformed number */
        cdbc_json_t *n = alloc_node(c, CDBC_JSON_INT);
        if (!n) return NULL;
        n->int_val = val;
        c->p = end;
        return n;
    }
    /* keyword bounds check: verify enough bytes remain before comparing */
    if (remaining(c) >= 4 && memcmp(c->p, "true", 4) == 0) {
        c->p += 4;
        cdbc_json_t *n = alloc_node(c, CDBC_JSON_BOOL);
        if (!n) return NULL;
        n->bool_val = true;
        return n;
    }
    if (remaining(c) >= 5 && memcmp(c->p, "false", 5) == 0) {
        c->p += 5;
        cdbc_json_t *n = alloc_node(c, CDBC_JSON_BOOL);
        if (!n) return NULL;
        n->bool_val = false;
        return n;
    }
    if (remaining(c) >= 4 && memcmp(c->p, "null", 4) == 0) {
        c->p += 4;
        return alloc_node(c, CDBC_JSON_NULL);
    }
    return NULL;
}

cdbc_json_t* cdbc_json_parse(const char *text, size_t len) {
    if (!text || len == 0) return NULL;
    jctx_t c = { text, text + len, 0, 0 };
    cdbc_json_t *root = parse_value(&c);
    if (!root) return NULL;
    /* Require full consumption: only trailing whitespace allowed */
    skip_ws(&c);
    if (c.p != c.end) {
        cdbc_json_free(root);
        return NULL;
    }
    return root;
}

void cdbc_json_free(cdbc_json_t *node) {
    if (!node) return;
    cdbc_free(node->key);
    if (node->type == CDBC_JSON_STRING)
        cdbc_free(node->str_val);
    if (node->type == CDBC_JSON_OBJECT || node->type == CDBC_JSON_ARRAY) {
        cdbc_json_t *child = node->arr.items;
        while (child) {
            cdbc_json_t *next = child->next;
            cdbc_json_free(child);
            child = next;
        }
    }
    cdbc_free(node);
}

const cdbc_json_t* cdbc_json_get(const cdbc_json_t *obj, const char *key) {
    if (!obj || obj->type != CDBC_JSON_OBJECT) return NULL;
    for (cdbc_json_t *child = obj->arr.items; child; child = child->next)
        if (child->key && strcmp(child->key, key) == 0)
            return child;
    return NULL;
}

const char* cdbc_json_get_str(const cdbc_json_t *obj, const char *key) {
    const cdbc_json_t *v = cdbc_json_get(obj, key);
    return (v && v->type == CDBC_JSON_STRING) ? v->str_val : NULL;
}

long cdbc_json_get_int(const cdbc_json_t *obj, const char *key, long def) {
    const cdbc_json_t *v = cdbc_json_get(obj, key);
    return (v && v->type == CDBC_JSON_INT) ? v->int_val : def;
}

int cdbc_json_array_count(const cdbc_json_t *arr) {
    if (!arr || arr->type != CDBC_JSON_ARRAY) return 0;
    return arr->arr.count;
}

const cdbc_json_t* cdbc_json_array_get(const cdbc_json_t *arr, int index) {
    if (!arr || arr->type != CDBC_JSON_ARRAY) return NULL;
    cdbc_json_t *child = arr->arr.items;
    for (int i = 0; i < index && child; i++)
        child = child->next;
    return child;
}
