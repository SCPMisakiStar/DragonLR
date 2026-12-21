/* Texture packs (gs_texpack.c): replacement textures found by PCSX2's file names. */
#ifndef PORT_GS_TEXPACK_H
#define PORT_GS_TEXPACK_H
#include <stdint.h>
#include <stddef.h>

#define TEXPACK_DEBUG_CANDIDATES 24
typedef struct TexPackDebugCandidate {
    uint32_t tbp, tbw, psm, tw, th, tcc, cbp, cpsm;
    uint32_t bits, usedLow, usedHigh, maxAlpha;
    uint64_t textureHash, paletteHash, fullPaletteHash;
    uint32_t sampledBytes, nonZeroBytes, sampleFirst16[4];
} TexPackDebugCandidate;

typedef struct TexPackDebugInfo {
    int stageId, stageStatus, lookupStatus, decodeStatus;
    int vramScanStatus, vramScanEntry, vramScanPaletteStatus;
    uint32_t vramScanTbp, vramScanCbp;
    uint32_t entries, activeEntries, bits, usedLow, usedHigh, imageW, imageH;
    uint64_t textureHash, paletteHash, fullPaletteHash;
    uint64_t expectedTextureHash, expectedPaletteHash;
    uint32_t expectedBits, expectedPal;
    uint32_t candidateTotal, candidateStored;
    TexPackDebugCandidate candidates[TEXPACK_DEBUG_CANDIDATES];
    char path[512];
} TexPackDebugInfo;
#ifdef __cplusplus
extern "C" {
#endif
void TexPack_DebugInfo(TexPackDebugInfo *out);
#ifdef __cplusplus
}
#endif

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
/* Selects the active added stage's embedded texture trailer; original stages clear the embedded scope. */
void TexPack_SetStage(int stage_id);
uint32_t TexPack_StageKey(void);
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
void TexPack_SetBudget(size_t budget); /* advisory CPU cache limit; explicit BT3_PACK_MB takes precedence */
void TexPack_TrimUnpinned(void);
void TexPack_Quit(void);

#endif
