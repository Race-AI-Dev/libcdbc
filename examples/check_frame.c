/* Race-AI, MIT. Compare one recorded classic CAN frame to a known reading. */
#include <cdbc/cdbc.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int parse_number(const char *s, double *out) {
    char *end;
    errno = 0;
    *out = strtod(s, &end);
    return s != end && !*end && errno == 0 && isfinite(*out);
}

static int parse_frame(const char *s, uint8_t bytes[8]) {
    int length = 0;
    while (*s) {
        if (isspace((unsigned char)*s)) { s++; continue; }
        if (length == 8 || !isxdigit((unsigned char)s[0]) || !isxdigit((unsigned char)s[1])) return -1;
        char pair[] = {s[0], s[1], 0};
        bytes[length++] = (uint8_t)strtoul(pair, NULL, 16);
        s += 2;
    }
    return length;
}

static const cdbc_signal_t *by_sequence(const cdbc_message_t *msg, uint32_t seq) {
    for (int i = 0; i < msg->signal_count; i++)
        if (msg->signals[i].seq == seq) return &msg->signals[i];
    if (msg->mux_dispatch) {
        for (int i = 0; i < msg->mux_dispatch->variant_count; i++) {
            const cdbc_mux_variant_t *variant = &msg->mux_dispatch->variants[i];
            for (int j = 0; j < variant->signal_count; j++)
                if (variant->signals[j].seq == seq) return &variant->signals[j];
        }
    }
    return NULL;
}

int main(int argc, char **argv) {
    if (argc != 4 && argc != 8) {
        fprintf(stderr, "Usage: %s SCHEMA CAN_ID_HEX DATA_HEX [SIGNAL EXPECTED UNIT TOLERANCE]\n", argv[0]);
        return 2;
    }
    uint8_t data[8] = {0};
    int dlc = parse_frame(argv[3], data);
    char *end;
    errno = 0;
    unsigned long id = strtoul(argv[2], &end, 16);
    double expected = 0, tolerance = 0;
    if (dlc < 1 || errno || end == argv[2] || *end || id > 0x1fffffff ||
        !isxdigit((unsigned char)argv[2][0])) {
        fprintf(stderr, "Use a hexadecimal CAN ID and one to eight complete data bytes.\n");
        return 2;
    }
    if (argc == 8 && (!parse_number(argv[5], &expected) ||
        !parse_number(argv[7], &tolerance) || tolerance < 0)) {
        fprintf(stderr, "Expected a finite reading and a nonnegative tolerance.\n");
        return 2;
    }
    if (cdbc_init("data/signals.json") != 0) {
        fprintf(stderr, "Run from the directory containing data/signals.json.\n");
        return 2;
    }
    int status = 2;
    cdbc_schema_t *schema = cdbc_schema_load(argv[1], true);
    cdbc_decoder_t *dec = NULL;
    if (!schema) { fprintf(stderr, "Cannot load %s\n", argv[1]); goto done; }
    const cdbc_message_t *msg = cdbc_schema_find_message_ptr(schema, (uint32_t)id);
    if (!msg || msg->dlc != dlc) {
        fprintf(stderr, "No match for ID 0x%lX and length %d in %s.\n", id, dlc, argv[1]);
        goto done;
    }
    if (!strcmp(schema->source_dbc_name, "obd2")) {
        if (id != 0x7e8 || data[1] != 0x41 ||
            data[0] != ((data[2] == 12 || data[2] == 31) ? 4 : 3)) {
            fprintf(stderr, "Expected a Mode 01 reply with a matching length.\n");
            goto done;
        }
    }
    dec = cdbc_decoder_create(schema);
    if (!dec) goto done;
    cdbc_decoded_t out[256];
    int count = cdbc_decode(dec, (uint32_t)id, data, (size_t)dlc, out, 256);
    for (int i = 0; i < count; i++) {
        const cdbc_decoded_t *v = &out[i];
        if (v->signal_id == CDBC_SIG_NONE) continue;
        const char *name = cdbc_signal_name_ptr(v->signal_id);
        if (!name || (argc == 8 && strcmp(argv[4], name))) continue;
        const cdbc_signal_t *field = by_sequence(msg, v->seq);
        if (!field) continue;
        const char *unit = field->unit ? field->unit : "";
        printf("%s [ID %u] = %.10g %s", name, (unsigned)v->signal_id, v->physical_value, unit);
        status = 0;
        if (argc == 8) {
            int matches = !strcmp(unit, argv[6]) && fabs(v->physical_value - expected) <= tolerance;
            printf("  %s (expected %.10g %s +/- %.10g)", matches ? "PASS" : "FAIL", expected, argv[6], tolerance);
            status = matches ? 0 : 1;
        }
        putchar('\n');
        if (argc == 8) break;
    }
    if (status == 2) fprintf(stderr, "No matching mapped signal in this frame.\n");
done:
    cdbc_decoder_free(dec);
    if (schema) cdbc_schema_free(schema);
    cdbc_shutdown();
    return status;
}
