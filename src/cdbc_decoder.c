/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */

#include "cdbc/cdbc.h"
#include "cdbc_internal.h"

/* Simple hash table for O(1) message lookup by CAN ID */
#define MSG_HASH_SIZE 256
#define MSG_HASH(id) ((id) & (MSG_HASH_SIZE - 1))

typedef struct msg_bucket {
    uint32_t id;
    const cdbc_message_t *msg;
    struct msg_bucket *next;
} msg_bucket_t;

struct cdbc_decoder {
    const cdbc_schema_t *schema;
    msg_bucket_t *hash[MSG_HASH_SIZE];
    msg_bucket_t *pool;  /* owned allocation for all buckets */
};

cdbc_decoder_t* cdbc_decoder_create(const cdbc_schema_t *schema) {
    if (!schema) return NULL;
    cdbc_decoder_t *d = (cdbc_decoder_t *)cdbc_calloc(1, sizeof(cdbc_decoder_t));
    if (!d) return NULL;
    d->schema = schema;

    /* Build hash table for O(1) message lookup */
    if (schema->message_count > 0) {
        d->pool = (msg_bucket_t *)cdbc_calloc(schema->message_count, sizeof(msg_bucket_t));
        if (!d->pool) { cdbc_free(d); return NULL; }
        for (int i = 0; i < schema->message_count; i++) {
            msg_bucket_t *b = &d->pool[i];
            b->id = schema->messages[i].message_id;
            b->msg = &schema->messages[i];
            int slot = MSG_HASH(b->id);
            b->next = d->hash[slot];
            d->hash[slot] = b;
        }
    }

    return d;
}

void cdbc_decoder_free(cdbc_decoder_t *d) {
    if (!d) return;
    cdbc_free(d->pool);
    cdbc_free(d);
}

void cdbc_decoder_reset(cdbc_decoder_t *d) {
    (void)d;
}

static const cdbc_message_t* decoder_find_message(const cdbc_decoder_t *dec, uint32_t can_id) {
    msg_bucket_t *b = dec->hash[MSG_HASH(can_id)];
    while (b) {
        if (b->id == can_id) return b->msg;
        b = b->next;
    }
    return NULL;
}

static int decode_signal(const cdbc_signal_t *sig, const uint8_t *bytes,
                         cdbc_decoded_t *out) {
    int64_t raw = cdbc_extract_signed(bytes, 8,
                                      sig->start_bit, sig->bit_length,
                                      sig->byte_order, sig->is_signed);

    /* composite op in raw domain */
    if (sig->composite.present) {
        cdbc_bitfield_t bf = sig->composite.sign_bit;
        int sign_raw = (int)cdbc_extract(bytes, 8, &bf);
        if (sign_raw == sig->composite.negate_when)
            raw = -raw;
    }

    /* The public signed slot holds the bit pattern for unsigned 64-bit fields.
     * Convert through uint64_t before scaling. Composite raw values can be negative. */
    const bool unsigned64 = sig->bit_length == 64 && !sig->is_signed && !sig->composite.present;
    const double numeric = unsigned64 ? (double)(uint64_t)raw : (double)raw;

    const char *label = NULL;
    for (int i = 0; i < sig->value_table_count; i++) {
        if (!(unsigned64 && raw < 0) && sig->value_table[i].raw_value == raw) {
            label = sig->value_table[i].label;
            break;
        }
    }

    out->seq           = sig->seq;
    out->signal_id     = sig->signal_id;
    out->display_name  = sig->display_name;
    out->raw_value     = raw;
    out->physical_value = sig->offset + sig->factor * numeric;
    out->label         = label;
    return 1;
}

int cdbc_decode(cdbc_decoder_t *dec, uint32_t can_id,
                const uint8_t *data, size_t data_len,
                cdbc_decoded_t *out, int max_signals) {
    if (!dec || !out || max_signals <= 0) return 0;
    if (data_len > 0 && !data) return 0;
    const cdbc_message_t *msg = decoder_find_message(dec, can_id);
    if (!msg) return 0;

    /* pad to 8 bytes */
    uint8_t padded[8] = {0};
    size_t copy = data_len < 8 ? data_len : 8;
    if (copy > 0) memcpy(padded, data, copy);

    int n = 0;

    /* non-muxed signals */
    for (int i = 0; i < msg->signal_count && n < max_signals; i++)
        n += decode_signal(&msg->signals[i], padded, &out[n]);

    /* muxed signals */
    if (msg->mux_dispatch && n < max_signals) {
        uint64_t mux_raw = cdbc_extract(padded, 8, &msg->mux_dispatch->selector);
        int16_t mux_val = (int16_t)mux_raw;

        for (int i = 0; i < msg->mux_dispatch->variant_count; i++) {
            cdbc_mux_variant_t *var = &msg->mux_dispatch->variants[i];
            if (var->mux_value == mux_val) {
                for (int j = 0; j < var->signal_count && n < max_signals; j++)
                    n += decode_signal(&var->signals[j], padded, &out[n]);
                break;
            }
        }
    }

    return n;
}
