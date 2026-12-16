#include <stdint.h>
#include <stddef.h>

#include "plat_character_decode.h"

#define PORT_CHARACTER_BPE_HEADER_SIZE 8u
#define PORT_CHARACTER_PORTRAIT_MAX_DECODED 0x20800u

static uint16_t read_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t read_le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/*
 * The BPE stream is chunked. Each chunk starts with a byte-pair table,
 * followed by a 16-bit big-endian count of compressed symbols. Expansion
 * uses an explicit bounded stack so malformed package data cannot recurse
 * indefinitely or write past the caller's buffer.
 */
int PortCharacterDecoder_DecodeBpe(const void *packed, size_t packed_size,
                                   void *decoded, size_t decoded_capacity,
                                   size_t *decoded_size) {
    const uint8_t *src = (const uint8_t *)packed;
    const uint8_t *in;
    const uint8_t *end;
    uint8_t *out = (uint8_t *)decoded;
    uint8_t left[256], right[256], stack[256];
    uint32_t raw_size, pack_size;
    size_t produced = 0;
    unsigned i;

    if (decoded_size != NULL) *decoded_size = 0;
    if (src == NULL || out == NULL || packed_size < PORT_CHARACTER_BPE_HEADER_SIZE)
        return 0;

    raw_size = read_le32(src);
    pack_size = read_le32(src + 4);
    if (raw_size == 0 || (size_t)raw_size > decoded_capacity ||
        (size_t)pack_size != packed_size - PORT_CHARACTER_BPE_HEADER_SIZE)
        return 0;

    in = src + PORT_CHARACTER_BPE_HEADER_SIZE;
    end = in + pack_size;

    while (in < end) {
        unsigned count, code, stack_size = 0;
        uint16_t block_size;
        unsigned consumed = 0;

        count = *in++;
        for (i = 0; i < 256; ++i) left[i] = (uint8_t)i;

        code = 0;
        for (;;) {
            unsigned n;
            if (count > 127u) {
                code += count - 127u;
                count = 0;
            }
            if (code == 256u) break;
            if (code > 256u || in >= end) return 0;

            for (n = 0; n <= count; ++n, ++code) {
                if (in >= end || code >= 256u) return 0;
                left[code] = *in++;
                if (code != left[code]) {
                    if (in >= end) return 0;
                    right[code] = *in++;
                }
            }
            if (code == 256u) break;
            if (in >= end) return 0;
            count = *in++;
        }

        if ((size_t)(end - in) < 2u) return 0;
        block_size = read_be16(in);
        in += 2;
        if (block_size == 0) return 0;

        while (consumed < block_size || stack_size != 0) {
            uint8_t symbol;
            if (stack_size != 0) {
                symbol = stack[--stack_size];
            } else {
                if (consumed >= block_size || in >= end) return 0;
                symbol = *in++;
                ++consumed;
            }

            if (left[symbol] == symbol) {
                if (produced >= raw_size) return 0;
                out[produced++] = symbol;
            } else {
                if (stack_size > 254u) return 0;
                stack[stack_size++] = right[symbol];
                stack[stack_size++] = left[symbol];
            }
        }
    }

    if (produced != raw_size) return 0;
    if (decoded_size != NULL) *decoded_size = produced;
    return 1;
}

int PortCharacterDecoder_DecodePortrait(const void *packed, size_t packed_size,
                                        void *decoded, size_t decoded_capacity,
                                        size_t *decoded_size) {
    uint32_t raw_size;
    if (decoded_size != NULL) *decoded_size = 0;
    if (packed == NULL || packed_size < PORT_CHARACTER_BPE_HEADER_SIZE)
        return 0;
    raw_size = read_le32((const uint8_t *)packed);
    if (raw_size == 0 || raw_size > PORT_CHARACTER_PORTRAIT_MAX_DECODED ||
        (size_t)raw_size > decoded_capacity)
        return 0;
    return PortCharacterDecoder_DecodeBpe(packed, packed_size, decoded,
                                          decoded_capacity, decoded_size);
}
