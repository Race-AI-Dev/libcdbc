/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* DBC -> Raw adapter: converts parsed DBC to compiler input.
 * Also provides auto-suggest mappings and composite detection. */

#include "cdbc/cdbc.h"
#include "cdbc_internal.h"

#define CDBC_SIGNAL_BITMAP_BYTES (65536 / 8)

/* ── Sort helpers ──────────────────────────────────────────────────── */

static int msg_id_cmp(const void *a, const void *b) {
    uint32_t ia = ((const cdbc_dbc_message_t *)a)->id;
    uint32_t ib = ((const cdbc_dbc_message_t *)b)->id;
    return (ia > ib) - (ia < ib);
}

static int sig_startbit_cmp(const void *a, const void *b) {
    int sa = ((const cdbc_dbc_signal_t *)a)->start_bit;
    int sb = ((const cdbc_dbc_signal_t *)b)->start_bit;
    return (sa > sb) - (sa < sb);
}

static void signal_set(uint8_t *bitmap, uint16_t id) {
    bitmap[id / 8] |= (uint8_t)(1u << (id % 8));
}

static bool signal_has(const uint8_t *bitmap, uint16_t id) {
    return (bitmap[id / 8] & (uint8_t)(1u << (id % 8))) != 0;
}

/* ── DBC to Raw ────────────────────────────────────────────────────── */

cdbc_raw_message_t* cdbc_raw_messages_create(const cdbc_dbc_database_t *db, uint16_t *out_count) {
    if (!out_count) return NULL;
    if (!db || db->message_count == 0) { *out_count = 0; return NULL; }

    uint16_t mc = db->message_count;
    cdbc_raw_message_t *out = (cdbc_raw_message_t *)cdbc_calloc(mc, sizeof(cdbc_raw_message_t));
    if (!out) { *out_count = 0; return NULL; }

    for (int i = 0; i < mc; i++) {
        const cdbc_dbc_message_t *src = &db->messages[i];
        cdbc_raw_message_t *dst = &out[i];
        dst->id = src->id;
        dst->name = cdbc_dup_str(src->name);
        if (!dst->name) goto fail;
        dst->dlc = src->dlc;
        dst->declared_rate_hz = 0;
        dst->signal_count = src->signal_count;
        dst->signals = src->signal_count > 0
            ? (cdbc_raw_signal_t *)cdbc_calloc(src->signal_count, sizeof(cdbc_raw_signal_t))
            : NULL;
        if (src->signal_count > 0 && !dst->signals) goto fail;

        for (int j = 0; j < src->signal_count; j++) {
            const cdbc_dbc_signal_t *ss = &src->signals[j];
            cdbc_raw_signal_t *ds = &dst->signals[j];
            ds->name = cdbc_dup_str(ss->name);
            ds->message_id = src->id;
            ds->start_bit = ss->start_bit;
            ds->bit_length = ss->bit_length;
            ds->byte_order = ss->byte_order;
            ds->is_signed = ss->is_signed;
            ds->factor = ss->factor;
            ds->offset = ss->offset;
            ds->unit = cdbc_dup_str(ss->unit);
            ds->mux_type = ss->mux_type;
            ds->mux_value = ss->mux_value;
            if (!ds->name || !ds->unit) goto fail;
            if (ss->value_desc_count > 0 && ss->value_descs) {
                ds->value_table_count = ss->value_desc_count;
                ds->value_table = (cdbc_value_entry_t *)cdbc_calloc(ss->value_desc_count,
                                                                sizeof(cdbc_value_entry_t));
                if (!ds->value_table) goto fail;
                for (int k = 0; k < ss->value_desc_count; k++) {
                    ds->value_table[k].raw_value = ss->value_descs[k].raw_value;
                    ds->value_table[k].label = cdbc_dup_str(ss->value_descs[k].label);
                    if (!ds->value_table[k].label) goto fail;
                }
            }
        }
    }

    *out_count = mc;
    return out;

fail:
    cdbc_raw_messages_free(out, mc);
    *out_count = 0;
    return NULL;
}

void cdbc_raw_messages_free(cdbc_raw_message_t *msgs, uint16_t count) {
    if (!msgs) return;
    for (int i = 0; i < count; i++) {
        cdbc_free(msgs[i].name);
        for (int j = 0; j < msgs[i].signal_count; j++) {
            cdbc_free(msgs[i].signals[j].name);
            cdbc_free(msgs[i].signals[j].unit);
            if (msgs[i].signals[j].value_table) {
                for (int k = 0; k < msgs[i].signals[j].value_table_count; k++)
                    cdbc_free(msgs[i].signals[j].value_table[k].label);
                cdbc_free(msgs[i].signals[j].value_table);
            }
        }
        cdbc_free(msgs[i].signals);
    }
    cdbc_free(msgs);
}

/* ── Auto-suggest mappings ─────────────────────────────────────────── */

cdbc_signal_mapping_t* cdbc_mappings_create(const cdbc_mapping_t *map, const cdbc_dbc_database_t *db, uint16_t *out_count) {
    if (!out_count) return NULL;
    *out_count = 0;
    if (!db || db->message_count == 0) return NULL;

    /* Sort messages by ID, signals by startBit (deterministic order) */
    cdbc_dbc_message_t *sorted = (cdbc_dbc_message_t *)cdbc_malloc(
        db->message_count * sizeof(cdbc_dbc_message_t));
    if (!sorted) return NULL;
    memcpy(sorted, db->messages, db->message_count * sizeof(cdbc_dbc_message_t));
    qsort(sorted, db->message_count, sizeof(cdbc_dbc_message_t), msg_id_cmp);

    int cap = 128;
    cdbc_signal_mapping_t *maps = (cdbc_signal_mapping_t *)cdbc_calloc(cap, sizeof(cdbc_signal_mapping_t));
    if (!maps) { cdbc_free(sorted); return NULL; }
    int n = 0;

    /* Track claimed signals */
    uint8_t *claimed = (uint8_t *)cdbc_calloc(CDBC_SIGNAL_BITMAP_BYTES, 1);
    if (!claimed) { cdbc_free(sorted); cdbc_free(maps); return NULL; }

    for (int i = 0; i < db->message_count; i++) {
        cdbc_dbc_message_t *msg = &sorted[i];

        /* sort signals by startBit */
        cdbc_dbc_signal_t *sigs = NULL;
        if (msg->signal_count > 0) {
            sigs = (cdbc_dbc_signal_t *)cdbc_malloc(msg->signal_count * sizeof(cdbc_dbc_signal_t));
            if (!sigs) goto fail_mappings;
            memcpy(sigs, msg->signals, msg->signal_count * sizeof(cdbc_dbc_signal_t));
            qsort(sigs, msg->signal_count, sizeof(cdbc_dbc_signal_t), sig_startbit_cmp);
        }

        for (int j = 0; j < msg->signal_count; j++) {
            uint16_t can = cdbc_mapping_resolve(map, sigs[j].name);
            if (can == CDBC_SIG_NONE) continue;

            /* first to claim wins */
            if (signal_has(claimed, can)) continue;
            signal_set(claimed, can);

            if (n >= cap) {
                cap *= 2;
                cdbc_signal_mapping_t *tmp_maps = (cdbc_signal_mapping_t *)cdbc_realloc(maps, cap * sizeof(cdbc_signal_mapping_t));
                if (!tmp_maps) { cdbc_free(sigs); goto fail_mappings; }
                maps = tmp_maps;
            }
            maps[n].original_name = cdbc_dup_str(sigs[j].name);
            if (!maps[n].original_name) { cdbc_free(sigs); goto fail_mappings; }
            maps[n].message_id = msg->id;
            maps[n].signal_id = (uint16_t)can;
            n++;
        }
        cdbc_free(sigs);
    }
    cdbc_free(sorted);
    cdbc_free(claimed);

    *out_count = n;
    return maps;

fail_mappings:
    cdbc_free(sorted);
    cdbc_free(claimed);
    cdbc_mappings_free(maps, (uint16_t)n);
    *out_count = 0;
    return NULL;
}

void cdbc_mappings_free(cdbc_signal_mapping_t *maps, uint16_t count) {
    if (!maps) return;
    for (int i = 0; i < count; i++)
        cdbc_free(maps[i].original_name);
    cdbc_free(maps);
}

/* ── Composite detection ───────────────────────────────────────────── */

cdbc_composite_hint_t* cdbc_composites_create(const cdbc_mapping_t *map, const cdbc_dbc_database_t *db, uint16_t *out_count) {
    if (!out_count) return NULL;
    *out_count = 0;

    /* Get composites from the mapping object */
    uint16_t mc_count = 0;
    cdbc_composite_hint_t *mc = cdbc_mapping_composites_create(map, &mc_count);
    if (!mc || mc_count == 0) return NULL;

    if (!db || db->message_count == 0) {
        cdbc_composites_free(mc, mc_count);
        return NULL;
    }

    /* Filter: only include composites where both magnitude and sign
     * signal names actually appear in the DBC database */
    int cap = 16;
    cdbc_composite_hint_t *hints = (cdbc_composite_hint_t *)cdbc_calloc(cap, sizeof(cdbc_composite_hint_t));
    if (!hints) { cdbc_composites_free(mc, mc_count); return NULL; }
    int n = 0;

    uint8_t *seen = (uint8_t *)cdbc_calloc(CDBC_SIGNAL_BITMAP_BYTES, 1);
    if (!seen) { cdbc_free(hints); cdbc_composites_free(mc, mc_count); return NULL; }

    for (int r = 0; r < mc_count; r++) {
        /* Check if both magnitude and sign names exist in the DBC */
        bool has_mag = false, has_sign = false;
        for (int i = 0; i < db->message_count && (!has_mag || !has_sign); i++) {
            for (int j = 0; j < db->messages[i].signal_count; j++) {
                if (strcmp(db->messages[i].signals[j].name, mc[r].magnitude_name) == 0) has_mag = true;
                if (strcmp(db->messages[i].signals[j].name, mc[r].sign_name) == 0) has_sign = true;
            }
        }

        if (has_mag && has_sign && !signal_has(seen, mc[r].signal_id)) {
            signal_set(seen, mc[r].signal_id);

            if (n >= cap) {
                cap *= 2;
                cdbc_composite_hint_t *tmp = (cdbc_composite_hint_t *)cdbc_realloc(hints, cap * sizeof(cdbc_composite_hint_t));
                if (!tmp) goto fail_composites;
                hints = tmp;
            }
            hints[n].magnitude_name = cdbc_dup_str(mc[r].magnitude_name);
            hints[n].sign_name = cdbc_dup_str(mc[r].sign_name);
            if (!hints[n].magnitude_name || !hints[n].sign_name) {
                cdbc_free(hints[n].magnitude_name);
                cdbc_free(hints[n].sign_name);
                goto fail_composites;
            }
            hints[n].signal_id = mc[r].signal_id;
            hints[n].negate_when = mc[r].negate_when;
            n++;
        }
    }

    cdbc_free(seen);
    cdbc_composites_free(mc, mc_count);
    *out_count = n;
    return hints;

fail_composites:
    cdbc_free(seen);
    cdbc_composites_free(mc, mc_count);
    cdbc_composites_free(hints, (uint16_t)n);
    *out_count = 0;
    return NULL;
}

void cdbc_composites_free(cdbc_composite_hint_t *hints, uint16_t count) {
    if (!hints) return;
    for (int i = 0; i < count; i++) {
        cdbc_free(hints[i].magnitude_name);
        cdbc_free(hints[i].sign_name);
    }
    cdbc_free(hints);
}
