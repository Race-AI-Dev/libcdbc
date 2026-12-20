/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */
/* DBC file parser (Vector CANdb++ format). Hand-rolled — no regex dependency. */

#include "cdbc/cdbc.h"
#include "cdbc_internal.h"
#include <stdio.h>
#include <ctype.h>
#include <limits.h>

typedef enum {
    CDBC_PARSE_INVALID = 0,
    CDBC_PARSE_OK = 1,
    CDBC_PARSE_FATAL = -1,
} cdbc_parse_result_t;

/* ── Tokenizer helpers ─────────────────────────────────────────────── */

static const char* skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    return p;
}

static const char* read_token(const char *p, char *out, int max) {
    p = skip_ws(p);
    int n = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\n' && n < max - 1)
        out[n++] = *p++;
    out[n] = '\0';
    return p;
}

static const char* read_int(const char *p, int *out) {
    p = skip_ws(p);
    char *end;
    long v = strtol(p, &end, 10);
    if (end == p) { *out = 0; return p; }
    if (v > INT_MAX) v = INT_MAX;
    if (v < INT_MIN) v = INT_MIN;
    *out = (int)v;
    return end;
}

static const char* read_uint32(const char *p, uint32_t *out) {
    p = skip_ws(p);
    char buf[32]; int n = 0;
    while (isdigit((unsigned char)*p) && n < 31) buf[n++] = *p++;
    buf[n] = '\0';
    *out = (uint32_t)strtoul(buf, NULL, 10);
    return p;
}

static const char* read_double(const char *p, double *out) {
    p = skip_ws(p);
    char *end;
    *out = strtod(p, &end);
    return end;
}

static const char* read_quoted(const char *p, char *out, int max) {
    p = skip_ws(p);
    if (*p != '"') { out[0] = '\0'; return p; }
    p++; /* skip opening quote */
    int n = 0;
    while (*p && *p != '"' && n < max - 1)
        out[n++] = *p++;
    out[n] = '\0';
    if (*p == '"') p++;
    return p;
}

/* ── Parse SG_ line ────────────────────────────────────────────────── */
/* SG_ <name> [M|m<N>] : <start>|<len>@<bo><sign> (<factor>,<offset>) [<min>|<max>] "<unit>" <receivers> */

static cdbc_parse_result_t parse_signal_line(const char *line, cdbc_dbc_signal_t *sig) {
    memset(sig, 0, sizeof(*sig));
    const char *p = line;

    /* skip "SG_" */
    p = skip_ws(p);
    if (strncmp(p, "SG_", 3) != 0) return CDBC_PARSE_INVALID;
    p += 3;

    /* signal name */
    char name[256];
    p = read_token(p, name, sizeof(name));
    if (name[0] == '\0') return CDBC_PARSE_INVALID;
    sig->name = cdbc_dup_str(name);
    if (!sig->name) return CDBC_PARSE_FATAL;

    /* mux indicator or colon */
    p = skip_ws(p);
    sig->mux_type = CDBC_MUX_NONE;
    if (*p == 'M' && (*(p+1) == ' ' || *(p+1) == '\t')) {
        sig->mux_type = CDBC_MUX_MULTIPLEXOR;
        p++;
    } else if (*p == 'm' && isdigit((unsigned char)*(p+1))) {
        sig->mux_type = CDBC_MUX_MULTIPLEXED;
        p++;
        p = read_int(p, &sig->mux_value);
    }

    /* expect colon */
    p = skip_ws(p);
    if (*p == ':') p++;
    else { cdbc_free(sig->name); return CDBC_PARSE_INVALID; }

    /* start_bit | bit_length */
    p = read_int(p, &sig->start_bit);
    if (*p == '|') p++;
    p = read_int(p, &sig->bit_length);

    /* @<byte_order><sign> */
    if (*p == '@') p++;
    sig->byte_order = (*p == '1') ? 1 : 0;
    p++;
    sig->is_signed = (*p == '-');
    p++;

    /* (factor,offset) */
    p = skip_ws(p);
    if (*p == '(') p++;
    p = read_double(p, &sig->factor);
    if (*p == ',') p++;
    p = read_double(p, &sig->offset);
    if (*p == ')') p++;

    /* [min|max] */
    p = skip_ws(p);
    if (*p == '[') p++;
    p = read_double(p, &sig->minimum);
    if (*p == '|') p++;
    p = read_double(p, &sig->maximum);
    if (*p == ']') p++;

    /* "unit" */
    char unit[128];
    p = read_quoted(p, unit, sizeof(unit));
    sig->unit = cdbc_dup_str(unit);
    if (!sig->unit) { cdbc_free(sig->name); return CDBC_PARSE_FATAL; }

    /* Validate bitfield: reject values that would cause UB in bit extraction */
    if (sig->bit_length < 1 || sig->bit_length > 64) {
        cdbc_free(sig->name); cdbc_free(sig->unit); return CDBC_PARSE_INVALID;
    }
    if (sig->start_bit < 0 || sig->start_bit > 63) {
        cdbc_free(sig->name); cdbc_free(sig->unit); return CDBC_PARSE_INVALID;
    }
    if (sig->byte_order != 0 && sig->byte_order != 1) {
        cdbc_free(sig->name); cdbc_free(sig->unit); return CDBC_PARSE_INVALID;
    }

    return CDBC_PARSE_OK;
}

/* ── Parse BO_ line ────────────────────────────────────────────────── */

static cdbc_parse_result_t parse_message_line(const char *line, cdbc_dbc_message_t *msg) {
    memset(msg, 0, sizeof(*msg));
    const char *p = line;
    p = skip_ws(p);
    if (strncmp(p, "BO_", 3) != 0) return CDBC_PARSE_INVALID;
    p += 3;

    uint32_t raw_id;
    p = read_uint32(p, &raw_id);
    msg->id = raw_id & 0x7FFFFFFF;

    char name[256];
    p = read_token(p, name, sizeof(name));
    /* strip trailing colon */
    int nlen = (int)strlen(name);
    if (nlen > 0 && name[nlen-1] == ':') name[nlen-1] = '\0';
    msg->name = cdbc_dup_str(name);
    if (!msg->name) return CDBC_PARSE_FATAL;

    int dlc;
    p = read_int(p, &dlc);
    if (dlc < 0 || dlc > 64) { cdbc_free(msg->name); msg->name = NULL; return CDBC_PARSE_INVALID; }
    msg->dlc = (uint8_t)dlc;

    return CDBC_PARSE_OK;
}

/* ── Parse VAL_ line ───────────────────────────────────────────────── */

static void free_value_entries(cdbc_value_entry_t *entries, int count) {
    if (!entries) return;
    for (int i = 0; i < count; i++)
        cdbc_free(entries[i].label);
    cdbc_free(entries);
}

static bool parse_val_line(const char *line, cdbc_dbc_database_t *db) {
    const char *p = line + 4; /* skip "VAL_" */
    p = skip_ws(p);

    uint32_t raw_id;
    p = read_uint32(p, &raw_id);
    uint32_t id = raw_id & 0x7FFFFFFF;

    char sig_name[256];
    p = read_token(p, sig_name, sizeof(sig_name));

    /* find message and signal */
    cdbc_dbc_message_t *msg = NULL;
    for (int i = 0; i < db->message_count; i++)
        if (db->messages[i].id == id) { msg = &db->messages[i]; break; }
    if (!msg) return true;

    cdbc_dbc_signal_t *sig = NULL;
    for (int i = 0; i < msg->signal_count; i++)
        if (strcmp(msg->signals[i].name, sig_name) == 0) { sig = &msg->signals[i]; break; }
    if (!sig) return true;

    /* Parse value descriptions: <int> "<label>" ... */
    int cap = 32;
    cdbc_value_entry_t *entries = (cdbc_value_entry_t *)cdbc_calloc(cap, sizeof(cdbc_value_entry_t));
    if (!entries) return false;
    int count = 0;

    while (*p) {
        p = skip_ws(p);
        if (*p == ';' || *p == '\0') break;

        /* integer */
        if (!isdigit((unsigned char)*p) && *p != '-') break;
        int val;
        p = read_int(p, &val);

        /* quoted label */
        char label[256];
        p = read_quoted(p, label, sizeof(label));
        if (label[0] == '\0' && *p != '"') break;

        if (count >= UINT16_MAX) {
            free_value_entries(entries, count);
            return false;
        }
        if (count >= cap) {
            cap *= 2;
            cdbc_value_entry_t *tmp = (cdbc_value_entry_t *)cdbc_realloc(entries, cap * sizeof(cdbc_value_entry_t));
            if (!tmp) {
                free_value_entries(entries, count);
                return false;
            }
            entries = tmp;
        }
        entries[count].raw_value = val;
        entries[count].label = cdbc_dup_str(label);
        if (!entries[count].label) {
            free_value_entries(entries, count);
            return false;
        }
        count++;
    }

    if (count > 0) {
        sig->value_descs = entries;
        sig->value_desc_count = count;
    } else {
        cdbc_free(entries);
    }
    return true;
}

/* ── Main parse function ───────────────────────────────────────────── */

cdbc_dbc_database_t* cdbc_dbc_create_from_buffer(const char *text, size_t len, const char *name) {
    cdbc_dbc_database_t *db = (cdbc_dbc_database_t *)cdbc_calloc(1, sizeof(cdbc_dbc_database_t));
    if (!db) return NULL;
    db->name = cdbc_dup_str(name ? name : "Untitled");
    if (!db->name) { cdbc_free(db); return NULL; }

    int msg_cap = 256;
    db->messages = (cdbc_dbc_message_t *)cdbc_calloc(msg_cap, sizeof(cdbc_dbc_message_t));
    if (!db->messages) { cdbc_free(db->name); cdbc_free(db); return NULL; }

    int current_msg = -1; /* index into db->messages */
    int sig_cap = 0;

    /* line-by-line */
    const char *p = text;
    const char *end = text + len;

    while (p < end) {
        /* find line end */
        const char *eol = p;
        while (eol < end && *eol != '\n' && *eol != '\r') eol++;

        /* trim */
        const char *line = p;
        while (line < eol && (*line == ' ' || *line == '\t')) line++;

        int line_len = (int)(eol - line);

        if (line_len >= 3 && strncmp(line, "BO_", 3) == 0) {
            /* new message — reject overflow */
            if (db->message_count >= UINT16_MAX) goto fail;
            if (db->message_count >= msg_cap) {
                msg_cap *= 2;
                cdbc_dbc_message_t *tmp_msgs = (cdbc_dbc_message_t *)cdbc_realloc(db->messages,
                    msg_cap * sizeof(cdbc_dbc_message_t));
                if (!tmp_msgs) goto fail;
                db->messages = tmp_msgs;
            }
            /* null-terminate for parsing */
            char *tmp = (char *)cdbc_malloc(line_len + 1);
            if (!tmp) goto fail;
            memcpy(tmp, line, line_len); tmp[line_len] = '\0';
            cdbc_dbc_message_t m;
            cdbc_parse_result_t parse_rc = parse_message_line(tmp, &m);
            if (parse_rc == CDBC_PARSE_FATAL) {
                cdbc_free(tmp);
                goto fail;
            }
            if (parse_rc == CDBC_PARSE_OK) {
                db->messages[db->message_count] = m;
                current_msg = db->message_count;
                db->message_count++;
                sig_cap = 64;
                db->messages[current_msg].signals =
                    (cdbc_dbc_signal_t *)cdbc_calloc(sig_cap, sizeof(cdbc_dbc_signal_t));
                if (!db->messages[current_msg].signals) {
                    cdbc_free(tmp);
                    goto fail;
                }
            } else {
                current_msg = -1;
            }
            cdbc_free(tmp);

        } else if (line_len >= 3 && strncmp(line, "SG_", 3) == 0 && current_msg >= 0) {
            char *tmp = (char *)cdbc_malloc(line_len + 1);
            if (!tmp) goto fail;
            memcpy(tmp, line, line_len); tmp[line_len] = '\0';
            cdbc_dbc_signal_t sig;
            cdbc_parse_result_t parse_rc = parse_signal_line(tmp, &sig);
            if (parse_rc == CDBC_PARSE_FATAL) {
                cdbc_free(tmp);
                goto fail;
            }
            if (parse_rc == CDBC_PARSE_OK) {
                cdbc_dbc_message_t *msg = &db->messages[current_msg];
                if (msg->signal_count >= UINT16_MAX) { cdbc_free(sig.name); cdbc_free(sig.unit); goto fail; }
                else {
                    if (msg->signal_count >= sig_cap) {
                        sig_cap *= 2;
                        cdbc_dbc_signal_t *tmp_sigs = (cdbc_dbc_signal_t *)cdbc_realloc(msg->signals,
                            sig_cap * sizeof(cdbc_dbc_signal_t));
                        if (!tmp_sigs) { cdbc_free(sig.name); cdbc_free(sig.unit); cdbc_free(tmp); goto fail; }
                        msg->signals = tmp_sigs;
                    }
                    msg->signals[msg->signal_count++] = sig;
                }
            }
            cdbc_free(tmp);

        } else if (line_len >= 4 && strncmp(line, "VAL_", 4) == 0 && line[4] == ' ') {
            char *tmp = (char *)cdbc_malloc(line_len + 1);
            if (!tmp) goto fail;
            memcpy(tmp, line, line_len); tmp[line_len] = '\0';
            if (!parse_val_line(tmp, db)) {
                cdbc_free(tmp);
                goto fail;
            }
            cdbc_free(tmp);

        } else {
            /* any non-SG_ line resets current message context */
            if (line_len >= 3 && strncmp(line, "SG_", 3) == 0) {
                /* orphan SG_ with no message */
            } else {
                if (!(line_len == 0 || strncmp(line, "SG_", 3) == 0))
                    current_msg = -1;
            }
        }

        /* advance past EOL */
        p = eol;
        if (p < end && *p == '\r') p++;
        if (p < end && *p == '\n') p++;
    }

    return db;

fail:
    cdbc_dbc_free(db);
    return NULL;
}

#define CDBC_MAX_DBC_FILE_SIZE (64 * 1024 * 1024)  /* 64 MB */

cdbc_dbc_database_t* cdbc_dbc_load(const char *path, const char *name) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz <= 0 || sz > CDBC_MAX_DBC_FILE_SIZE) { fclose(f); return NULL; }
    if (fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
    char *buf = (char *)cdbc_malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, sz, f);
    fclose(f);
    if (rd != (size_t)sz) { cdbc_free(buf); return NULL; }
    buf[rd] = '\0';

    /* derive name from path if not provided */
    const char *use_name = name;
    if (!use_name) {
        const char *slash = strrchr(path, '/');
        use_name = slash ? slash + 1 : path;
    }

    cdbc_dbc_database_t *db = cdbc_dbc_create_from_buffer(buf, rd, use_name);
    cdbc_free(buf);
    return db;
}

void cdbc_dbc_free(cdbc_dbc_database_t *db) {
    if (!db) return;
    cdbc_free(db->name);
    for (int i = 0; i < db->message_count; i++) {
        cdbc_dbc_message_t *msg = &db->messages[i];
        cdbc_free(msg->name);
        for (int j = 0; j < msg->signal_count; j++) {
            cdbc_free(msg->signals[j].name);
            cdbc_free(msg->signals[j].unit);
            if (msg->signals[j].value_descs) {
                for (int k = 0; k < msg->signals[j].value_desc_count; k++)
                    cdbc_free(msg->signals[j].value_descs[k].label);
                cdbc_free(msg->signals[j].value_descs);
            }
        }
        cdbc_free(msg->signals);
    }
    cdbc_free(db->messages);
    cdbc_free(db);
}
