/* libcdbc — Compiled DBC for CAN signal decoding.
 * Copyright (c) 2026 Race-AI. MIT License. See LICENSE file. */

#include "cdbc/cdbc.h"

static bool invalid_extract_params(const uint8_t *bytes, int start_bit,
                                   int bit_length) {
    return !bytes || bit_length <= 0 || bit_length > 64 ||
           start_bit < 0 || start_bit >= 64;
}

uint64_t cdbc_extract_intel(const uint8_t *bytes, size_t len,
                            int start_bit, int bit_length) {
    if (invalid_extract_params(bytes, start_bit, bit_length)) return 0;
    uint64_t value = 0;
    size_t n = len < 8 ? len : 8;
    for (size_t i = 0; i < n; i++)
        value |= (uint64_t)bytes[i] << (i * 8);
    value >>= start_bit;
    if (bit_length < 64)
        value &= ((uint64_t)1 << bit_length) - 1;
    return value;
}

uint64_t cdbc_extract_motorola(const uint8_t *bytes, size_t len,
                               int start_bit, int bit_length) {
    if (invalid_extract_params(bytes, start_bit, bit_length)) return 0;
    uint64_t result = 0;
    int bit_pos = start_bit;

    for (int i = bit_length - 1; i >= 0; i--) {
        int byte_idx = bit_pos / 8;
        int bit_idx  = bit_pos % 8;

        if (byte_idx < 0 || (size_t)byte_idx >= len) break;

        uint8_t bit_val = (bytes[byte_idx] >> bit_idx) & 1;
        result |= (uint64_t)bit_val << i;

        if (bit_pos % 8 == 0)
            bit_pos += 15;   /* wrap: bit 0 of byte N -> bit 7 of byte N+1 */
        else
            bit_pos -= 1;
    }
    return result;
}

uint64_t cdbc_extract(const uint8_t *bytes, size_t len,
                      const cdbc_bitfield_t *field) {
    if (!field || field->byte_order > 1) return 0;
    if (field->byte_order == 1)
        return cdbc_extract_intel(bytes, len, field->start_bit, field->bit_length);
    else
        return cdbc_extract_motorola(bytes, len, field->start_bit, field->bit_length);
}

int64_t cdbc_extract_signed(const uint8_t *bytes, size_t len,
                            int start_bit, int bit_length,
                            uint8_t byte_order, bool is_signed) {
    if (invalid_extract_params(bytes, start_bit, bit_length) || byte_order > 1) return 0;
    uint64_t raw;
    if (byte_order == 1)
        raw = cdbc_extract_intel(bytes, len, start_bit, bit_length);
    else
        raw = cdbc_extract_motorola(bytes, len, start_bit, bit_length);

    if (is_signed && bit_length < 64) {
        uint64_t sign_bit = (uint64_t)1 << (bit_length - 1);
        if (raw & sign_bit) {
            int64_t mask = ~(((int64_t)1 << bit_length) - 1);
            return (int64_t)raw | mask;
        }
    }
    return (int64_t)raw;
}
