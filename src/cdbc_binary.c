/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* .cdbc binary format reader and writer.
 * Hardened: allocation checks, count caps, bitfield validation. */

#include "cdbc/cdbc.h"
#include "cdbc_internal.h"
#include <stdio.h>
#include <ctype.h>

/*
 * Format-policy limits. These are deliberately generous but finite.
 * Documented as policy, not mathematical necessity.
 */
#define CDBC_MAX_MESSAGES         4096
#define CDBC_MAX_SIGNALS          1024  /* per message */
#define CDBC_MAX_MUX_VARIANTS     256
#define CDBC_MAX_VALUE_TABLE      4096  /* per signal */
#define CDBC_MAX_VIN_PREFIXES     256
#define CDBC_MAX_FILE_SIZE        (256 * 1024 * 1024)  /* 256 MB */
#define CDBC_MAX_STRING_LEN       65535 /* uint16 max */

/* ── Write buffer with error tracking ──────────────────────────────── */

typedef struct {
    uint8_t *data;
    size_t   size;
    size_t   cap;
    bool     err;
} wbuf_t;

static void wb_init(wbuf_t *w) {
    w->cap = 4096;
    w->data = (uint8_t *)cdbc_malloc(w->cap);
    w->size = 0;
    w->err = (w->data == NULL);
}

static void wb_ensure(wbuf_t *w, size_t need) {
    if (w->err) return;
    if (w->size + need <= w->cap) return;
    size_t new_cap = w->cap;
    while (w->size + need > new_cap) {
        if (new_cap > SIZE_MAX / 2) { w->err = true; return; }
        new_cap *= 2;
    }
    uint8_t *tmp = (uint8_t *)cdbc_realloc(w->data, new_cap);
    if (!tmp) { w->err = true; return; }
    w->data = tmp;
    w->cap = new_cap;
}

static void wb_u8(wbuf_t *w, uint8_t v) {
    wb_ensure(w, 1); if (w->err) return;
    w->data[w->size++] = v;
}

static void wb_u16(wbuf_t *w, uint16_t v) {
    wb_ensure(w, 2); if (w->err) return;
    memcpy(w->data + w->size, &v, 2); w->size += 2;
}

static void wb_i16(wbuf_t *w, int16_t v) {
    wb_ensure(w, 2); if (w->err) return;
    memcpy(w->data + w->size, &v, 2); w->size += 2;
}

static void wb_u32(wbuf_t *w, uint32_t v) {
    wb_ensure(w, 4); if (w->err) return;
    memcpy(w->data + w->size, &v, 4); w->size += 4;
}

static void wb_i32(wbuf_t *w, int32_t v) {
    wb_ensure(w, 4); if (w->err) return;
    memcpy(w->data + w->size, &v, 4); w->size += 4;
}

static void wb_u64(wbuf_t *w, uint64_t v) {
    wb_ensure(w, 8); if (w->err) return;
    memcpy(w->data + w->size, &v, 8); w->size += 8;
}

static void wb_f32(wbuf_t *w, float v) {
    uint32_t bits; memcpy(&bits, &v, 4); wb_u32(w, bits);
}

static void wb_f64(wbuf_t *w, double v) {
    uint64_t bits; memcpy(&bits, &v, 8); wb_u64(w, bits);
}

static void wb_str(wbuf_t *w, const char *s) {
    size_t slen = s ? strlen(s) : 0;
    if (slen > CDBC_MAX_STRING_LEN) { w->err = true; return; }
    wb_u16(w, (uint16_t)slen);
    if (slen) {
        wb_ensure(w, slen); if (w->err) return;
        memcpy(w->data + w->size, s, slen);
        w->size += slen;
    }
}

static void wb_bytes(wbuf_t *w, const uint8_t *p, size_t n) {
    wb_ensure(w, n); if (w->err) return;
    memcpy(w->data + w->size, p, n); w->size += n;
}

static void wb_zeros(wbuf_t *w, size_t n) {
    wb_ensure(w, n); if (w->err) return;
    memset(w->data + w->size, 0, n); w->size += n;
}

static void wb_put_u32(wbuf_t *w, size_t off, uint32_t v) {
    if (w->err || off + 4 > w->size) return;
    memcpy(w->data + off, &v, 4);
}

static void wb_put_u64(wbuf_t *w, size_t off, uint64_t v) {
    if (w->err || off + 8 > w->size) return;
    memcpy(w->data + off, &v, 8);
}

static void wb_bitfield(wbuf_t *w, const cdbc_bitfield_t *bf) {
    wb_u16(w, bf->start_bit);
    wb_u16(w, bf->bit_length);
    wb_u8(w, bf->byte_order);
}

/* hex string -> bytes. Returns number of bytes written. Validates hex chars. */
static int hex_to_bytes(const char *hex, uint8_t *out, int max) {
    if (!hex) return 0;
    int n = 0;
    while (*hex && *(hex+1) && n < max) {
        char hi = hex[0], lo = hex[1];
        if (!isxdigit((unsigned char)hi) || !isxdigit((unsigned char)lo))
            break;
        char buf[3] = { hi, lo, 0 };
        out[n++] = (uint8_t)strtoul(buf, NULL, 16);
        hex += 2;
    }
    return n;
}

static void bytes_to_hex(const uint8_t *bytes, int n, char *out, int out_size) {
    for (int i = 0; i < n && i * 2 + 2 < out_size; i++)
        snprintf(out + i*2, 3, "%02x", bytes[i]);
    if (n * 2 < out_size) out[n*2] = '\0';
}

/* ── Write signal ──────────────────────────────────────────────────── */

static void write_signal(wbuf_t *w, const cdbc_signal_t *sig) {
    wb_u32(w, sig->seq);
    wb_u16(w, sig->signal_id);
    wb_str(w, sig->display_name);
    wb_str(w, sig->original_name);
    wb_u16(w, sig->start_bit);
    wb_u16(w, sig->bit_length);
    wb_u8(w, sig->byte_order);
    wb_u8(w, sig->is_signed ? 1 : 0);
    wb_f64(w, sig->factor);
    wb_f64(w, sig->offset);
    wb_str(w, sig->unit);

    if (sig->composite.present) {
        wb_u8(w, 1);
        wb_bitfield(w, &sig->composite.sign_bit);
        wb_i16(w, (int16_t)sig->composite.negate_when);
    } else {
        wb_u8(w, 0);
    }

    wb_u16(w, sig->value_table_count);
    for (int i = 0; i < sig->value_table_count; i++) {
        wb_i32(w, sig->value_table[i].raw_value);
        wb_str(w, sig->value_table[i].label);
    }
}

/* ── Write message ─────────────────────────────────────────────────── */

static void write_message(wbuf_t *w, const cdbc_message_t *msg) {
    wb_str(w, msg->name);
    wb_u8(w, msg->dlc);
    wb_f32(w, msg->declared_rate_hz);

    wb_u16(w, msg->signal_count);
    for (int i = 0; i < msg->signal_count; i++)
        write_signal(w, &msg->signals[i]);

    if (msg->mux_dispatch) {
        wb_u8(w, 1);
        wb_bitfield(w, &msg->mux_dispatch->selector);
        wb_u16(w, msg->mux_dispatch->variant_count);
        for (int i = 0; i < msg->mux_dispatch->variant_count; i++) {
            cdbc_mux_variant_t *var = &msg->mux_dispatch->variants[i];
            wb_i16(w, var->mux_value);
            wb_u16(w, var->signal_count);
            for (int j = 0; j < var->signal_count; j++)
                write_signal(w, &var->signals[j]);
        }
    } else {
        wb_u8(w, 0);
    }
}

static int msg_cmp(const void *a, const void *b) {
    uint32_t ia = ((const cdbc_message_t *)a)->message_id;
    uint32_t ib = ((const cdbc_message_t *)b)->message_id;
    return (ia > ib) - (ia < ib);
}

/* ── Schema write ──────────────────────────────────────────────────── */

int cdbc_schema_serialize(const cdbc_schema_t *schema, uint8_t **out_data, size_t *out_len) {
    if (!schema || !out_data || !out_len) return -1;
    *out_data = NULL;
    *out_len = 0;
    wbuf_t w;
    wb_init(&w);
    if (w.err) return -1;

    wb_bytes(&w, (const uint8_t *)"\x43\x44\x42\x43", 4);
    wb_u16(&w, 1);

    size_t hash_off = w.size;
    wb_zeros(&w, 32);

    size_t embedded_off_pos = w.size;
    wb_u64(&w, 0);  /* placeholder: offset to embedded section (0 = none) */

    wb_u16(&w, schema->schema_version);
    wb_str(&w, schema->schema_id);
    wb_str(&w, schema->source_dbc_name);

    /* zero-initialize to prevent stack leak on short/malformed hash */
    uint8_t src_hash[32] = {0};
    if (hex_to_bytes(schema->source_dbc_hash, src_hash, 32) != 32) {
        cdbc_free(w.data); return -1;
    }
    wb_bytes(&w, src_hash, 32);

    size_t compiled_at_off = w.size;
    wb_f64(&w, schema->compiled_at);

    wb_str(&w, schema->make);
    wb_str(&w, schema->model);
    wb_str(&w, schema->year_hint);


    if (w.err) { cdbc_free(w.data); return -1; }

    cdbc_message_t *sorted = NULL;
    uint16_t mc = schema->message_count;
    if (mc > 0) {
        sorted = (cdbc_message_t *)cdbc_malloc(mc * sizeof(cdbc_message_t));
        if (!sorted) { cdbc_free(w.data); return -1; }
        memcpy(sorted, schema->messages, mc * sizeof(cdbc_message_t));
        qsort(sorted, mc, sizeof(cdbc_message_t), msg_cmp);
    }

    wb_u16(&w, mc);
    size_t index_off = w.size;
    for (int i = 0; i < mc; i++) {
        wb_u32(&w, 0);
        wb_u64(&w, 0);
    }

    size_t *data_offsets = mc > 0 ? (size_t *)cdbc_calloc(mc, sizeof(size_t)) : NULL;
    if (mc > 0 && !data_offsets) { cdbc_free(sorted); cdbc_free(w.data); return -1; }
    for (int i = 0; i < mc; i++) {
        data_offsets[i] = w.size;
        write_message(&w, &sorted[i]);
    }

    for (int i = 0; i < mc; i++) {
        size_t entry_off = index_off + i * 12;
        wb_put_u32(&w, entry_off, sorted[i].message_id);
        wb_put_u64(&w, entry_off + 4, (uint64_t)data_offsets[i]);
    }

    cdbc_free(data_offsets);
    cdbc_free(sorted);

    if (w.err) { cdbc_free(w.data); return -1; }

    /* ── Optional embedded source sections ────────────────────────── */
    /* Format: u16(section_count) [u16(type) u32(len) bytes...]
     * Section types: 1 = DBC source, 2 = MAP JSON */

    {
        const cdbc_embedded_t *e = &schema->embedded;
        int nsections = (e->dbc_source ? 1 : 0) + (e->map_json ? 1 : 0);
        if (nsections > 0) {
            wb_put_u64(&w, embedded_off_pos, (uint64_t)w.size);
            wb_u16(&w, (uint16_t)nsections);
            if (e->dbc_source) {
                wb_u16(&w, 1);
                wb_u32(&w, (uint32_t)e->dbc_source_len);
                wb_bytes(&w, (const uint8_t *)e->dbc_source, e->dbc_source_len);
            }
            if (e->map_json) {
                wb_u16(&w, 2);
                wb_u32(&w, (uint32_t)e->map_json_len);
                wb_bytes(&w, (const uint8_t *)e->map_json, e->map_json_len);
            }
        }
    }

    if (w.err) { cdbc_free(w.data); return -1; }

    /* Compute content hash: zero out hash field and compiled_at in-place,
     * hash, then write the digest into the hash field and restore compiled_at. */
    uint8_t saved_compiled_at[8];
    memcpy(saved_compiled_at, w.data + compiled_at_off, 8);
    memset(w.data + hash_off, 0, 32);
    memset(w.data + compiled_at_off, 0, 8);

    uint8_t digest[32];
    cdbc_sha256(w.data, w.size, digest);

    memcpy(w.data + hash_off, digest, 32);
    memcpy(w.data + compiled_at_off, saved_compiled_at, 8);

    *out_data = w.data;
    *out_len = w.size;
    return 0;
}

void cdbc_buffer_free(uint8_t *data) {
    cdbc_free(data);
}

int cdbc_schema_save(const cdbc_schema_t *schema, const char *path) {
    uint8_t *data = NULL;
    size_t len = 0;
    if (cdbc_schema_serialize(schema, &data, &len) != 0) return -1;

    FILE *f = fopen(path, "wb");
    if (!f) { cdbc_free(data); return -1; }
    size_t written = fwrite(data, 1, len, f);
    fclose(f);
    cdbc_free(data);

    return (written == len) ? 0 : -1;
}

/* ── Read cursor ───────────────────────────────────────────────────── */

typedef struct {
    const uint8_t *data;
    size_t size;
    size_t off;
    bool valid;
} rcur_t;

static uint8_t rc_u8(rcur_t *c) {
    if (!c->valid || c->off + 1 > c->size) { c->valid = false; return 0; }
    return c->data[c->off++];
}

static uint16_t rc_u16(rcur_t *c) {
    if (!c->valid || c->off + 2 > c->size) { c->valid = false; return 0; }
    uint16_t v; memcpy(&v, c->data + c->off, 2); c->off += 2; return v;
}

static int16_t rc_i16(rcur_t *c) {
    if (!c->valid || c->off + 2 > c->size) { c->valid = false; return 0; }
    int16_t v; memcpy(&v, c->data + c->off, 2); c->off += 2; return v;
}

static uint32_t rc_u32(rcur_t *c) {
    if (!c->valid || c->off + 4 > c->size) { c->valid = false; return 0; }
    uint32_t v; memcpy(&v, c->data + c->off, 4); c->off += 4; return v;
}

static int32_t rc_i32(rcur_t *c) {
    if (!c->valid || c->off + 4 > c->size) { c->valid = false; return 0; }
    int32_t v; memcpy(&v, c->data + c->off, 4); c->off += 4; return v;
}

static uint64_t rc_u64(rcur_t *c) {
    if (!c->valid || c->off + 8 > c->size) { c->valid = false; return 0; }
    uint64_t v; memcpy(&v, c->data + c->off, 8); c->off += 8; return v;
}

static float rc_f32(rcur_t *c) {
    uint32_t bits = rc_u32(c); float f; memcpy(&f, &bits, 4); return f;
}

static double rc_f64(rcur_t *c) {
    uint64_t bits = rc_u64(c); double d; memcpy(&d, &bits, 8); return d;
}

static char* rc_str(rcur_t *c) {
    uint16_t len = rc_u16(c);
    if (!c->valid) return cdbc_dup_str("");
    if (c->off + len > c->size) { c->valid = false; return cdbc_dup_str(""); }
    char *s = (char *)cdbc_malloc(len + 1);
    if (!s) { c->valid = false; return NULL; }
    memcpy(s, c->data + c->off, len);
    s[len] = '\0';
    c->off += len;
    return s;
}

static bool rc_bytes(rcur_t *c, uint8_t *out, size_t n) {
    if (!c->valid || c->off + n > c->size) { c->valid = false; return false; }
    memcpy(out, c->data + c->off, n);
    c->off += n;
    return true;
}

static cdbc_bitfield_t rc_bitfield(rcur_t *c) {
    cdbc_bitfield_t bf = {0};
    bf.start_bit  = rc_u16(c);
    bf.bit_length = rc_u16(c);
    bf.byte_order = rc_u8(c);
    return bf;
}

/* Validate bitfield: byte_order in {0,1}, 1 <= bit_length <= 64, start_bit sane */
static bool valid_bitfield(const cdbc_bitfield_t *bf) {
    if (bf->byte_order > 1) return false;
    if (bf->bit_length == 0 || bf->bit_length > 64) return false;
    if (bf->start_bit > 63) return false;
    return true;
}

/* ── Read signal ───────────────────────────────────────────────────── */

static bool read_signal(rcur_t *c, cdbc_signal_t *sig) {
    memset(sig, 0, sizeof(*sig));
    sig->seq           = rc_u32(c);
    sig->signal_id     = rc_u16(c);
    sig->display_name  = rc_str(c);
    sig->original_name = rc_str(c);
    sig->start_bit     = rc_u16(c);
    sig->bit_length    = rc_u16(c);
    sig->byte_order    = rc_u8(c);
    sig->is_signed     = rc_u8(c) != 0;
    sig->factor        = rc_f64(c);
    sig->offset        = rc_f64(c);
    sig->unit          = rc_str(c);
    if (!c->valid) return false;

    /* validate signal bitfield */
    cdbc_bitfield_t sig_bf = { sig->start_bit, sig->bit_length, sig->byte_order };
    if (!valid_bitfield(&sig_bf)) { c->valid = false; return false; }

    uint8_t comp_type = rc_u8(c);
    if (!c->valid) return false;
    if (comp_type == 1) {
        sig->composite.present = true;
        sig->composite.sign_bit = rc_bitfield(c);
        sig->composite.negate_when = rc_i16(c);
        if (!c->valid) return false;
        if (!valid_bitfield(&sig->composite.sign_bit)) { c->valid = false; return false; }
    }

    uint16_t vtc = rc_u16(c);
    if (!c->valid) return false;
    if (vtc > CDBC_MAX_VALUE_TABLE) { c->valid = false; return false; }
    sig->value_table_count = vtc;
    if (vtc > 0) {
        sig->value_table = (cdbc_value_entry_t *)cdbc_calloc(vtc, sizeof(cdbc_value_entry_t));
        if (!sig->value_table) { c->valid = false; return false; }
        for (int i = 0; i < vtc; i++) {
            sig->value_table[i].raw_value = rc_i32(c);
            sig->value_table[i].label = rc_str(c);
            if (!c->valid) return false;
        }
    }
    return c->valid;
}

/* ── Read message ──────────────────────────────────────────────────── */

static bool read_message(rcur_t *c, cdbc_message_t *msg) {
    memset(msg, 0, sizeof(*msg));
    msg->name = rc_str(c);
    msg->dlc = rc_u8(c);
    float rate = rc_f32(c);
    msg->declared_rate_hz = rate;
    if (!c->valid) return false;

    uint16_t sc = rc_u16(c);
    if (!c->valid) return false;
    if (sc > CDBC_MAX_SIGNALS) { c->valid = false; return false; }
    msg->signal_count = sc;
    if (sc > 0) {
        msg->signals = (cdbc_signal_t *)cdbc_calloc(sc, sizeof(cdbc_signal_t));
        if (!msg->signals) { c->valid = false; return false; }
        for (int i = 0; i < sc; i++)
            if (!read_signal(c, &msg->signals[i])) return false;
    }

    uint8_t has_mux = rc_u8(c);
    if (!c->valid) return false;
    if (has_mux == 1) {
        msg->mux_dispatch = (cdbc_mux_dispatch_t *)cdbc_calloc(1, sizeof(cdbc_mux_dispatch_t));
        if (!msg->mux_dispatch) { c->valid = false; return false; }
        msg->mux_dispatch->selector = rc_bitfield(c);
        if (!c->valid) return false;
        if (!valid_bitfield(&msg->mux_dispatch->selector)) { c->valid = false; return false; }

        uint16_t vc = rc_u16(c);
        if (!c->valid) return false;
        if (vc > CDBC_MAX_MUX_VARIANTS) { c->valid = false; return false; }
        msg->mux_dispatch->variant_count = vc;
        if (vc > 0) {
            msg->mux_dispatch->variants = (cdbc_mux_variant_t *)cdbc_calloc(vc, sizeof(cdbc_mux_variant_t));
            if (!msg->mux_dispatch->variants) { c->valid = false; return false; }
            for (int i = 0; i < vc; i++) {
                cdbc_mux_variant_t *var = &msg->mux_dispatch->variants[i];
                var->mux_value = rc_i16(c);
                uint16_t vsc = rc_u16(c);
                if (!c->valid) return false;
                if (vsc > CDBC_MAX_SIGNALS) { c->valid = false; return false; }
                var->signal_count = vsc;
                if (vsc > 0) {
                    var->signals = (cdbc_signal_t *)cdbc_calloc(vsc, sizeof(cdbc_signal_t));
                    if (!var->signals) { c->valid = false; return false; }
                    for (int j = 0; j < vsc; j++)
                        if (!read_signal(c, &var->signals[j])) return false;
                }
            }
        }
    }
    return c->valid;
}

/* ── Hash verification ─────────────────────────────────────────────── */

static bool check_hash(const uint8_t *data, size_t size, const uint8_t stored[32]) {
    if (size < 54) return false;  /* minimum: magic(4) + ver(2) + hash(32) + embed_off(8) + ... */

    /* Find compiled_at offset: skip past variable-length header fields.
     * Layout: magic(4) version(2) hash(32) embedded_offset(8)
     *         schema_version(2) schema_id(str) source_dbc_name(str) source_dbc_hash(32)
     *         compiled_at(8) */
    size_t off = 4 + 2 + 32 + 8 + 2;  /* past embedded_offset + schema_version */
    if (off + 2 > size) return false;
    uint16_t id_len; memcpy(&id_len, data + off, 2); off += 2 + id_len;
    if (off + 2 > size) return false;
    uint16_t name_len; memcpy(&name_len, data + off, 2); off += 2 + name_len;
    off += 32;  /* source_dbc_hash */
    if (off + 8 > size) return false;
    size_t compiled_at_off = off;

    /* Zero hash and compiled_at in a temporary copy, compute, compare */
    uint8_t *tmp = (uint8_t *)cdbc_malloc(size);
    if (!tmp) return false;
    memcpy(tmp, data, size);
    memset(tmp + 6, 0, 32);           /* zero hash field */
    memset(tmp + compiled_at_off, 0, 8); /* zero compiled_at */

    uint8_t digest[32];
    cdbc_sha256(tmp, size, digest);
    cdbc_free(tmp);

    return memcmp(digest, stored, 32) == 0;
}

/* ── Schema read from buffer ───────────────────────────────────────── */

cdbc_schema_t* cdbc_schema_load_from_buffer(const uint8_t *data, size_t len, bool verify_hash) {
    if (!data || len < 40) return NULL;
    if (data[0] != 0x43 || data[1] != 0x44 || data[2] != 0x42 || data[3] != 0x43)
        return NULL;

    rcur_t c = { data, len, 4, true };

    uint16_t version = rc_u16(&c);
    if (!c.valid || version != 1) return NULL;

    uint8_t hash_bytes[32];
    if (!rc_bytes(&c, hash_bytes, 32)) return NULL;

    uint64_t embedded_offset = rc_u64(&c);  /* 0 = no embedded data */
    if (!c.valid) return NULL;

    if (verify_hash && !check_hash(data, len, hash_bytes))
        return NULL;

    cdbc_schema_t *s = (cdbc_schema_t *)cdbc_calloc(1, sizeof(cdbc_schema_t));
    if (!s) return NULL;
    bytes_to_hex(hash_bytes, 32, s->content_hash, sizeof(s->content_hash));

    s->schema_version  = rc_u16(&c);
    s->schema_id       = rc_str(&c);
    s->source_dbc_name = rc_str(&c);
    if (!c.valid) goto fail;

    uint8_t src_hash[32];
    if (!rc_bytes(&c, src_hash, 32)) goto fail;
    s->source_dbc_hash = (char *)cdbc_malloc(65);
    if (!s->source_dbc_hash) goto fail;
    bytes_to_hex(src_hash, 32, s->source_dbc_hash, 65);

    s->compiled_at = rc_f64(&c);
    s->make        = rc_str(&c);
    s->model       = rc_str(&c);
    s->year_hint   = rc_str(&c);
    if (!c.valid) goto fail;

    uint16_t mc = rc_u16(&c);
    if (!c.valid || mc > CDBC_MAX_MESSAGES) goto fail;

    typedef struct { uint32_t id; uint64_t off; } idx_t;
    idx_t *idx = mc > 0 ? (idx_t *)cdbc_calloc(mc, sizeof(idx_t)) : NULL;
    if (mc > 0 && !idx) goto fail;
    for (int i = 0; i < mc; i++) {
        idx[i].id  = rc_u32(&c);
        idx[i].off = rc_u64(&c);
        if (!c.valid || idx[i].off >= len) { cdbc_free(idx); goto fail; }
    }

    s->message_count = mc;
    s->messages = mc > 0 ? (cdbc_message_t *)cdbc_calloc(mc, sizeof(cdbc_message_t)) : NULL;
    if (mc > 0 && !s->messages) { cdbc_free(idx); goto fail; }
    for (int i = 0; i < mc; i++) {
        c.off = (size_t)idx[i].off;
        if (!read_message(&c, &s->messages[i])) { cdbc_free(idx); goto fail; }
        s->messages[i].message_id = idx[i].id;
    }
    cdbc_free(idx);

    /* ── Read embedded source sections (if present) ─────────────── */
    if (embedded_offset > 0 && embedded_offset < len) {
        rcur_t ec = { data, len, (size_t)embedded_offset, true };
        uint16_t nsections = rc_u16(&ec);
        for (int i = 0; i < nsections && ec.valid; i++) {
            uint16_t type = rc_u16(&ec);
            uint32_t slen = rc_u32(&ec);
            if (!ec.valid || ec.off + slen > len) break;
            if (type == 1 && !s->embedded.dbc_source) {
                s->embedded.dbc_source = (char *)cdbc_malloc(slen + 1);
                if (s->embedded.dbc_source) {
                    memcpy(s->embedded.dbc_source, data + ec.off, slen);
                    s->embedded.dbc_source[slen] = '\0';
                    s->embedded.dbc_source_len = slen;
                }
            } else if (type == 2 && !s->embedded.map_json) {
                s->embedded.map_json = (char *)cdbc_malloc(slen + 1);
                if (s->embedded.map_json) {
                    memcpy(s->embedded.map_json, data + ec.off, slen);
                    s->embedded.map_json[slen] = '\0';
                    s->embedded.map_json_len = slen;
                }
            }
            ec.off += slen;
        }
    }

    return s;

fail:
    cdbc_schema_free(s);
    return NULL;
}

/* ── Schema read from file (with size cap) ─────────────────────────── */

cdbc_schema_t* cdbc_schema_load(const char *path, bool verify_hash) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || sz > CDBC_MAX_FILE_SIZE) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)cdbc_malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if ((long)rd != sz) { cdbc_free(buf); return NULL; }
    cdbc_schema_t *s = cdbc_schema_load_from_buffer(buf, rd, verify_hash);
    cdbc_free(buf);
    return s;
}

/* ── Schema find message ───────────────────────────────────────────── */

const char* cdbc_schema_embedded_dbc_ptr(const cdbc_schema_t *schema, size_t *out_len) {
    if (!schema || !schema->embedded.dbc_source) return NULL;
    if (out_len) *out_len = schema->embedded.dbc_source_len;
    return schema->embedded.dbc_source;
}

const char* cdbc_schema_embedded_map_ptr(const cdbc_schema_t *schema, size_t *out_len) {
    if (!schema || !schema->embedded.map_json) return NULL;
    if (out_len) *out_len = schema->embedded.map_json_len;
    return schema->embedded.map_json;
}

static void set_embedded_blob(char **dst, size_t *dst_len, const char *text, size_t len) {
    cdbc_free(*dst);
    if (text && len > 0) {
        *dst = (char *)cdbc_malloc(len + 1);
        if (*dst) {
            memcpy(*dst, text, len);
            (*dst)[len] = '\0';
            *dst_len = len;
        } else {
            *dst_len = 0;
        }
    } else {
        *dst = NULL;
        *dst_len = 0;
    }
}

void cdbc_schema_embed(cdbc_schema_t *schema,
                       const char *dbc_text, size_t dbc_len,
                       const char *map_text, size_t map_len) {
    if (!schema) return;
    set_embedded_blob(&schema->embedded.dbc_source, &schema->embedded.dbc_source_len, dbc_text, dbc_len);
    set_embedded_blob(&schema->embedded.map_json, &schema->embedded.map_json_len, map_text, map_len);
}

const cdbc_message_t* cdbc_schema_find_message_ptr(const cdbc_schema_t *schema, uint32_t can_id) {
    if (!schema) return NULL;
    for (int i = 0; i < schema->message_count; i++)
        if (schema->messages[i].message_id == can_id)
            return &schema->messages[i];
    return NULL;
}

/* ── Free helpers ──────────────────────────────────────────────────── */

static void free_message(cdbc_message_t *msg) {
    cdbc_free(msg->name);
    if (msg->signals) {
        for (int i = 0; i < msg->signal_count; i++)
            cdbc_signal_free_fields(&msg->signals[i]);
        cdbc_free(msg->signals);
    }
    if (msg->mux_dispatch) {
        for (int i = 0; i < msg->mux_dispatch->variant_count; i++) {
            cdbc_mux_variant_t *var = &msg->mux_dispatch->variants[i];
            if (var->signals) {
                for (int j = 0; j < var->signal_count; j++)
                    cdbc_signal_free_fields(&var->signals[j]);
                cdbc_free(var->signals);
            }
        }
        cdbc_free(msg->mux_dispatch->variants);
        cdbc_free(msg->mux_dispatch);
    }
}

void cdbc_schema_free(cdbc_schema_t *s) {
    if (!s) return;
    cdbc_free(s->schema_id);
    cdbc_free(s->source_dbc_name);
    cdbc_free(s->source_dbc_hash);
    cdbc_free(s->make);
    cdbc_free(s->model);
    cdbc_free(s->year_hint);
    if (s->messages) {
        for (int i = 0; i < s->message_count; i++)
            free_message(&s->messages[i]);
        cdbc_free(s->messages);
    }
    cdbc_free(s->embedded.dbc_source);
    cdbc_free(s->embedded.map_json);
    cdbc_free(s);
}
