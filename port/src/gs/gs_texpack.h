/* Texture packs (gs_texpack.c): replacement textures found by PCSX2's file names. */
#ifndef PORT_GS_TEXPACK_H
#define PORT_GS_TEXPACK_H
#include <stdint.h>
#include <stddef.h>

#define TEXPACK_MAX_LEVELS 14

typedef struct TexPackImage {
    uint8_t *file;                            /* backing allocation */
    size_t allocation_bytes;                  /* requested allocation size, including unused DDS bytes */
    uint32_t w, h;
    int format;                               /* 0: 8-bit R, G, B, A; 1, 2, 3: DXT1, DXT3, DXT5 */
    int levels;
    const uint8_t *data[TEXPACK_MAX_LEVELS];  /* each level's data, inside `file` */
    uint32_t bytes[TEXPACK_MAX_LEVELS];
} TexPackImage;

void TexPack_Init(void);  /* looks through the folder once */
int TexPack_Count(void);
/* The replacement for the texture the GS registers describe (as it lies in GS memory now), or -1. *maxAlpha: the largest
   alpha byte the original texture has. The game uses bit 7 of the alpha it writes into the picture as a mask for
   later draws (a texture whose alpha stays at 0x7F never sets it); a replacement's alpha is redrawn and compressed
   and strays over 0x80 in places, so the renderer keeps it at or below the original's largest value. */
int TexPack_Lookup(uint32_t tbp, uint32_t tbw, uint32_t psm, uint32_t tw, uint32_t th, uint32_t tcc, uint32_t cbp, uint32_t cpsm,
                   uint32_t *maxAlpha);
const char *TexPack_Path(int id);
/* Replacement `id`'s pixels: 1 and *img (kept by the pack: valid until the next call), 0 while the file is still
   being read (in the background: ask again later), -1 if it cannot be read. */
int TexPack_Get(int id, TexPackImage *img);
/* As above, but pins the image until TexPack_Release; safe for asynchronous backend uploads. */
int TexPack_GetPinned(int id, TexPackImage *img);
void TexPack_Release(int id);
/* Drops decoded replacement pixels that are not pinned by an in-flight GPU upload. */
void TexPack_SetBudget(size_t budget); /* advisory CPU cache limit; explicit BT3_PACK_MB takes precedence */
void TexPack_TrimUnpinned(void);
/* Stops the reader and releases the pack index and decoded CPU images. */
void TexPack_Quit(void);

#endif
