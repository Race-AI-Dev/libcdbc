/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */

#include "cdbc/cdbc.h"
#include "cdbc_internal.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASSERT_EQ(a, b) do { if ((a) != (b)) { \
    fprintf(stderr, "FAIL %s:%d: %s != %s (%lld != %lld)\n", \
            __FILE__, __LINE__, #a, #b, (long long)(a), (long long)(b)); \
    failures++; } else { passes++; } } while(0)

#define ASSERT_STREQ(a, b) do { \
    const char *_a = (a), *_b = (b); \
    if (!_a || !_b || strcmp(_a, _b) != 0) { \
    fprintf(stderr, "FAIL %s:%d: \"%s\" != \"%s\"\n", \
            __FILE__, __LINE__, _a ? _a : "(null)", _b ? _b : "(null)"); \
    failures++; } else { passes++; } } while(0)

#define ASSERT_TRUE(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s is false\n", \
            __FILE__, __LINE__, #x); \
    failures++; } else { passes++; } } while(0)

#define ASSERT_NULL(x) do { if ((x) != NULL) { \
    fprintf(stderr, "FAIL %s:%d: %s is not NULL\n", \
            __FILE__, __LINE__, #x); \
    failures++; } else { passes++; } } while(0)

static int passes = 0;
static int failures = 0;

/* ── SHA-256 ───────────────────────────────────────────────────────── */

static void test_sha256(void) {
    printf("  sha256...\n");
    uint8_t out[32];

    cdbc_sha256((const uint8_t *)"", 0, out);
    ASSERT_EQ(out[0], 0xe3);
    ASSERT_EQ(out[1], 0xb0);
    ASSERT_EQ(out[31], 0x55);

    cdbc_sha256((const uint8_t *)"abc", 3, out);
    ASSERT_EQ(out[0], 0xba);
    ASSERT_EQ(out[1], 0x78);
    ASSERT_EQ(out[31], 0xad);
}

/* ── Bit extraction ────────────────────────────────────────────────── */

static void test_bit_extractor(void) {
    printf("  bit_extractor...\n");

    uint8_t data[] = {0xEF, 0xBE, 0xAD, 0xDE, 0x00, 0x00, 0x00, 0x00};

    ASSERT_EQ(cdbc_extract_intel(data, 8, 0, 16), 0xBEEF);
    ASSERT_EQ(cdbc_extract_intel(data, 8, 8, 8), 0xBE);
    ASSERT_EQ(cdbc_extract_intel(data, 8, 0, 32), 0xDEADBEEF);
    ASSERT_EQ(cdbc_extract_motorola(data, 8, 7, 8), 0xEF);

    uint8_t ff[] = {0xFF, 0, 0, 0, 0, 0, 0, 0};
    ASSERT_EQ(cdbc_extract_signed(ff, 8, 0, 8, 1, true), -1);
    ASSERT_EQ(cdbc_extract_signed(ff, 8, 0, 8, 1, false), 255);

    /* hardened: invalid inputs return 0 */
    ASSERT_EQ(cdbc_extract_intel(data, 8, -1, 8), 0);
    ASSERT_EQ(cdbc_extract_intel(data, 8, 0, 0), 0);
    ASSERT_EQ(cdbc_extract_intel(data, 8, 0, 65), 0);
    ASSERT_EQ(cdbc_extract_intel(data, 8, 64, 1), 0);
}

/* ── Data-driven lookups (require JSON loaded) ─────────────────────── */

static void test_signals(const char *data_dir) {
    printf("  signals...\n");

    char path[1024];
    snprintf(path, sizeof(path), "%s/signals.json", data_dir);
    int loaded = cdbc_load_signals(path);
    ASSERT_TRUE(loaded > 0);

    ASSERT_STREQ(cdbc_signal_name_ptr(1), "RPM");
    ASSERT_STREQ(cdbc_signal_name_ptr(2), "VehicleSpeed");
    ASSERT_STREQ(cdbc_signal_name_ptr(140), "BatterySOC");
    ASSERT_NULL(cdbc_signal_name_ptr(0));
    ASSERT_NULL(cdbc_signal_name_ptr(999));
}

static void test_mapping(const char *data_dir) {
    printf("  mapping...\n");

    char path[1024];
    snprintf(path, sizeof(path), "%s/mappings/bench.map", data_dir);
    cdbc_mapping_t *map = cdbc_mapping_load(path);
    ASSERT_TRUE(map != NULL);

    ASSERT_EQ(cdbc_mapping_resolve(map, "ShaftSpeed"), 1);              /* RPM */
    ASSERT_EQ(cdbc_mapping_resolve(map, "RoadSpeed"), 2);                  /* VehicleSpeed */
    ASSERT_EQ(cdbc_mapping_resolve(map, "WheelAngle"), 20); /* SteeringAngle */
    ASSERT_EQ(cdbc_mapping_resolve(map, "UnknownSignal"), CDBC_SIG_NONE);

    /* Test composites from mapping */
    uint16_t comp_count = 0;
    cdbc_composite_hint_t *comps = cdbc_mapping_composites_create(map, &comp_count);
    ASSERT_TRUE(comp_count > 0);
    ASSERT_TRUE(comps != NULL);
    if (comps) {
        ASSERT_STREQ(comps[0].magnitude_name, "WheelAngle");
        ASSERT_STREQ(comps[0].sign_name, "Left");
        ASSERT_EQ(comps[0].signal_id, 20);      /* SteeringAngle */
        ASSERT_EQ(comps[0].negate_when, 1);
        cdbc_composites_free(comps, comp_count);
    }
    cdbc_mapping_free(map);
}

static void test_buffer_loaders(void) {
    printf("  buffer_loaders...\n");

    const char *signals_json = "[{\"id\":1,\"name\":\"RPM\"},{\"id\":20,\"name\":\"SteeringAngle\"}]";
    const char *mapping_json =
        "{"
        "\"ShaftSpeed\":\"RPM\","
        "\"_composites\":{\"SteeringAngle\":{\"magnitude\":\"Mag\",\"sign\":\"Sign\",\"negate_when\":1}}"
        "}";

    /* Test init from buffer */
    ASSERT_EQ(cdbc_init_from_buffer(signals_json, strlen(signals_json)), 0);
    ASSERT_STREQ(cdbc_signal_name_ptr(1), "RPM");

    /* Test mapping from buffer */
    cdbc_mapping_t *map = cdbc_mapping_load_from_buffer(mapping_json, strlen(mapping_json));
    ASSERT_TRUE(map != NULL);
    ASSERT_EQ(cdbc_mapping_resolve(map, "ShaftSpeed"), 1);
    cdbc_mapping_free(map);
}

/* ── DBC parser ────────────────────────────────────────────────────── */

static void test_dbc_parser(void) {
    printf("  dbc_parser...\n");

    const char *dbc =
        "VERSION \"\"\n"
        "\n"
        "BO_ 320 EngineData: 8 ECU\n"
        " SG_ RPM : 0|16@1+ (0.25,0) [0|16383.75] \"rpm\" Vector__XXX\n"
        " SG_ Throttle : 16|8@1+ (0.392157,0) [0|100] \"%\" Vector__XXX\n"
        "\n"
        "BO_ 544 BrakeData: 4 ABS\n"
        " SG_ BrakePressure : 0|16@1+ (0.1,0) [0|6553.5] \"bar\" Vector__XXX\n";

    cdbc_dbc_database_t *db = cdbc_dbc_create_from_buffer(dbc, strlen(dbc), "test");
    ASSERT_TRUE(db != NULL);
    ASSERT_EQ(db->message_count, 2);

    cdbc_dbc_message_t *eng = NULL;
    for (int i = 0; i < db->message_count; i++)
        if (db->messages[i].id == 320) eng = &db->messages[i];
    ASSERT_TRUE(eng != NULL);
    ASSERT_STREQ(eng->name, "EngineData");
    ASSERT_EQ(eng->dlc, 8);
    ASSERT_EQ(eng->signal_count, 2);

    cdbc_dbc_free(db);
}

static void test_compiler_validation(void) {
    printf("  compiler_validation...\n");

    cdbc_raw_signal_t sig = {0};
    sig.name = "BadSignal";
    sig.message_id = 0x123;
    sig.start_bit = 64;
    sig.bit_length = 8;
    sig.byte_order = 1;
    sig.factor = 1.0;
    sig.unit = "";

    cdbc_raw_message_t msg = {0};
    msg.id = 0x123;
    msg.name = "BadMessage";
    msg.dlc = 8;
    msg.signals = &sig;
    msg.signal_count = 1;

    cdbc_metadata_t meta = {0};
    meta.schema_id = "test.invalid";
    meta.schema_version = 1;
    meta.source_dbc_name = "bad.dbc";
    meta.source_dbc_hash = "0000000000000000000000000000000000000000000000000000000000000000";
    meta.make = "";
    meta.model = "";
    meta.year_hint = "";

    cdbc_schema_t *schema = cdbc_compile(&msg, 1, NULL, 0, NULL, 0, &meta);
    ASSERT_NULL(schema);
}

/* ── Golden fixture test ───────────────────────────────────────────── */

static void test_full_width_values(void) {
    cdbc_value_entry_t entry = { .raw_value = -1, .label = "negative" };
    cdbc_signal_t fields[] = {
        { .bit_length = 64, .byte_order = 1, .factor = 1, .value_table = &entry, .value_table_count = 1 },
        { .bit_length = 64, .byte_order = 1, .factor = 1, .is_signed = true, .value_table = &entry, .value_table_count = 1 }
    };
    cdbc_message_t msg = { .message_id = 1, .dlc = 8, .signals = fields, .signal_count = 2 };
    cdbc_schema_t schema = { .messages = &msg, .message_count = 1 };
    cdbc_decoder_t *dec = cdbc_decoder_create(&schema);
    ASSERT_TRUE(dec != NULL);
    if (!dec) return;
    uint8_t bytes[8];
    memset(bytes, 0xff, sizeof(bytes));
    cdbc_decoded_t out[2] = {0};
    int n = cdbc_decode(dec, 1, bytes, sizeof(bytes), out, 2);
    ASSERT_EQ(n, 2);
    ASSERT_TRUE((uint64_t)out[0].raw_value == UINT64_MAX);
    ASSERT_TRUE(out[0].physical_value == (double)UINT64_MAX);
    ASSERT_NULL(out[0].label);
    ASSERT_EQ(out[1].raw_value, -1);
    ASSERT_TRUE(out[1].physical_value == -1.0);
    ASSERT_STREQ(out[1].label, "negative");
    cdbc_decoder_free(dec);
}

static void test_known_frames(const char *dir) {
    static const struct {
        const char *name;
        uint32_t id;
        uint8_t data[8];
        uint16_t signal_id;
        double expected;
    } cases[] = {
        { "bench", 0x321, {0xe0, 0x2e, 0x58, 0x1b, 123, 0, 1}, 1, 3000 },
        { "bench", 0x321, {0xe0, 0x2e, 0x58, 0x1b, 123, 0, 1}, 2, 70 },
        { "bench", 0x321, {0, 0, 0, 0, 100, 0, 1}, 20, -10 },
        { "bench", 0x321, {0, 0, 0, 0, 100, 0, 0}, 20, 10 },
        { "obd2", 0x7e8, {4, 0x41, 12, 0x2e, 0xe0}, 1, 3000 },
        { "obd2", 0x7e8, {3, 0x41, 13, 70}, 2, 70 },
        { "obd2", 0x7e8, {3, 0x41, 5, 120}, 50, 80 },
        { "obd2", 0x7e8, {3, 0x41, 11, 98}, 110, 98 },
        { "obd2", 0x7e8, {3, 0x41, 17, 255}, 3, 100 },
        { "obd2", 0x7e8, {4, 0x41, 31, 1, 44}, 152, 300 }
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        char path[1024];
        snprintf(path, sizeof(path), "%s/%s.cdbc", dir, cases[i].name);
        cdbc_schema_t *schema = cdbc_schema_load(path, true);
        ASSERT_TRUE(schema != NULL);
        if (!schema) continue;
        cdbc_decoder_t *dec = cdbc_decoder_create(schema);
        ASSERT_TRUE(dec != NULL);
        cdbc_decoded_t out[64];
        int n = cdbc_decode(dec, cases[i].id, cases[i].data, 8, out, 64);
        int matches = 0;
        for (int j = 0; j < n; j++) {
            if (out[j].signal_id == cases[i].signal_id && fabs(out[j].physical_value - cases[i].expected) < 1e-6)
                matches++;
        }
        if (matches != 1)
            fprintf(stderr, "%s 0x%x signal %u expected %g\n", path, cases[i].id, cases[i].signal_id, cases[i].expected);
        ASSERT_EQ(matches, 1);
        cdbc_decoder_free(dec);
        cdbc_schema_free(schema);
    }
}

static void test_golden_fixture(const char *path) {
    cdbc_schema_t *s = cdbc_schema_load(path, true);
    if (!s) {
        fprintf(stderr, "FAIL: cannot read %s\n", path);
        failures++;
        return;
    }
    passes++;

    ASSERT_TRUE(s->content_hash[0] != '\0');
    ASSERT_TRUE(s->schema_id != NULL);
    ASSERT_TRUE(s->message_count > 0);
    ASSERT_TRUE(s->messages != NULL);

    cdbc_decoder_t *dec = cdbc_decoder_create(s);
    ASSERT_TRUE(dec != NULL);

    uint8_t frame[8] = {0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70};
    cdbc_decoded_t results[256];
    int n = cdbc_decode(dec, s->messages[0].message_id, frame, 8, results, 256);
    ASSERT_TRUE(n >= 0);

    cdbc_decoder_free(dec);
    cdbc_schema_free(s);
}

/* ── Embed / strip / re-embed roundtrip ───────────────────────────── */

static void test_embed_roundtrip(const char *data_dir) {
    printf("  embed_roundtrip...\n");

    char sig_path[1024], map_path[1024], dbc_path[1024];
    snprintf(sig_path, sizeof(sig_path), "%s/signals.json", data_dir);
    snprintf(map_path, sizeof(map_path), "%s/mappings/bench.map", data_dir);
    snprintf(dbc_path, sizeof(dbc_path), "%s/dbc/bench.dbc", data_dir);

    /* Re-init with full signal registry */
    cdbc_init(sig_path);

    /* Read original DBC + map text */
    FILE *f = fopen(dbc_path, "rb");
    if (!f) { fprintf(stderr, "FAIL: cannot open %s\n", dbc_path); failures++; return; }
    fseek(f, 0, SEEK_END); long dbc_sz = ftell(f); fseek(f, 0, SEEK_SET);
    char *dbc_text = (char *)malloc(dbc_sz + 1);
    fread(dbc_text, 1, dbc_sz, f); dbc_text[dbc_sz] = '\0'; fclose(f);

    f = fopen(map_path, "rb");
    fseek(f, 0, SEEK_END); long map_sz = ftell(f); fseek(f, 0, SEEK_SET);
    char *map_text = (char *)malloc(map_sz + 1);
    fread(map_text, 1, map_sz, f); map_text[map_sz] = '\0'; fclose(f);

    /* Step 1: Compile with embedded source */
    cdbc_mapping_t *mapping = cdbc_mapping_load(map_path);
    ASSERT_TRUE(mapping != NULL);

    cdbc_dbc_database_t *db = cdbc_dbc_create_from_buffer(dbc_text, dbc_sz, "bench");
    ASSERT_TRUE(db != NULL);
    uint16_t raw_count = 0, map_count = 0, comp_count = 0;
    cdbc_raw_message_t *raw = cdbc_raw_messages_create(db, &raw_count);
    cdbc_signal_mapping_t *maps = cdbc_mappings_create(mapping, db, &map_count);
    cdbc_composite_hint_t *comps = cdbc_composites_create(mapping, db, &comp_count);

    uint8_t dbc_hash[32]; cdbc_sha256((const uint8_t *)dbc_text, dbc_sz, dbc_hash);
    char hash_hex[65];
    for (int i = 0; i < 32; i++) snprintf(hash_hex + i*2, 3, "%02x", dbc_hash[i]);

    cdbc_metadata_t meta = {0};
    meta.schema_id = "test.roundtrip";
    meta.schema_version = 1;
    meta.source_dbc_name = "bench";
    meta.source_dbc_hash = hash_hex;
    meta.make = ""; meta.model = ""; meta.year_hint = "";

    cdbc_schema_t *fat = cdbc_compile(raw, raw_count, maps, map_count, comps, comp_count, &meta);
    ASSERT_TRUE(fat != NULL);
    cdbc_schema_embed(fat, dbc_text, dbc_sz, map_text, map_sz);

    /* Write fat schema to buffer */
    uint8_t *fat_buf = NULL; size_t fat_len = 0;
    ASSERT_EQ(cdbc_schema_serialize(fat, &fat_buf, &fat_len), 0);
    ASSERT_TRUE(fat_buf != NULL);
    ASSERT_TRUE(fat_len > 0);

    /* Step 2: Read it back, verify embedded data */
    cdbc_schema_t *loaded = cdbc_schema_load_from_buffer(fat_buf, fat_len, true);
    ASSERT_TRUE(loaded != NULL);

    size_t ext_dbc_len = 0, ext_map_len = 0;
    const char *ext_dbc = cdbc_schema_embedded_dbc_ptr(loaded, &ext_dbc_len);
    const char *ext_map = cdbc_schema_embedded_map_ptr(loaded, &ext_map_len);
    ASSERT_TRUE(ext_dbc != NULL);
    ASSERT_TRUE(ext_map != NULL);
    ASSERT_EQ(ext_dbc_len, (size_t)dbc_sz);
    ASSERT_EQ(ext_map_len, (size_t)map_sz);
    ASSERT_TRUE(memcmp(ext_dbc, dbc_text, dbc_sz) == 0);
    ASSERT_TRUE(memcmp(ext_map, map_text, map_sz) == 0);

    /* Step 3: Strip — clear embedded, write again */
    cdbc_schema_embed(loaded, NULL, 0, NULL, 0);

    uint8_t *slim_buf = NULL; size_t slim_len = 0;
    ASSERT_EQ(cdbc_schema_serialize(loaded, &slim_buf, &slim_len), 0);
    ASSERT_TRUE(slim_len < fat_len);  /* stripped should be smaller */

    /* Step 4: Re-read stripped, verify no embedded data */
    cdbc_schema_t *stripped = cdbc_schema_load_from_buffer(slim_buf, slim_len, true);
    ASSERT_TRUE(stripped != NULL);
    ASSERT_NULL(cdbc_schema_embedded_dbc_ptr(stripped, NULL));
    ASSERT_NULL(cdbc_schema_embedded_map_ptr(stripped, NULL));

    /* Step 5: Re-embed the original source into the stripped schema */
    cdbc_schema_embed(stripped, dbc_text, dbc_sz, map_text, map_sz);

    uint8_t *refat_buf = NULL; size_t refat_len = 0;
    ASSERT_EQ(cdbc_schema_serialize(stripped, &refat_buf, &refat_len), 0);

    /* Step 6: Verify the re-embedded schema is valid and same size */
    ASSERT_EQ(refat_len, fat_len);
    cdbc_schema_t *final = cdbc_schema_load_from_buffer(refat_buf, refat_len, true);
    ASSERT_TRUE(final != NULL);
    ASSERT_EQ(final->message_count, fat->message_count);

    /* Verify embedded data survived the roundtrip */
    const char *final_dbc = cdbc_schema_embedded_dbc_ptr(final, NULL);
    const char *final_map = cdbc_schema_embedded_map_ptr(final, NULL);
    ASSERT_TRUE(final_dbc != NULL);
    ASSERT_TRUE(final_map != NULL);
    ASSERT_TRUE(memcmp(final_dbc, dbc_text, dbc_sz) == 0);
    ASSERT_TRUE(memcmp(final_map, map_text, map_sz) == 0);

    /* Cleanup */
    cdbc_schema_free(final);
    cdbc_buffer_free(refat_buf);
    cdbc_schema_free(stripped);
    cdbc_buffer_free(slim_buf);
    cdbc_schema_free(loaded);
    cdbc_buffer_free(fat_buf);
    cdbc_schema_free(fat);
    cdbc_raw_messages_free(raw, raw_count);
    cdbc_mappings_free(maps, map_count);
    cdbc_composites_free(comps, comp_count);
    cdbc_dbc_free(db);
    cdbc_mapping_free(mapping);
    free(dbc_text);
    free(map_text);
}

/* ── Main ──────────────────────────────────────────────────────────── */

int main(int argc, char **argv) {
    printf("libcdbc test suite\n");

    /* data dir is second arg (or default to ../data relative to binary) */
    const char *data_dir = (argc >= 3) ? argv[2] : "data";

    printf("Unit tests:\n");
    test_sha256();
    test_bit_extractor();
    test_full_width_values();
    test_signals(data_dir);
    test_mapping(data_dir);
    test_buffer_loaders();
    test_dbc_parser();
    test_compiler_validation();
    test_embed_roundtrip(data_dir);

    /* Golden fixture tests: pass fixture dir as first arg */
    if (argc >= 2) {
        printf("Golden fixture tests (%s):\n", argv[1]);
        test_known_frames(argv[1]);
        const char *fixtures[] = { "bench.cdbc", "obd2.cdbc", NULL };

        for (int i = 0; fixtures[i]; i++) {
            char path[1024];
            snprintf(path, sizeof(path), "%s/%s", argv[1], fixtures[i]);
            printf("  %s...\n", fixtures[i]);
            test_golden_fixture(path);
        }
    }

    printf("\n%d passed, %d failed\n", passes, failures);
    return failures > 0 ? 1 : 0;
}
