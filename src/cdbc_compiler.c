/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* Schema compiler: raw signal definitions + mappings -> cdbc_schema_t (draft).
 * Deterministic output: messages sorted by ID, signals by startBit, mux variants by value. */

#include "cdbc/cdbc.h"
#include "cdbc_internal.h"
#include <stdio.h>
#include <time.h>

static bool valid_raw_signal(const cdbc_raw_signal_t *sig) {
    if (!sig) return false;
    if (sig->start_bit < 0 || sig->start_bit > 63) return false;
    if (sig->bit_length < 1 || sig->bit_length > 64) return false;
    if (sig->byte_order != 0 && sig->byte_order != 1) return false;
    if (sig->mux_type != CDBC_MUX_NONE &&
        sig->mux_type != CDBC_MUX_MULTIPLEXOR &&
        sig->mux_type != CDBC_MUX_MULTIPLEXED) return false;
    return true;
}

static void free_temp_signals(cdbc_signal_t *signals, int count) {
    if (!signals) return;
    for (int i = 0; i < count; i++)
        cdbc_signal_free_fields(&signals[i]);
    cdbc_free(signals);
}

static bool copy_value_table(cdbc_signal_t *out, const cdbc_value_entry_t *src, uint16_t count) {
    if (count == 0) return true;
    if (!src) return false;
    out->value_table = (cdbc_value_entry_t *)cdbc_calloc(count, sizeof(cdbc_value_entry_t));
    if (!out->value_table) return false;
    out->value_table_count = count;
    for (int i = 0; i < count; i++) {
        out->value_table[i].raw_value = src[i].raw_value;
        out->value_table[i].label = cdbc_dup_str(src[i].label);
        if (!out->value_table[i].label) return false;
    }
    return true;
}

/* ── Sort helpers ──────────────────────────────────────────────────── */

static int raw_sig_cmp(const void *a, const void *b) {
    int sa = ((const cdbc_raw_signal_t *)a)->start_bit;
    int sb = ((const cdbc_raw_signal_t *)b)->start_bit;
    return (sa > sb) - (sa < sb);
}

static int raw_msg_cmp(const void *a, const void *b) {
    uint32_t ia = ((const cdbc_raw_message_t *)a)->id;
    uint32_t ib = ((const cdbc_raw_message_t *)b)->id;
    return (ia > ib) - (ia < ib);
}

/* ── Lookup helpers ────────────────────────────────────────────────── */

/* Check if a name is in the composite sign-names set */
static bool is_composite_sign(const char *name,
                              const cdbc_composite_hint_t *composites, uint16_t count) {
    if (!name) return false;
    for (int i = 0; i < count; i++)
        if (composites[i].sign_name && strcmp(name, composites[i].sign_name) == 0)
            return true;
    return false;
}

/* Find composite hint by magnitude name */
static const cdbc_composite_hint_t* find_composite(const char *mag_name,
                                                    const cdbc_composite_hint_t *composites,
                                                    uint16_t count) {
    if (!mag_name) return NULL;
    for (int i = 0; i < count; i++)
        if (composites[i].magnitude_name &&
            strcmp(mag_name, composites[i].magnitude_name) == 0)
            return &composites[i];
    return NULL;
}

/* Resolve signal: scoped (message-specific) wins over global (0xFFFFFFFF) */
static uint16_t resolve_signal(const char *name, uint32_t msg_id,
                                  const cdbc_signal_mapping_t *maps, uint16_t count) {
    if (!name) return CDBC_SIG_NONE;
    uint16_t global = CDBC_SIG_NONE;
    for (int i = 0; i < count; i++) {
        if (!maps[i].original_name) continue;
        if (strcmp(maps[i].original_name, name) != 0) continue;
        if (maps[i].message_id == msg_id)
            return maps[i].signal_id;
        if (maps[i].message_id == 0xFFFFFFFF)
            global = maps[i].signal_id;
    }
    return global;
}


/* Find a raw signal by name in a message */
static const cdbc_raw_signal_t* find_raw_signal(const char *name,
                                                 const cdbc_raw_signal_t *sigs,
                                                 uint16_t count) {
    if (!name || !sigs) return NULL;
    for (int i = 0; i < count; i++)
        if (sigs[i].name && strcmp(sigs[i].name, name) == 0)
            return &sigs[i];
    return NULL;
}

/* ── Display name resolution ───────────────────────────────────────── */

typedef struct {
    char **names;
    int count;
    int cap;
} name_set_t;

static void ns_init(name_set_t *ns) { ns->names = NULL; ns->count = 0; ns->cap = 0; }

static bool ns_contains(name_set_t *ns, const char *name) {
    for (int i = 0; i < ns->count; i++)
        if (strcmp(ns->names[i], name) == 0) return true;
    return false;
}

static bool ns_add(name_set_t *ns, const char *name) {
    if (ns->count >= ns->cap) {
        int new_cap = ns->cap ? ns->cap * 2 : 64;
        char **tmp = (char **)cdbc_realloc(ns->names, new_cap * sizeof(char *));
        if (!tmp) return false;
        ns->names = tmp;
        ns->cap = new_cap;
    }
    ns->names[ns->count] = cdbc_dup_str(name);
    if (!ns->names[ns->count]) return false;
    ns->count++;
    return true;
}

static void ns_free(name_set_t *ns) {
    for (int i = 0; i < ns->count; i++) cdbc_free(ns->names[i]);
    cdbc_free(ns->names);
}

static char* resolve_display_name(const char *original, uint16_t signal_id,
                                   uint32_t msg_id, uint32_t seq, name_set_t *used) {
    const char *base = (signal_id != CDBC_SIG_NONE)
        ? cdbc_signal_name_ptr(signal_id) : original;
    if (!base) base = original ? original : "";

    char buf[256];
    snprintf(buf, sizeof(buf), "%s", base);
    if (!ns_contains(used, buf)) {
        if (!ns_add(used, buf)) return NULL;
        return cdbc_dup_str(buf);
    }

    snprintf(buf, sizeof(buf), "%s_0x%x", base, msg_id);
    if (!ns_contains(used, buf)) {
        if (!ns_add(used, buf)) return NULL;
        return cdbc_dup_str(buf);
    }

    snprintf(buf, sizeof(buf), "%s_%u", base, seq);
    if (!ns_contains(used, buf)) {
        if (!ns_add(used, buf)) return NULL;
        return cdbc_dup_str(buf);
    }

    /* final fallback: counter suffix */
    for (int n = 2; ; n++) {
        snprintf(buf, sizeof(buf), "%s_%u_%d", base, seq, n);
        if (!ns_contains(used, buf)) {
            if (!ns_add(used, buf)) return NULL;
            return cdbc_dup_str(buf);
        }
    }
}

/* ── Compile ───────────────────────────────────────────────────────── */

cdbc_schema_t* cdbc_compile(
    const cdbc_raw_message_t *messages, uint16_t message_count,
    const cdbc_signal_mapping_t *mappings, uint16_t mapping_count,
    const cdbc_composite_hint_t *composites, uint16_t composite_count,
    const cdbc_metadata_t *meta)
{
    cdbc_schema_t *schema = NULL;
    /* Sort messages by ID */
    cdbc_raw_message_t *sorted_msgs = NULL;
    cdbc_raw_signal_t *raw_sigs = NULL;
    cdbc_signal_t *static_sigs = NULL;
    cdbc_signal_t *var_sigs = NULL;
    int *mux_vals = NULL;
    int static_count = 0;
    int var_count = 0;
    int static_temp_cap = 0;
    int var_temp_cap = 0;

    if (!meta) return NULL;
    if (message_count > 0 && !messages) return NULL;
    if (mapping_count > 0 && !mappings) return NULL;
    if (composite_count > 0 && !composites) return NULL;

    if (message_count > 0) {
        sorted_msgs = (cdbc_raw_message_t *)cdbc_malloc(message_count * sizeof(cdbc_raw_message_t));
        if (!sorted_msgs) return NULL;
        memcpy(sorted_msgs, messages, message_count * sizeof(cdbc_raw_message_t));
        qsort(sorted_msgs, message_count, sizeof(cdbc_raw_message_t), raw_msg_cmp);
    }

    uint32_t next_id = 1;
    name_set_t used_names;
    ns_init(&used_names);

    /* Track emitted signals — bitset for O(1) lookup, no overflow */
    #define EMITTED_MAX 65536
    uint8_t *emitted = (uint8_t *)cdbc_calloc(EMITTED_MAX / 8, 1);
    if (!emitted) { cdbc_free(sorted_msgs); ns_free(&used_names); return NULL; }

    #define EMIT_SET(id) (emitted[(id)/8] |= (1 << ((id)%8)))
    #define EMIT_HAS(id) (emitted[(id)/8] & (1 << ((id)%8)))

    /* Pre-reserve composite signal IDs */
    for (int i = 0; i < composite_count; i++) {
        uint16_t cid = composites[i].signal_id;
        if (cid == CDBC_SIG_NONE) continue;
        if (EMIT_HAS(cid)) {
            cdbc_free(sorted_msgs); ns_free(&used_names); cdbc_free(emitted);
            return NULL; /* duplicate signal */
        }
        EMIT_SET(cid);
    }

    /* Build compiled messages */
    schema = (cdbc_schema_t *)cdbc_calloc(1, sizeof(cdbc_schema_t));
    if (!schema) { cdbc_free(sorted_msgs); ns_free(&used_names); cdbc_free(emitted); return NULL; }
    schema->message_count = message_count;
    schema->messages = message_count > 0
        ? (cdbc_message_t *)cdbc_calloc(message_count, sizeof(cdbc_message_t)) : NULL;
    if (message_count > 0 && !schema->messages) {
        cdbc_free(schema); cdbc_free(sorted_msgs); ns_free(&used_names); cdbc_free(emitted); return NULL;
    }

    for (int mi = 0; mi < message_count; mi++) {
        const cdbc_raw_message_t *raw_msg = &sorted_msgs[mi];
        cdbc_message_t *out_msg = &schema->messages[mi];
        int mux_val_count = 0;

        raw_sigs = NULL;
        static_sigs = NULL;
        var_sigs = NULL;
        mux_vals = NULL;
        static_count = 0;
        var_count = 0;
        static_temp_cap = 0;
        var_temp_cap = 0;

        if (raw_msg->signal_count > 0 && !raw_msg->signals) goto fail;
        out_msg->message_id = raw_msg->id;
        out_msg->name = cdbc_dup_str(raw_msg->name);
        if (!out_msg->name) goto fail;
        out_msg->dlc = raw_msg->dlc;
        out_msg->declared_rate_hz = raw_msg->declared_rate_hz;

        /* Sort raw signals by startBit */
        if (raw_msg->signal_count > 0) {
            raw_sigs = (cdbc_raw_signal_t *)cdbc_malloc(raw_msg->signal_count * sizeof(cdbc_raw_signal_t));
            if (!raw_sigs) goto fail;
            memcpy(raw_sigs, raw_msg->signals, raw_msg->signal_count * sizeof(cdbc_raw_signal_t));
            qsort(raw_sigs, raw_msg->signal_count, sizeof(cdbc_raw_signal_t), raw_sig_cmp);
        }

        /* Categorize: static, multiplexor, multiplexed */
        int static_cap = raw_msg->signal_count;
        static_temp_cap = static_cap > 0 ? static_cap : 1;
        static_sigs = (cdbc_signal_t *)cdbc_calloc(static_cap > 0 ? static_cap : 1, sizeof(cdbc_signal_t));

        cdbc_raw_signal_t *muxor = NULL;

        /* Collect mux values and signals */
        int mux_val_cap = raw_msg->signal_count > 0 ? raw_msg->signal_count : 1;
        mux_vals = (int *)cdbc_calloc(mux_val_cap, sizeof(int));

        if (!static_sigs || !mux_vals) goto fail;

        for (int si = 0; si < raw_msg->signal_count; si++) {
            cdbc_raw_signal_t *rs = &raw_sigs[si];
            if (!valid_raw_signal(rs)) goto fail;
            if (rs->value_table_count > 0 && !rs->value_table) goto fail;
        }

        /* First pass: find muxor and mux values */
        for (int si = 0; si < raw_msg->signal_count; si++) {
            cdbc_raw_signal_t *rs = &raw_sigs[si];
            if (is_composite_sign(rs->name, composites, composite_count)) continue;
            if (rs->mux_type == CDBC_MUX_MULTIPLEXOR) {
                muxor = rs;
            } else if (rs->mux_type == CDBC_MUX_MULTIPLEXED) {
                /* collect unique mux values */
                bool found = false;
                for (int k = 0; k < mux_val_count; k++)
                    if (mux_vals[k] == rs->mux_value) { found = true; break; }
                if (!found) {
                    if (mux_val_count >= mux_val_cap) goto fail;
                    mux_vals[mux_val_count++] = rs->mux_value;
                }
            }
        }

        /* Sort mux values */
        for (int a = 0; a < mux_val_count - 1; a++)
            for (int b = a+1; b < mux_val_count; b++)
                if (mux_vals[a] > mux_vals[b]) {
                    int tmp = mux_vals[a]; mux_vals[a] = mux_vals[b]; mux_vals[b] = tmp;
                }

        /* Second pass: emit signals */
        for (int si = 0; si < raw_msg->signal_count; si++) {
            cdbc_raw_signal_t *rs = &raw_sigs[si];
            if (is_composite_sign(rs->name, composites, composite_count)) continue;
            if (rs->mux_type != CDBC_MUX_NONE) continue;

            /* Resolve composite */
            cdbc_composite_t comp = {0};
            const cdbc_composite_hint_t *hint = find_composite(rs->name, composites, composite_count);
            if (hint) {
                const cdbc_raw_signal_t *sign_sig = find_raw_signal(hint->sign_name,
                    raw_sigs, raw_msg->signal_count);
                if (sign_sig) {
                    comp.present = true;
                    comp.sign_bit.start_bit = (uint16_t)sign_sig->start_bit;
                    comp.sign_bit.bit_length = (uint16_t)sign_sig->bit_length;
                    comp.sign_bit.byte_order = (uint8_t)sign_sig->byte_order;
                    comp.negate_when = hint->negate_when;
                }
            }

            /* Resolve signal_id */
            uint16_t sig_id;
            if (hint) {
                sig_id = hint->signal_id;
            } else {
                sig_id = resolve_signal(rs->name, raw_msg->id, mappings, mapping_count);
                if (sig_id != CDBC_SIG_NONE) {
                    if (EMIT_HAS(sig_id)) {
                        sig_id = CDBC_SIG_NONE; /* duplicate — skip */
                    } else {
                        EMIT_SET(sig_id);
                    }
                }
            }

            cdbc_signal_t *out = &static_sigs[static_count];
            out->seq = next_id++;
            out->signal_id = sig_id;
            out->display_name = resolve_display_name(rs->name, sig_id, raw_msg->id,
                                                      out->seq, &used_names);
            out->original_name = cdbc_dup_str(rs->name);
            out->start_bit = (uint16_t)rs->start_bit;
            out->bit_length = (uint16_t)rs->bit_length;
            out->byte_order = (uint8_t)rs->byte_order;
            out->is_signed = rs->is_signed;
            out->factor = rs->factor;
            out->offset = rs->offset;
            out->unit = cdbc_dup_str(rs->unit);
            out->composite = comp;
            if (!out->display_name || !out->original_name || !out->unit) goto fail;
            if (!copy_value_table(out, rs->value_table, rs->value_table_count)) goto fail;
            static_count++;
        }

        out_msg->signal_count = static_count;
        out_msg->signals = static_count > 0
            ? (cdbc_signal_t *)cdbc_calloc(static_count, sizeof(cdbc_signal_t)) : NULL;
        if (static_count > 0 && !out_msg->signals) goto fail;
        if (static_count > 0)
            memcpy(out_msg->signals, static_sigs, static_count * sizeof(cdbc_signal_t));
        cdbc_free(static_sigs);
        static_sigs = NULL;
        static_count = 0;

        /* Build mux dispatch */
        if (muxor && mux_val_count > 0) {
            out_msg->mux_dispatch = (cdbc_mux_dispatch_t *)cdbc_calloc(1, sizeof(cdbc_mux_dispatch_t));
            if (!out_msg->mux_dispatch) goto fail;
            out_msg->mux_dispatch->selector.start_bit = (uint16_t)muxor->start_bit;
            out_msg->mux_dispatch->selector.bit_length = (uint16_t)muxor->bit_length;
            out_msg->mux_dispatch->selector.byte_order = (uint8_t)muxor->byte_order;
            out_msg->mux_dispatch->variant_count = mux_val_count;
            out_msg->mux_dispatch->variants = (cdbc_mux_variant_t *)cdbc_calloc(mux_val_count,
                                                                            sizeof(cdbc_mux_variant_t));
            if (!out_msg->mux_dispatch->variants) goto fail;

            for (int vi = 0; vi < mux_val_count; vi++) {
                cdbc_mux_variant_t *var = &out_msg->mux_dispatch->variants[vi];
                var->mux_value = (int16_t)mux_vals[vi];

                /* Collect signals for this mux value, sorted by startBit */
                int var_cap = raw_msg->signal_count > 0 ? raw_msg->signal_count : 1;
                var_temp_cap = var_cap;
                var_sigs = (cdbc_signal_t *)cdbc_calloc(var_cap, sizeof(cdbc_signal_t));
                if (!var_sigs) goto fail;
                var_count = 0;

                for (int si = 0; si < raw_msg->signal_count; si++) {
                    cdbc_raw_signal_t *rs = &raw_sigs[si];
                    if (rs->mux_type != CDBC_MUX_MULTIPLEXED) continue;
                    if (rs->mux_value != mux_vals[vi]) continue;
                    if (is_composite_sign(rs->name, composites, composite_count)) continue;

                    cdbc_composite_t comp = {0};
                    const cdbc_composite_hint_t *hint = find_composite(rs->name, composites, composite_count);
                    if (hint) {
                        const cdbc_raw_signal_t *ss = find_raw_signal(hint->sign_name,
                            raw_sigs, raw_msg->signal_count);
                        if (ss) {
                            comp.present = true;
                            comp.sign_bit.start_bit = (uint16_t)ss->start_bit;
                            comp.sign_bit.bit_length = (uint16_t)ss->bit_length;
                            comp.sign_bit.byte_order = (uint8_t)ss->byte_order;
                            comp.negate_when = hint->negate_when;
                        }
                    }

                    uint16_t sig_id_v;
                    if (hint) {
                        sig_id_v = hint->signal_id;
                    } else {
                        sig_id_v = resolve_signal(rs->name, raw_msg->id, mappings, mapping_count);
                        if (sig_id_v != CDBC_SIG_NONE) {
                            if (EMIT_HAS(sig_id_v))
                                sig_id_v = CDBC_SIG_NONE;
                            else
                                EMIT_SET(sig_id_v);
                        }
                    }

                    cdbc_signal_t *out = &var_sigs[var_count];
                    out->seq = next_id++;
                    out->signal_id = sig_id_v;
                    out->display_name = resolve_display_name(rs->name, sig_id_v, raw_msg->id,
                                                              out->seq, &used_names);
                    out->original_name = cdbc_dup_str(rs->name);
                    out->start_bit = (uint16_t)rs->start_bit;
                    out->bit_length = (uint16_t)rs->bit_length;
                    out->byte_order = (uint8_t)rs->byte_order;
                    out->is_signed = rs->is_signed;
                    out->factor = rs->factor;
                    out->offset = rs->offset;
                    out->unit = cdbc_dup_str(rs->unit);
                    out->composite = comp;
                    if (!out->display_name || !out->original_name || !out->unit) goto fail;
                    if (!copy_value_table(out, rs->value_table, rs->value_table_count)) goto fail;
                    var_count++;
                }

                var->signal_count = var_count;
                var->signals = var_count > 0
                    ? (cdbc_signal_t *)cdbc_calloc(var_count, sizeof(cdbc_signal_t)) : NULL;
                if (var_count > 0 && !var->signals) goto fail;
                if (var_count > 0)
                    memcpy(var->signals, var_sigs, var_count * sizeof(cdbc_signal_t));
                cdbc_free(var_sigs);
                var_sigs = NULL;
                var_count = 0;
                var_temp_cap = 0;
            }
        }

        cdbc_free(mux_vals);
        mux_vals = NULL;
        cdbc_free(raw_sigs);
        raw_sigs = NULL;
        static_temp_cap = 0;
    }

    /* Fill metadata */
    schema->schema_id       = cdbc_dup_str(meta->schema_id);
    schema->schema_version  = meta->schema_version;
    schema->source_dbc_name = cdbc_dup_str(meta->source_dbc_name);
    schema->source_dbc_hash = cdbc_dup_str(meta->source_dbc_hash);
    schema->compiled_at     = (double)time(NULL);
    schema->make            = cdbc_dup_str(meta->make);
    schema->model           = cdbc_dup_str(meta->model);
    schema->year_hint       = cdbc_dup_str(meta->year_hint);
    schema->content_hash[0] = '\0'; /* draft — not finalized until written */
    if (!schema->schema_id || !schema->source_dbc_name || !schema->source_dbc_hash ||
        !schema->make || !schema->model || !schema->year_hint) goto fail;

    cdbc_free(sorted_msgs);
    ns_free(&used_names);
    cdbc_free(emitted);

    return schema;

fail:
    cdbc_free(raw_sigs);
    cdbc_free(mux_vals);
    if (static_sigs) free_temp_signals(static_sigs, static_temp_cap);
    if (var_sigs) free_temp_signals(var_sigs, var_temp_cap);
    cdbc_free(sorted_msgs);
    ns_free(&used_names);
    cdbc_free(emitted);
    cdbc_schema_free(schema);
    return NULL;
}
