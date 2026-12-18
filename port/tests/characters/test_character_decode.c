#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plat_character_decode.h"

int main(void) {
    uint8_t packed[8 + 1 + 1 + 1 + 127 + 2 + 3];
    uint8_t decoded[16];
    size_t decoded_size = 0;
    size_t p = 0;
    unsigned i;

    /* Little-endian raw/packed sizes. The table defines symbols 128..255
       as literals; the block then expands the three bytes "ABC". */
    packed[p++] = 3; packed[p++] = 0; packed[p++] = 0; packed[p++] = 0;
    packed[p++] = (uint8_t)(sizeof(packed) - 8);
    packed[p++] = 0; packed[p++] = 0; packed[p++] = 0;
    packed[p++] = 255;
    packed[p++] = 128;
    packed[p++] = 126;
    for (i = 129; i <= 255; ++i) packed[p++] = (uint8_t)i;
    packed[p++] = 0;
    packed[p++] = 3;
    packed[p++] = 'A';
    packed[p++] = 'B';
    packed[p++] = 'C';
    assert(p == sizeof(packed));

    memset(decoded, 0xCC, sizeof(decoded));
    assert(PortCharacterDecoder_DecodeBpe(packed, sizeof(packed), decoded,
                                          sizeof(decoded), &decoded_size));
    assert(decoded_size == 3);
    assert(memcmp(decoded, "ABC", 3) == 0);

    /* Portrait path rejects a decoded payload larger than the engine's
       known 0x20800-byte portrait destination. */
    packed[0] = 1; packed[1] = 0; packed[2] = 4; packed[3] = 0;
    assert(!PortCharacterDecoder_DecodePortrait(packed, sizeof(packed), decoded,
                                                sizeof(decoded), &decoded_size));
    assert(decoded_size == 0);

    /* Truncated container is rejected. */
    assert(!PortCharacterDecoder_DecodeBpe(packed, 7, decoded, sizeof(decoded),
                                           &decoded_size));

    puts("character decoder tests passed");
    return 0;
}
