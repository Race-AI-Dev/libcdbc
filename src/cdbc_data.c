/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* Data-driven lookups: signal names, per-DBC mappings.
 * All loaded from external JSON files. No hardcoded domain knowledge. */

#include "cdbc/cdbc.h"
#include "cdbc_internal.h"
#include "cdbc_json.h"
#include <stdio.h>
#include <ctype.h>

/* ── Mapping types ────────────────────────────────────────────────── */

typedef struct {
    char    *vendor;
    uint16_t signal_id;
} mapping_entry_t;

typedef struct {
    char    *magnitude;
    char    *sign;
    uint16_t signal_id;
    int      negate_when;
} composite_rule_t;

/* ── Mapping object ───────────────────────────────────────────────── */

struct cdbc_mapping {
    mapping_entry_t  *entries;
    int               entry_count;
    composite_rule_t *rules;
    int               rule_count;
};

/* ── Signal names ────────────────────────────────────────────────── */

typedef struct {
    uint16_t id;
    char    *name;
} signal_entry_t;

static signal_entry_t *signals = NULL;
static int signal_count = 0;

/* ── File reader ───────────────────────────────────────────────────── */

static char* read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 10 * 1024 * 1024) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *buf = (char *)cdbc_malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz) { cdbc_free(buf); return NULL; }
    buf[rd] = '\0';
    *out_len = rd;
    return buf;
}

/* ── Helper: look up signal ID by name ────────────────────────────── */

static uint16_t find_signal_id(const char *name) {
    if (!name) return CDBC_SIG_NONE;
    for (int i = 0; i < signal_count; i++)
        if (strcmp(name, signals[i].name) == 0)
            return signals[i].id;
    return CDBC_SIG_NONE;
}

/* ── Mapping object ───────────────────────────────────────────────── */

static void mapping_clear(cdbc_mapping_t *map) {
    if (!map) return;
    for (int i = 0; i < map->entry_count; i++) cdbc_free(map->entries[i].vendor);
    cdbc_free(map->entries); map->entries = NULL; map->entry_count = 0;
    for (int i = 0; i < map->rule_count; i++) {
        cdbc_free(map->rules[i].magnitude);
        cdbc_free(map->rules[i].sign);
    }
    cdbc_free(map->rules); map->rules = NULL; map->rule_count = 0;
}

cdbc_mapping_t* cdbc_mapping_load_from_buffer(const char *text, size_t len) {
    if (!text || len == 0) return NULL;
    cdbc_json_t *root = cdbc_json_parse(text, len);
    if (!root || root->type != CDBC_JSON_OBJECT) { cdbc_json_free(root); return NULL; }

    cdbc_mapping_t *map = (cdbc_mapping_t *)cdbc_calloc(1, sizeof(cdbc_mapping_t));
    if (!map) { cdbc_json_free(root); return NULL; }

    /* Count entries */
    int entry_cap = 0, comp_cap = 0;
    for (cdbc_json_t *child = root->arr.items; child; child = child->next) {
        if (!child->key) continue;
        if (child->key[0] == '_') {
            if (strcmp(child->key, "_composites") == 0 && child->type == CDBC_JSON_OBJECT)
                for (cdbc_json_t *cc = child->arr.items; cc; cc = cc->next)
                    comp_cap++;
        } else {
            entry_cap++;
        }
    }

    if (entry_cap > 0) {
        map->entries = (mapping_entry_t *)cdbc_calloc(entry_cap, sizeof(mapping_entry_t));
        if (!map->entries) goto fail;
    }

    /* Parse vendor -> signal mappings */
    for (cdbc_json_t *child = root->arr.items; child; child = child->next) {
        if (!child->key || child->key[0] == '_') continue;
        if (child->type != CDBC_JSON_STRING || !child->str_val) continue;

        uint16_t sid = find_signal_id(child->str_val);
        if (sid == CDBC_SIG_NONE) goto fail;

        map->entries[map->entry_count].vendor = cdbc_dup_str(child->key);
        if (!map->entries[map->entry_count].vendor) goto fail;
        map->entries[map->entry_count].signal_id = sid;
        map->entry_count++;
    }

    /* Parse _composites */
    const cdbc_json_t *comp_obj = cdbc_json_get(root, "_composites");
    if (comp_obj && comp_obj->type == CDBC_JSON_OBJECT && comp_cap > 0) {
        map->rules = (composite_rule_t *)cdbc_calloc(comp_cap, sizeof(composite_rule_t));
        if (!map->rules) goto fail;

        for (cdbc_json_t *cc = comp_obj->arr.items; cc; cc = cc->next) {
            if (!cc->key || cc->type != CDBC_JSON_OBJECT) continue;

            uint16_t sid = find_signal_id(cc->key);
            if (sid == CDBC_SIG_NONE) goto fail;

            const char *mag = cdbc_json_get_str(cc, "magnitude");
            const char *sgn = cdbc_json_get_str(cc, "sign");
            long nw = cdbc_json_get_int(cc, "negate_when", 0);
            if (!mag || !sgn) continue;

            map->rules[map->rule_count].magnitude = cdbc_dup_str(mag);
            map->rules[map->rule_count].sign = cdbc_dup_str(sgn);
            if (!map->rules[map->rule_count].magnitude ||
                !map->rules[map->rule_count].sign) goto fail;
            map->rules[map->rule_count].signal_id = sid;
            map->rules[map->rule_count].negate_when = (int)nw;
            map->rule_count++;
        }
    }

    cdbc_json_free(root);
    return map;

fail:
    cdbc_json_free(root);
    mapping_clear(map);
    cdbc_free(map);
    return NULL;
}

cdbc_mapping_t* cdbc_mapping_load(const char *path) {
    size_t len;
    char *text = read_file(path, &len);
    if (!text) return NULL;
    cdbc_mapping_t *map = cdbc_mapping_load_from_buffer(text, len);
    cdbc_free(text);
    return map;
}

void cdbc_mapping_free(cdbc_mapping_t *map) {
    if (!map) return;
    mapping_clear(map);
    cdbc_free(map);
}

uint16_t cdbc_mapping_resolve(const cdbc_mapping_t *map, const char *vendor_name) {
    if (!map || !vendor_name) return CDBC_SIG_NONE;
    for (int i = 0; i < map->entry_count; i++)
        if (strcmp(vendor_name, map->entries[i].vendor) == 0)
            return map->entries[i].signal_id;
    return CDBC_SIG_NONE;
}

/* ── Load signals ────────────────────────────────────────────────── */

static void free_signals(void) {
    for (int i = 0; i < signal_count; i++) cdbc_free(signals[i].name);
    cdbc_free(signals); signals = NULL; signal_count = 0;
}

static int load_signals_text(const char *text, size_t len) {
    if (!text || len == 0) return -1;
    cdbc_json_t *root = cdbc_json_parse(text, len);
    if (!root || root->type != CDBC_JSON_ARRAY) { cdbc_json_free(root); return -1; }

    free_signals();

    int count = cdbc_json_array_count(root);
    if (count <= 0 || count > 10000) { cdbc_json_free(root); return -1; }

    signals = (signal_entry_t *)cdbc_calloc(count, sizeof(signal_entry_t));
    if (!signals) { cdbc_json_free(root); return -1; }

    for (int i = 0; i < count; i++) {
        const cdbc_json_t *e = cdbc_json_array_get(root, i);
        long id = cdbc_json_get_int(e, "id", -1);
        const char *name = cdbc_json_get_str(e, "name");
        if (id < 0 || id > 0xFFFE || !name) continue;
        signals[signal_count].id = (uint16_t)id;
        signals[signal_count].name = cdbc_dup_str(name);
        if (!signals[signal_count].name) {
            free_signals();
            cdbc_json_free(root);
            return -1;
        }
        signal_count++;
    }

    cdbc_json_free(root);
    return signal_count;
}

int cdbc_load_signals(const char *json_path) {
    size_t len;
    char *text = read_file(json_path, &len);
    if (!text) return -1;
    int rc = load_signals_text(text, len);
    cdbc_free(text);
    return rc;
}

int cdbc_load_signals_buffer(const char *json_text, size_t len) {
    return load_signals_text(json_text, len);
}

/* ── Init / Shutdown ──────────────────────────────────────────────── */

int cdbc_init(const char *signals_path) {
    cdbc_shutdown();
    return cdbc_load_signals(signals_path) < 0 ? -1 : 0;
}

int cdbc_init_from_buffer(const char *sig_text, size_t sig_len) {
    cdbc_shutdown();
    return cdbc_load_signals_buffer(sig_text, sig_len) < 0 ? -1 : 0;
}

void cdbc_shutdown(void) {
    free_signals();
}

/* ── Lookup: signal name by ID ────────────────────────────────────── */

const char* cdbc_signal_name_ptr(uint16_t id) {
    for (int i = 0; i < signal_count; i++)
        if (signals[i].id == id)
            return signals[i].name;
    return NULL;
}

/* ── Mapping composites (returned to caller) ──────────────────────── */

cdbc_composite_hint_t* cdbc_mapping_composites_create(const cdbc_mapping_t *map, uint16_t *out_count) {
    if (!out_count) return NULL;
    *out_count = 0;
    if (!map || map->rule_count == 0) return NULL;

    cdbc_composite_hint_t *hints = (cdbc_composite_hint_t *)cdbc_calloc(
        map->rule_count, sizeof(cdbc_composite_hint_t));
    if (!hints) return NULL;

    for (int i = 0; i < map->rule_count; i++) {
        hints[i].magnitude_name = cdbc_dup_str(map->rules[i].magnitude);
        hints[i].sign_name = cdbc_dup_str(map->rules[i].sign);
        if (!hints[i].magnitude_name || !hints[i].sign_name) {
            cdbc_composites_free(hints, (uint16_t)(i + 1));
            *out_count = 0;
            return NULL;
        }
        hints[i].signal_id = map->rules[i].signal_id;
        hints[i].negate_when = map->rules[i].negate_when;
    }

    *out_count = (uint16_t)map->rule_count;
    return hints;
}
