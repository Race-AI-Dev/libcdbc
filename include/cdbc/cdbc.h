/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* Pure C11. Zero dependencies.
 * Binary format: .cdbc files use a fixed little-endian packed layout.
 *   Stable across supported little-endian targets; cross-endian portability
 *   is not currently guaranteed.
 * Thread safety: cdbc_schema, cdbc_decoder, and cdbc_mapping are read-only after
 *   creation — safe to share across threads. cdbc_init/cdbc_shutdown are NOT thread-safe.
 *
 * All domain knowledge (signal names, per-DBC mappings)
 * lives in external JSON files. The library itself is a pure format handler. */

#ifndef CDBC_H
#define CDBC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ── Custom allocator ─────────────────────────────────────────────── */

typedef struct {
    void* (*malloc)(size_t size);
    void* (*calloc)(size_t count, size_t size);
    void* (*realloc)(void* ptr, size_t size);
    void  (*free)(void* ptr);
} cdbc_allocator_t;

/* Override the allocator used by all libcdbc functions.
 * Pass NULL to restore stdlib defaults.
 * Call before any other cdbc function. NOT thread-safe. */
void cdbc_set_allocator(const cdbc_allocator_t* alloc);

/* ── Signal ID ────────────────────────────────────────────────────── */

/* seq is a compiler-assigned sequence number (uint32_t) stored in .cdbc.
 * signal_id carries the standard signal identity.
 * 0xFFFF is the sentinel for "unmapped". */
#define CDBC_SIG_NONE 0xFFFF

/* ── Bit-level types ───────────────────────────────────────────────── */

typedef struct {
    uint16_t start_bit;
    uint16_t bit_length;
    uint8_t  byte_order;   /* 0 = Motorola (BE), 1 = Intel (LE) */
} cdbc_bitfield_t;

/* ── Value table entry ─────────────────────────────────────────────── */

typedef struct {
    int32_t  raw_value;
    char*    label;        /* owned, null-terminated */
} cdbc_value_entry_t;

/* ── Composite operation ───────────────────────────────────────────── */

typedef struct {
    bool            present;
    cdbc_bitfield_t sign_bit;
    int             negate_when;
} cdbc_composite_t;

/* ── Compiled signal ───────────────────────────────────────────────── */

typedef struct {
    uint32_t          seq;
    uint16_t          signal_id;        /* CDBC_SIG_NONE if unmapped */
    char*             display_name;     /* owned */
    char*             original_name;    /* owned */
    uint16_t          start_bit;
    uint16_t          bit_length;
    uint8_t           byte_order;
    bool              is_signed;
    double            factor;
    double            offset;
    char*             unit;             /* owned */
    cdbc_composite_t  composite;
    cdbc_value_entry_t* value_table;    /* owned array, NULL if none */
    uint16_t          value_table_count;
} cdbc_signal_t;

/* ── Mux dispatch ──────────────────────────────────────────────────── */

typedef struct {
    int16_t          mux_value;
    cdbc_signal_t*   signals;           /* owned array */
    uint16_t         signal_count;
} cdbc_mux_variant_t;

typedef struct {
    cdbc_bitfield_t       selector;
    cdbc_mux_variant_t*   variants;     /* owned array, sorted by mux_value */
    uint16_t              variant_count;
} cdbc_mux_dispatch_t;

/* ── Compiled message ──────────────────────────────────────────────── */

typedef struct {
    uint32_t              message_id;
    char*                 name;               /* owned */
    uint8_t               dlc;
    float                 declared_rate_hz;    /* 0 = unset */
    cdbc_signal_t*        signals;            /* owned array, non-muxed */
    uint16_t              signal_count;
    cdbc_mux_dispatch_t*  mux_dispatch;       /* owned, NULL if none */
} cdbc_message_t;

/* ── Embedded source (optional) ───────────────────────────────────── */

typedef struct {
    char*    dbc_source;      /* owned, NULL if not embedded */
    size_t   dbc_source_len;
    char*    map_json;        /* owned, NULL if not embedded */
    size_t   map_json_len;
} cdbc_embedded_t;

/* ── Schema ────────────────────────────────────────────────────────── */

typedef struct {
    char*              schema_id;        /* owned */
    uint16_t           schema_version;
    char*              source_dbc_name;  /* owned */
    char*              source_dbc_hash;  /* owned, 64-char hex */
    double             compiled_at;      /* seconds since epoch */
    char*              make;             /* owned */
    char*              model;            /* owned */
    char*              year_hint;        /* owned */
    cdbc_message_t*    messages;         /* owned array */
    uint16_t           message_count;
    char               content_hash[65]; /* 64 hex chars + NUL */
    cdbc_embedded_t    embedded;         /* optional, all NULLs if absent */
} cdbc_schema_t;

/* Schema lifecycle */
cdbc_schema_t* cdbc_schema_load(const char* path, bool verify_hash);
cdbc_schema_t* cdbc_schema_load_from_buffer(const uint8_t* data, size_t len, bool verify_hash);
int            cdbc_schema_save(const cdbc_schema_t* schema, const char* path);
void           cdbc_schema_free(cdbc_schema_t* schema);

/* Embedded source — get (NULL if not present) */
const char* cdbc_schema_embedded_dbc_ptr(const cdbc_schema_t* schema, size_t* out_len);
const char* cdbc_schema_embedded_map_ptr(const cdbc_schema_t* schema, size_t* out_len);

/* Embedded source — set (makes internal copies; pass NULL to clear) */
void cdbc_schema_embed(cdbc_schema_t* schema,
                       const char* dbc_text, size_t dbc_len,
                       const char* map_text, size_t map_len);

/* Find a message by CAN ID. Returns NULL if not found. */
const cdbc_message_t* cdbc_schema_find_message_ptr(const cdbc_schema_t* schema, uint32_t can_id);

/* ── Decoder ───────────────────────────────────────────────────────── */

typedef struct {
    uint32_t seq;
    uint16_t signal_id;       /* CDBC_SIG_NONE if unmapped */
    const char* display_name; /* points into schema, do not free */
    int64_t  raw_value;      /* cast to uint64_t for unsigned 64-bit fields */
    double   physical_value;
    const char* label;        /* points into schema value table, NULL if none */
} cdbc_decoded_t;

typedef struct cdbc_decoder cdbc_decoder_t;

cdbc_decoder_t* cdbc_decoder_create(const cdbc_schema_t* schema);
void            cdbc_decoder_free(cdbc_decoder_t* dec);
void            cdbc_decoder_reset(cdbc_decoder_t* dec);

/* Decode a CAN frame. Returns number of signals decoded.
 * Classic CAN only: data_len beyond 8 bytes is truncated; shorter frames
 * are zero-padded. CAN FD (up to 64 bytes) is not supported.
 * out_signals must point to an array of at least max_signals elements. */
int cdbc_decode(cdbc_decoder_t* dec, uint32_t can_id,
                const uint8_t* data, size_t data_len,
                cdbc_decoded_t* out_signals, int max_signals);

/* ── Bit extraction (public for testing / external use) ────────────── */

uint64_t cdbc_extract_intel(const uint8_t* bytes, size_t len,
                            int start_bit, int bit_length);
uint64_t cdbc_extract_motorola(const uint8_t* bytes, size_t len,
                               int start_bit, int bit_length);
uint64_t cdbc_extract(const uint8_t* bytes, size_t len,
                      const cdbc_bitfield_t* field);
int64_t  cdbc_extract_signed(const uint8_t* bytes, size_t len,
                             int start_bit, int bit_length,
                             uint8_t byte_order, bool is_signed);

/* ── DBC Parser ────────────────────────────────────────────────────── */

typedef enum {
    CDBC_MUX_NONE,
    CDBC_MUX_MULTIPLEXOR,
    CDBC_MUX_MULTIPLEXED,
} cdbc_mux_type_t;

typedef struct {
    char*            name;          /* owned */
    int              start_bit;
    int              bit_length;
    int              byte_order;    /* 0 = Motorola, 1 = Intel */
    bool             is_signed;
    double           factor;
    double           offset;
    double           minimum;
    double           maximum;
    char*            unit;          /* owned */
    cdbc_mux_type_t  mux_type;
    int              mux_value;     /* only valid when mux_type == MULTIPLEXED */
    cdbc_value_entry_t* value_descs;  /* owned array, NULL if none */
    uint16_t         value_desc_count;
} cdbc_dbc_signal_t;

typedef struct {
    uint32_t          id;
    char*             name;         /* owned */
    uint8_t           dlc;
    cdbc_dbc_signal_t* signals;     /* owned array */
    uint16_t          signal_count;
} cdbc_dbc_message_t;

typedef struct {
    char*              name;        /* owned */
    cdbc_dbc_message_t* messages;   /* owned array */
    uint16_t           message_count;
} cdbc_dbc_database_t;

cdbc_dbc_database_t* cdbc_dbc_create_from_buffer(const char* text, size_t len, const char* name);
cdbc_dbc_database_t* cdbc_dbc_load(const char* path, const char* name);
void                 cdbc_dbc_free(cdbc_dbc_database_t* db);

/* ── Compiler ──────────────────────────────────────────────────────── */

typedef struct {
    char*    name;
    uint32_t message_id;
    int      start_bit;
    int      bit_length;
    int      byte_order;
    bool     is_signed;
    double   factor;
    double   offset;
    char*    unit;
    cdbc_mux_type_t mux_type;
    int      mux_value;
    cdbc_value_entry_t* value_table;
    uint16_t value_table_count;
} cdbc_raw_signal_t;

typedef struct {
    uint32_t           id;
    char*              name;
    uint8_t            dlc;
    float              declared_rate_hz;
    cdbc_raw_signal_t* signals;
    uint16_t           signal_count;
} cdbc_raw_message_t;

typedef struct {
    char*    original_name;
    uint32_t message_id;     /* 0xFFFFFFFF = global */
    uint16_t signal_id;
} cdbc_signal_mapping_t;

typedef struct {
    char*    magnitude_name;
    char*    sign_name;
    uint16_t signal_id;
    int      negate_when;
} cdbc_composite_hint_t;

typedef struct {
    char*    schema_id;
    uint16_t schema_version;
    char*    source_dbc_name;
    char*    source_dbc_hash;    /* 64-char hex */
    char*    make;
    char*    model;
    char*    year_hint;
} cdbc_metadata_t;

cdbc_schema_t* cdbc_compile(
    const cdbc_raw_message_t* messages, uint16_t message_count,
    const cdbc_signal_mapping_t* mappings, uint16_t mapping_count,
    const cdbc_composite_hint_t* composites, uint16_t composite_count,
    const cdbc_metadata_t* metadata);

/* ── Mapping object (forward declaration) ─────────────────────────── */

typedef struct cdbc_mapping cdbc_mapping_t;

/* ── DBC → Raw adapter ─────────────────────────────────────────────── */

cdbc_raw_message_t* cdbc_raw_messages_create(const cdbc_dbc_database_t* db, uint16_t* out_count);
void                cdbc_raw_messages_free(cdbc_raw_message_t* msgs, uint16_t count);

/* Auto-suggest signal mappings from vendor signal names. */
cdbc_signal_mapping_t* cdbc_mappings_create(const cdbc_mapping_t* map, const cdbc_dbc_database_t* db, uint16_t* out_count);
void                   cdbc_mappings_free(cdbc_signal_mapping_t* mappings, uint16_t count);

/* Auto-detect composite hints. */
cdbc_composite_hint_t* cdbc_composites_create(const cdbc_mapping_t* map, const cdbc_dbc_database_t* db, uint16_t* out_count);
void                   cdbc_composites_free(cdbc_composite_hint_t* hints, uint16_t count);

/* ── Initialization ───────────────────────────────────────────────── */

/* Load signal registry. Call once at startup.
 * Returns 0 on success, -1 on error.
 * Thread safety: NOT thread-safe. Call once before any other cdbc function. */
int  cdbc_init(const char* signals_path);
int  cdbc_init_from_buffer(const char* sig_text, size_t sig_len);
void cdbc_shutdown(void);

/* ── Lookups (require cdbc_init first) ────────────────────────────── */

const char* cdbc_signal_name_ptr(uint16_t id);               /* NULL if unknown */

/* ── Mapping object ───────────────────────────────────────────────── */

/* Per-car signal mapping. Load from .map file or JSON buffer.
 * Requires cdbc_init() first (validates signal names against registry).
 * Caller must free via cdbc_mapping_free(). */

cdbc_mapping_t* cdbc_mapping_load(const char* path);
cdbc_mapping_t* cdbc_mapping_load_from_buffer(const char* text, size_t len);
void            cdbc_mapping_free(cdbc_mapping_t* map);
uint16_t        cdbc_mapping_resolve(const cdbc_mapping_t* map, const char* vendor_name);
cdbc_composite_hint_t* cdbc_mapping_composites_create(const cdbc_mapping_t* map, uint16_t* out_count);

/* ── SHA-256 (exposed for testing) ─────────────────────────────────── */

void cdbc_sha256(const uint8_t* data, size_t len, uint8_t out[32]);

#ifdef __cplusplus
}
#endif

#endif /* CDBC_H */
