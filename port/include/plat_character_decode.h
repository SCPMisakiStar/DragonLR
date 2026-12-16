#ifndef PORT_PLAT_CHARACTER_DECODE_H
#define PORT_PLAT_CHARACTER_DECODE_H

#include <stddef.h>

/*
 * Bounded decoder for the game's BPE-packed resources.
 * Returns 1 only when the complete declared output was decoded.
 * The destination is caller-owned and is never resized.
 */
int PortCharacterDecoder_DecodeBpe(const void *packed, size_t packed_size,
                                   void *decoded, size_t decoded_capacity,
                                   size_t *decoded_size);

/* Character portraits use the same BPE container as the stock Sprite_Unpack path. */
int PortCharacterDecoder_DecodePortrait(const void *packed, size_t packed_size,
                                        void *decoded, size_t decoded_capacity,
                                        size_t *decoded_size);

#endif
