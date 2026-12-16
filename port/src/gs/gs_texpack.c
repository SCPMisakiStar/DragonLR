/*
 * Texture packs: replacement textures in the naming of PCSX2's texture replacement, so packs made for the game
 * under that emulator work as they are.
 *
 * A file is named <texture hash>-<palette hash>-<bits>.dds (or .png) (two parts, without the palette hash, for a texture
 * without a palette), the hashes in hexadecimal without leading zeros:
 *   texture hash   XXH3 (64 bits) over the texture's raw 256-byte blocks of GS memory, block after block in
 *                  row-major block order over the texture's rectangle: the data as it lies in GS memory
 *   palette hash   XXH3 over the palette's 32-bit entries in index order, from the lowest to the highest index
 *                  the texture uses (some files: over the whole palette; both are looked up)
 *   bits           PSM | log2(width) << 6 | log2(height) << 10 | TCC << 14
 * Found by matching a pack against the textures the game uploads (docs/port/README.md). The files are looked for
 * at any depth below the folder `textures` next to the program (or the one BT3_TEXTURES names). A pack's alpha
 * is the GS's own (0x80 = opaque), like the textures it replaces.
 *
 * Read: DDS with DXT1 / DXT3 / DXT5 data or plain 32-bit pixels, with its smaller copies (mip levels), and PNG
 * (the smaller copies are made here). Where a name exists as both, the first one found is used.
 *
 * The files are read by a thread of their own (TexPack_Get), the way PCSX2 loads them "asynchronously": a file read
 * inside a frame held the picture up for as long as the disk took, 30 to 150 ms when an ultimate's effects first
 * appear, and on a machine whose memory does not keep the pack's files cached every time the game uploads one of
 * its textures again (hundreds of times a fight). Until a file is in, the renderer draws the original texture. What
 * was read stays in memory (TEXPACK_BUDGET, the least recently used files go first). BT3_PACK_SYNC=1: each file is
 * read at once, inside the frame, as before (the same picture in every run: tests).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#define XXH_INLINE_ALL
#include "../../third_party/xxhash/xxhash.h"
#include "gs_internal.h"
#include "gs_texpack.h"
#include "../../include/plat_stages.h"

typedef struct Entry {
    uint64_t tex, clut;
    uint32_t bits;
    int pal;
    char *path;
    int state;        /* 0 not in memory, 1 waiting for the reader, 2 in memory (img), 3 unreadable */
    unsigned used;    /* when TexPack_Get last asked for it */
    unsigned pins;    /* borrowed image data in a backend upload queue */
    size_t held;      /* the bytes img holds */
    TexPackImage img;
} Entry;

/* Embedded entries are a separate, stage-scoped lookup domain. Their positive IDs occupy a range the
   external directory index cannot reach, so the renderer's existing pending-upload/pin path works unchanged. */
typedef struct EmbeddedEntry {
    uint64_t tex, clut;
    uint32_t bits;
    int pal, active, state;
    unsigned pins;
    size_t held;
    const uint8_t *source;
    size_t sourceSize;
    TexPackImage img;
} EmbeddedEntry;

#define TEXPACK_EMBED_ID_BASE 0x40000000
#define STAGE_HD_FOOTER_SIZE 48
#define STAGE_HD_ENTRY_SIZE 40
#define STAGE_HD_MAX_ENTRIES 256
static EmbeddedEntry *sEmbedded;
static uint32_t sEmbeddedCount, sEmbeddedCap, sEmbeddedActiveCount;
static uint8_t *sEmbeddedFile;
static int sEmbeddedStage = -999;
static uint32_t sEmbeddedGeneration = 1;
static size_t sEmbeddedHeldBytes;
static TexPackDebugInfo sDebug;

void TexPack_DebugInfo(TexPackDebugInfo *out) {
    if (out != NULL) { *out = sDebug; out->activeEntries = sEmbeddedActiveCount; }
}

static void image_free(TexPackImage *img);
static int load_memory(const uint8_t *data, size_t size, TexPackImage *img);

static uint32_t stage_hd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t stage_hd_u64(const uint8_t *p) {
    return (uint64_t)stage_hd_u32(p) | (uint64_t)stage_hd_u32(p + 4) << 32;
}
static uint32_t stage_hd_crc32(const uint8_t *p, size_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    for (i = 0; i < n; i++) {
        unsigned k;
        crc ^= p[i];
        for (k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
static void embedded_image_free(EmbeddedEntry *e) {
    if (e->held <= sEmbeddedHeldBytes) sEmbeddedHeldBytes -= e->held;
    else sEmbeddedHeldBytes = 0;
    e->held = 0;
    image_free(&e->img);
}
static int embedded_find(uint64_t tex, uint64_t clut, uint32_t bits, int pal) {
    uint32_t i;
    for (i = 0; i < sEmbeddedCount; i++) {
        const EmbeddedEntry *e = &sEmbedded[i];
        if (e->active && e->tex == tex && e->clut == clut && e->bits == bits && e->pal == pal) return (int)i;
    }
    return -1;
}
static int embedded_slot(void) {
    uint32_t i;
    for (i = 0; i < sEmbeddedCount; i++) {
        if (!sEmbedded[i].active && sEmbedded[i].pins == 0) {
            embedded_image_free(&sEmbedded[i]);
            memset(&sEmbedded[i], 0, sizeof(sEmbedded[i]));
            return (int)i;
        }
    }
    if (sEmbeddedCount == sEmbeddedCap) {
        uint32_t cap = sEmbeddedCap ? sEmbeddedCap * 2 : 32;
        EmbeddedEntry *p;
        if (cap > 8192) return -1;
        p = SDL_realloc(sEmbedded, (size_t)cap * sizeof(*p));
        if (p == NULL) return -1;
        sEmbedded = p;
        memset(sEmbedded + sEmbeddedCap, 0, (size_t)(cap - sEmbeddedCap) * sizeof(*p));
        sEmbeddedCap = cap;
    }
    return (int)sEmbeddedCount++;
}


static Entry *sEntries;
static uint32_t sCount, sCap, *sBucket, sBuckets;

#define TEXPACK_BUDGET ((size_t)256 << 20) /* upper default cap; low-RAM devices use less */
#define QUEUE 4096                          /* files waiting for the reader (a power of two) */
static SDL_Mutex *sLock;
static SDL_Condition *sWake;
static SDL_Thread *sReader;
static uint32_t sQueue[QUEUE], sHead, sTail; /* the reader takes from sTail */
static uint32_t *sHeld, sHeldCount;          /* the entries in memory (state 2) */
static size_t sHeldBytes, sBudget;
static unsigned sTick;
static int sSync = -1;

/* Keep replacement textures from consuming a disproportionate share of Android's unified memory. */
static size_t default_budget(void) {
    int ramMB = SDL_GetSystemRAM();
    if (ramMB <= 0 || ramMB <= 2048) return (size_t)96 << 20;
    if (ramMB <= 3072) return (size_t)128 << 20;
    if (ramMB <= 4096) return (size_t)192 << 20;
    return TEXPACK_BUDGET;
}

static uint32_t bucket_of(uint64_t tex, uint64_t clut, uint32_t bits) {
    uint64_t h = (tex ^ (clut * 0x9E3779B97F4A7C15ull) ^ bits) * 0x9FB21C651E98DF25ull;
    return (uint32_t)(h >> 40);
}

static int find(uint64_t tex, uint64_t clut, uint32_t bits, int pal) {
    uint32_t h = bucket_of(tex, clut, bits) & (sBuckets - 1);
    while (sBucket[h] != 0) {
        const Entry *e = &sEntries[sBucket[h] - 1];
        if (e->tex == tex && e->clut == clut && e->bits == bits && e->pal == pal) {
            return (int)sBucket[h] - 1;
        }
        h = (h + 1) & (sBuckets - 1);
    }
    return -1;
}

/* "1dd4c76113969303-56e3d4469d2ad392-00005e54.dds" */
static void add(const char *dir, const char *name) {
    size_t n = strlen(name);
    char part[3][20];
    int parts = 0, len = 0;
    size_t i;
    Entry e;

    if (n < 8 || (SDL_strcasecmp(name + n - 4, ".dds") != 0 && SDL_strcasecmp(name + n - 4, ".png") != 0)) {
        return;
    }
    for (i = 0; i < n - 4; i++) {
        char c = name[i];
        if (c == '-') {
            if (len == 0 || parts == 2) {
                return;
            }
            part[parts++][len] = '\0';
            len = 0;
        } else if (((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) && len < 16) {
            part[parts][len++] = c;
        } else {
            return; /* not one of these names */
        }
    }
    if (len == 0 || parts == 0) {
        return;
    }
    part[parts++][len] = '\0';
    e.tex = strtoull(part[0], NULL, 16);
    e.pal = parts == 3;
    e.clut = e.pal ? strtoull(part[1], NULL, 16) : 0;
    e.bits = (uint32_t)strtoul(part[parts - 1], NULL, 16);
    e.state = 0;
    e.used = 0;
    e.pins = 0;
    e.held = 0;
    memset(&e.img, 0, sizeof(e.img));
    e.path = malloc(strlen(dir) + n + 1);
    strcpy(e.path, dir);
    strcat(e.path, name);
    if (sCount == sCap) {
        sCap = sCap ? sCap * 2 : 4096;
        sEntries = realloc(sEntries, sCap * sizeof(Entry));
    }
    sEntries[sCount++] = e;
}

static SDL_EnumerationResult SDLCALL walk(void *userdata, const char *dir, const char *name) {
    size_t n = strlen(dir) + strlen(name) + 2;
    char *path = malloc(n);
    SDL_PathInfo info;

    (void)userdata;
    snprintf(path, n, "%s%s", dir, name);
    if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_DIRECTORY) {
        strcat(path, "/");
        SDL_EnumerateDirectory(path, walk, NULL);
    } else {
        add(dir, name);
    }
    free(path);
    return SDL_ENUM_CONTINUE;
}

void TexPack_Init(void) {
    const char *root = getenv("BT3_TEXTURES") != NULL ? getenv("BT3_TEXTURES") : "textures";
    size_t n = strlen(root);
    char *dir = malloc(n + 2);
    uint32_t i, dup = 0;
    SDL_PathInfo info;

    if (root[0] == '\0' || !SDL_GetPathInfo(root, &info) || info.type != SDL_PATHTYPE_DIRECTORY) {
        free(dir);
        return;
    }
    strcpy(dir, root);
    if (dir[n - 1] != '/' && dir[n - 1] != '\\') {
        strcat(dir, "/");
    }
    SDL_EnumerateDirectory(dir, walk, NULL);
    free(dir);
    if (sCount == 0) {
        return;
    }
    for (sBuckets = 1024; sBuckets < sCount * 2; sBuckets *= 2) {
    }
    sBucket = calloc(sBuckets, sizeof(uint32_t));
    for (i = 0; i < sCount; i++) {
        const Entry *e = &sEntries[i];
        uint32_t h = bucket_of(e->tex, e->clut, e->bits) & (sBuckets - 1);
        if (find(e->tex, e->clut, e->bits, e->pal) >= 0) {
            dup++; /* the same name in two folders of the pack: the first one found is used */
            continue;
        }
        while (sBucket[h] != 0) {
            h = (h + 1) & (sBuckets - 1);
        }
        sBucket[h] = i + 1;
    }
    fprintf(stderr, "bt3: texture pack: %u replacement textures in %s (%u more with a name already seen)\n", sCount - dup, root, dup);
}

int TexPack_Count(void) {
    return (int)(sCount + sEmbeddedActiveCount);
}

uint32_t TexPack_StageKey(void) {
    return sEmbeddedGeneration;
}

const char *TexPack_Path(int id) {
    return id >= 0 && (uint32_t)id < sCount ? sEntries[id].path : NULL;
}

/* One-shot forensic scan: look for an embedded 512x512 PSMT8 texture at every 256-byte GS TBP address.
   This distinguishes a bad TEX0 address from texture data that was never uploaded to GS memory. */
static void debug_scan_vram_texture(void) {
    uint32_t base, x, y, i, lo, hi;
    XXH3_state_t st;
    if (sDebug.vramScanStatus != 0 || sEmbeddedActiveCount == 0) return;
    sDebug.vramScanStatus = 1;
    sDebug.vramScanEntry = -1;
    for (base = 0; base < 0x4000; base++) {
        XXH3_64bits_reset(&st);
        lo = 255; hi = 0;
        for (y = 0; y < 512; y += 16) {
            for (x = 0; x < 512; x += 16) {
                const uint8_t *block = Gs_BlockPtr(base, 8, 0x13, x, y);
                uint32_t z;
                XXH3_64bits_update(&st, block, 256);
                for (z = 0; z < 256; z++) {
                    if (block[z] < lo) lo = block[z];
                    if (block[z] > hi) hi = block[z];
                }
            }
        }
        {
            uint64_t hash = XXH3_64bits_digest(&st);
            for (i = 0; i < sEmbeddedCount; i++) {
                EmbeddedEntry *e = &sEmbedded[i];
                if (e->active && e->bits == (0x13u | (9u << 6) | (9u << 10) | (1u << 14)) && e->tex == hash) {
                    uint32_t cbp, k;
                    uint64_t expectedPalette = e->clut;
                    sDebug.vramScanStatus = 2; sDebug.vramScanEntry = (int)i; sDebug.vramScanTbp = base;
                    sDebug.vramScanPaletteStatus = 3;
                    for (cbp = 0; cbp < 0x4000; cbp++) {
                        uint32_t clut[256];
                        for (k = 0; k < 256; k++) {
                            uint32_t index = (k & 0xE7) | ((k & 8) << 1) | ((k & 0x10) >> 1);
                            clut[k] = Gs_VramRead(cbp, 1, 0, index & 15, index >> 4);
                        }
                        if (XXH3_64bits(&clut[lo], (hi - lo + 1) * 4) == expectedPalette ||
                            XXH3_64bits(clut, sizeof(clut)) == expectedPalette) {
                            sDebug.vramScanPaletteStatus = 2; sDebug.vramScanCbp = cbp; break;
                        }
                    }
                    SDL_Log("bt3: stage HD VRAM scan: FOUND entry=%u tbp=%04x palette=%s cbp=%04x hash=%016llx",
                            i, base, sDebug.vramScanPaletteStatus == 2 ? "FOUND" : "MISS",
                            sDebug.vramScanCbp, (unsigned long long)hash);
                    return;
                }
            }
        }
    }
    sDebug.vramScanStatus = 3;
    SDL_Log("bt3: stage HD VRAM scan: expected 512x512 PSMT8 texture not found at any 256-byte TBP address in VRAM");
}

int TexPack_Lookup(uint32_t tbp, uint32_t tbw, uint32_t psm, uint32_t tw, uint32_t th, uint32_t tcc, uint32_t cbp, uint32_t cpsm, uint32_t *maxAlpha) {
    uint32_t bw, bh, x, y, i, lo = 255, hi = 0, bits, wl = 0, hl = 0;
    XXH3_state_t st;
    uint64_t tex;
    int pal = psm == 0x13 || psm == 0x14;

    *maxAlpha = 255;
    if (sCount == 0 && sEmbeddedActiveCount == 0) {
        return -1;
    }
    if (psm == 0x13) { bw = 16; bh = 16; }
    else if (psm == 0x14) { bw = 32; bh = 16; }
    else if (psm == 0x00) { bw = 8; bh = 8; }
    else { return -1; }
    if (tw < bw || th < bh) {
        return -1; /* smaller than a block: hashed another way there, which is not worked out */
    }
    XXH3_64bits_reset(&st);
    for (y = 0; y < th; y += bh) {
        for (x = 0; x < tw; x += bw) {
            const uint8_t *p = Gs_BlockPtr(tbp, tbw, psm, x, y);
            XXH3_64bits_update(&st, p, 256);
            if (psm == 0x13) {
                for (i = 0; i < 256; i++) {
                    if (p[i] < lo) { lo = p[i]; }
                    if (p[i] > hi) { hi = p[i]; }
                }
            } else if (psm == 0x14) {
                for (i = 0; i < 256; i++) {
                    uint32_t a = p[i] & 15, b = p[i] >> 4;
                    if (a < lo) { lo = a; }
                    if (b < lo) { lo = b; }
                    if (a > hi) { hi = a; }
                    if (b > hi) { hi = b; }
                }
            }
        }
    }
    tex = XXH3_64bits_digest(&st);
    if (psm == 0x13 && tw == 512 && th == 512 && sEmbeddedActiveCount != 0) {
        int expectedFound = 0;
        for (i = 0; i < sEmbeddedCount; i++) {
            if (sEmbedded[i].active && sEmbedded[i].bits == (0x13u | (9u << 6) | (9u << 10) | ((tcc & 1u) << 14))) {
                expectedFound = 1; break;
            }
        }
        if (expectedFound && sDebug.candidateTotal > 0) debug_scan_vram_texture();
    }
    while ((1u << wl) < tw) { wl++; }
    while ((1u << hl) < th) { hl++; }
    bits = psm | wl << 6 | hl << 10 | (tcc & 1) << 14;
    if (!pal) {
        int embedded = embedded_find(tex, 0, bits, 0);
        return embedded >= 0 ? TEXPACK_EMBED_ID_BASE + embedded : (sCount != 0 ? find(tex, 0, bits, 0) : -1);
    }
    if (cpsm != 0) {
        return -1; /* 16-bit palettes are expanded with TEXA there: not seen in this game */
    }
    {
        uint32_t clut[256], count = psm == 0x13 ? 256 : 16;
        int id;
        for (i = 0; i < count; i++) {
            /* index order: an 8-bit palette is stored with entries 8..15 and 16..23 of every 32 exchanged */
            uint32_t k = psm == 0x13 ? ((i & 0xE7) | ((i & 8) << 1) | ((i & 0x10) >> 1)) : i;
            clut[i] = psm == 0x13 ? Gs_VramRead(cbp, 1, cpsm, k & 15, k >> 4) : Gs_VramRead(cbp, 1, cpsm, i & 7, i >> 3);
        }
        /* the largest alpha the ORIGINAL has (over the palette entries it uses): see the header of this function */
        *maxAlpha = 0;
        for (i = lo; i <= hi; i++) {
            uint32_t alpha = clut[i] >> 24;
            if (alpha > *maxAlpha) {
                *maxAlpha = alpha;
                if (alpha == 255) break; /* No later palette entry can raise the maximum. */
            }
        }
        {
            uint64_t paletteHash = XXH3_64bits(&clut[lo], (hi - lo + 1) * 4);
            int embedded = embedded_find(tex, paletteHash, bits, 1);
            uint64_t fullPaletteHash = XXH3_64bits(clut, count * 4);
            if (embedded < 0 && (lo != 0 || hi + 1 != count)) {
                embedded = embedded_find(tex, fullPaletteHash, bits, 1);
            }
            if (psm == 0x13 && tw == 512 && th == 512) {
                uint32_t ci;
                TexPackDebugCandidate *candidate = NULL;
                sDebug.candidateTotal++;
                for (ci = 0; ci < sDebug.candidateStored; ci++) {
                    TexPackDebugCandidate *old = &sDebug.candidates[ci];
                    if (old->tbp == tbp && old->tbw == tbw && old->cbp == cbp &&
                        old->cpsm == cpsm && old->tcc == tcc) { candidate = old; break; }
                }
                if (candidate == NULL && sDebug.candidateStored < TEXPACK_DEBUG_CANDIDATES) {
                    candidate = &sDebug.candidates[sDebug.candidateStored++];
                }
                if (candidate != NULL) {
                    candidate->tbp = tbp; candidate->tbw = tbw; candidate->psm = psm;
                    candidate->tw = tw; candidate->th = th; candidate->tcc = tcc;
                    candidate->cbp = cbp; candidate->cpsm = cpsm; candidate->bits = bits;
                    candidate->usedLow = lo; candidate->usedHigh = hi; candidate->maxAlpha = *maxAlpha;
                    candidate->textureHash = tex; candidate->paletteHash = paletteHash;
                    candidate->fullPaletteHash = fullPaletteHash;
                    candidate->sampledBytes = 0; candidate->nonZeroBytes = 0;
                    memset(candidate->sampleFirst16, 0, sizeof(candidate->sampleFirst16));
                    {
                        uint32_t sx, sy, sampleBlocks = 0;
                        for (sy = 0; sy < th && sampleBlocks < 16; sy += 64) {
                            for (sx = 0; sx < tw && sampleBlocks < 16; sx += 64, sampleBlocks++) {
                                const uint8_t *sp = Gs_BlockPtr(tbp, tbw, psm, sx, sy);
                                uint32_t z;
                                for (z = 0; z < 256; z++) {
                                    candidate->sampledBytes++;
                                    if (sp[z]) candidate->nonZeroBytes++;
                                    if (sampleBlocks == 0 && z < 16) candidate->sampleFirst16[z / 4] |= (uint32_t)sp[z] << ((z & 3) * 8);
                                }
                            }
                        }
                    }
                }
                sDebug.lookupStatus = embedded >= 0 ? 1 : 0;
                sDebug.textureHash = tex; sDebug.paletteHash = paletteHash; sDebug.fullPaletteHash = fullPaletteHash;
                sDebug.bits = bits; sDebug.usedLow = lo; sDebug.usedHigh = hi;
                static int stageHdLookupLogged;
                if (!stageHdLookupLogged) {
                stageHdLookupLogged = 1;
                SDL_Log("bt3: stage HD lookup: %s tex=%016llx pal=%016llx fullpal=%016llx bits=%08x used=%u..%u embedded=%d active=%u",
                        embedded >= 0 ? "MATCH" : "MISS", (unsigned long long)tex,
                        (unsigned long long)paletteHash, (unsigned long long)fullPaletteHash,
                        bits, lo, hi, embedded, sEmbeddedActiveCount);
                }
            }
            if (embedded >= 0) return TEXPACK_EMBED_ID_BASE + embedded;
            if (sCount == 0) return -1;
            id = find(tex, paletteHash, bits, 1);
            /* When the texture uses the complete palette, the range hash above IS the full hash. */
            if (id < 0 && (lo != 0 || hi + 1 != count)) {
                id = find(tex, XXH3_64bits(clut, count * 4), bits, 1);
            }
        }
        if (getenv("BT3_TEX_LOG") != NULL) { /* which textures a pack has and which it has not, by the name it would need */
            fprintf(stderr, "texpack: %s %ux%u %u-bit %llx-%llx-%08x%s%s\n", id >= 0 ? "found  " : "missing", tw, th, psm == 0x13 ? 8u : 4u,
                    (unsigned long long)tex, (unsigned long long)XXH3_64bits(&clut[lo], (hi - lo + 1) * 4), bits, id >= 0 ? " " : "",
                    id >= 0 ? sEntries[id].path : "");
        }
        return id;
    }
}

/* A PNG: decoded by SDL, and its smaller copies (mip levels) made here, each the average of 2 x 2 pixels of the one
   before. */
static int load_png(const char *path, TexPackImage *img) {
    SDL_Surface *png = SDL_LoadPNG(path), *rgba;
    uint32_t w, h, total = 0, lw, lh, at = 0, x, y, c;
    int level, levels = 0;
    uint8_t *f;

    if (png == NULL) {
        return 0;
    }
    rgba = SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(png);
    if (rgba == NULL || rgba->w <= 0 || rgba->h <= 0 || rgba->w > 8192 || rgba->h > 8192) {
        SDL_DestroySurface(rgba);
        return 0;
    }
    w = (uint32_t)rgba->w;
    h = (uint32_t)rgba->h;
    for (lw = w, lh = h; levels < TEXPACK_MAX_LEVELS; lw = lw > 1 ? lw / 2 : 1, lh = lh > 1 ? lh / 2 : 1) {
        total += lw * lh * 4;
        levels++;
        if (lw == 1 && lh == 1) {
            break;
        }
    }
    f = SDL_malloc(total);
    for (y = 0; y < h; y++) {
        memcpy(f + y * w * 4, (const uint8_t *)rgba->pixels + y * (uint32_t)rgba->pitch, w * 4);
    }
    SDL_DestroySurface(rgba);
    img->file = f;
    img->w = w;
    img->h = h;
    img->format = 0;
    img->levels = levels;
    for (level = 0, lw = w, lh = h; level < levels; level++) {
        img->data[level] = f + at;
        img->bytes[level] = lw * lh * 4;
        if (level + 1 < levels) {
            const uint8_t *src = f + at;
            uint32_t nw = lw > 1 ? lw / 2 : 1, nh = lh > 1 ? lh / 2 : 1;
            uint8_t *dst = f + at + lw * lh * 4;
            for (y = 0; y < nh; y++) {
                for (x = 0; x < nw; x++) {
                    uint32_t x0 = x * 2 < lw ? x * 2 : lw - 1, x1 = x * 2 + 1 < lw ? x * 2 + 1 : lw - 1;
                    uint32_t y0 = y * 2 < lh ? y * 2 : lh - 1, y1 = y * 2 + 1 < lh ? y * 2 + 1 : lh - 1;
                    for (c = 0; c < 4; c++) {
                        dst[(y * nw + x) * 4 + c] = (uint8_t)((src[(y0 * lw + x0) * 4 + c] + src[(y0 * lw + x1) * 4 + c] +
                                                               src[(y1 * lw + x0) * 4 + c] + src[(y1 * lw + x1) * 4 + c] + 2) / 4);
                    }
                }
            }
            at += lw * lh * 4;
            lw = nw;
            lh = nh;
        }
    }
    return 1;
}

static int load(const char *path, TexPackImage *img) {
    size_t size = 0;
    uint8_t *f;
    uint32_t w, h, mips, flags, fourcc, bpp, blk, at = 128, level;

    memset(img, 0, sizeof(*img));
    if (strlen(path) > 4 && SDL_strcasecmp(path + strlen(path) - 4, ".png") == 0) {
        return load_png(path, img);
    }
    f = SDL_LoadFile(path, &size);
    if (f == NULL || size < 128 || memcmp(f, "DDS ", 4) != 0) {
        SDL_free(f);
        return 0;
    }
    memcpy(&h, f + 12, 4);
    memcpy(&w, f + 16, 4);
    memcpy(&mips, f + 28, 4);
    memcpy(&flags, f + 80, 4);
    memcpy(&fourcc, f + 84, 4);
    memcpy(&bpp, f + 88, 4);
    if (w == 0 || h == 0 || w > 8192 || h > 8192) {
        SDL_free(f);
        return 0;
    }
    if (mips == 0) {
        mips = 1;
    }
    if ((flags & 4) && fourcc == 0x31545844) { img->format = 1; blk = 8; }        /* DXT1 */
    else if ((flags & 4) && fourcc == 0x33545844) { img->format = 2; blk = 16; }  /* DXT3 */
    else if ((flags & 4) && fourcc == 0x35545844) { img->format = 3; blk = 16; }  /* DXT5 */
    else if (!(flags & 4) && bpp == 32) { img->format = 0; blk = 0; }
    else {
        SDL_free(f);
        return 0;
    }
    img->file = f;
    img->w = w;
    img->h = h;
    for (level = 0; level < mips && level < TEXPACK_MAX_LEVELS; level++) {
        uint32_t lw = w >> level ? w >> level : 1, lh = h >> level ? h >> level : 1;
        uint32_t bytes = blk ? ((lw + 3) / 4) * ((lh + 3) / 4) * blk : lw * lh * 4;
        if (at + bytes > size) {
            break;
        }
        if (blk == 0) { /* plain pixels: B, G, R, A in the file unless the red mask says otherwise */
            uint32_t rmask, i;
            memcpy(&rmask, f + 92, 4);
            if (rmask != 0x000000FF) {
                for (i = 0; i < lw * lh; i++) {
                    uint8_t t = f[at + i * 4];
                    f[at + i * 4] = f[at + i * 4 + 2];
                    f[at + i * 4 + 2] = t;
                }
            }
        }
        img->data[level] = f + at;
        img->bytes[level] = bytes;
        at += bytes;
        if (lw == 1 && lh == 1) {
            level++;
            break;
        }
    }
    img->levels = (int)level;
    if (img->levels == 0) {
        SDL_free(f);
        img->file = NULL;
        return 0;
    }
    return 1;
}

static void image_free(TexPackImage *img) {
    SDL_free(img->file);
    img->file = NULL;
}
/* Decode a payload directly from the .unk trailer. No temporary file is created. */
static int load_memory(const uint8_t *data, size_t size, TexPackImage *img) {
    uint8_t *f;
    uint32_t w, h, mips, flags, fourcc, bpp, blk, at = 128, level;
    memset(img, 0, sizeof(*img));
    if (size >= 8 && memcmp(data, "\x89PNG\r\n\x1a\n", 8) == 0) {
        SDL_IOStream *io = SDL_IOFromConstMem(data, size);
        SDL_Surface *png = io != NULL ? SDL_LoadPNG_IO(io, true) : NULL;
        SDL_Surface *rgba;
        uint32_t total = 0, lw, lh, pos = 0, x, y, c;
        int l, levels = 0;
        if (png == NULL) return 0;
        rgba = SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(png);
        if (rgba == NULL || rgba->w <= 0 || rgba->h <= 0 || rgba->w > 8192 || rgba->h > 8192) {
            SDL_DestroySurface(rgba);
            return 0;
        }
        w = (uint32_t)rgba->w; h = (uint32_t)rgba->h;
        for (lw = w, lh = h; levels < TEXPACK_MAX_LEVELS; lw = lw > 1 ? lw / 2 : 1, lh = lh > 1 ? lh / 2 : 1) {
            total += lw * lh * 4; levels++;
            if (lw == 1 && lh == 1) break;
        }
        f = SDL_malloc(total);
        if (f == NULL) { SDL_DestroySurface(rgba); return 0; }
        for (y = 0; y < h; y++) memcpy(f + y * w * 4, (const uint8_t *)rgba->pixels + y * (uint32_t)rgba->pitch, w * 4);
        SDL_DestroySurface(rgba);
        img->file = f; img->w = w; img->h = h; img->format = 0; img->levels = levels;
        for (l = 0, lw = w, lh = h; l < levels; l++) {
            img->data[l] = f + pos; img->bytes[l] = lw * lh * 4;
            if (l + 1 < levels) {
                const uint8_t *src = f + pos;
                uint32_t nw = lw > 1 ? lw / 2 : 1, nh = lh > 1 ? lh / 2 : 1;
                uint8_t *dst = f + pos + lw * lh * 4;
                for (y = 0; y < nh; y++) for (x = 0; x < nw; x++) {
                    uint32_t x0 = x * 2 < lw ? x * 2 : lw - 1, x1 = x * 2 + 1 < lw ? x * 2 + 1 : lw - 1;
                    uint32_t y0 = y * 2 < lh ? y * 2 : lh - 1, y1 = y * 2 + 1 < lh ? y * 2 + 1 : lh - 1;
                    for (c = 0; c < 4; c++) dst[(y * nw + x) * 4 + c] =
                        (uint8_t)((src[(y0 * lw + x0) * 4 + c] + src[(y0 * lw + x1) * 4 + c] +
                                   src[(y1 * lw + x0) * 4 + c] + src[(y1 * lw + x1) * 4 + c] + 2) / 4);
                }
                pos += lw * lh * 4; lw = nw; lh = nh;
            }
        }
        return 1;
    }
    if (size < 128 || memcmp(data, "DDS ", 4) != 0) return 0;
    f = SDL_malloc(size);
    if (f == NULL) return 0;
    memcpy(f, data, size);
    memcpy(&h, f + 12, 4); memcpy(&w, f + 16, 4); memcpy(&mips, f + 28, 4);
    memcpy(&flags, f + 80, 4); memcpy(&fourcc, f + 84, 4); memcpy(&bpp, f + 88, 4);
    if (w == 0 || h == 0 || w > 8192 || h > 8192) { SDL_free(f); return 0; }
    if (mips == 0) mips = 1;
    if ((flags & 4) && fourcc == 0x31545844) { img->format = 1; blk = 8; }
    else if ((flags & 4) && fourcc == 0x33545844) { img->format = 2; blk = 16; }
    else if ((flags & 4) && fourcc == 0x35545844) { img->format = 3; blk = 16; }
    else if (!(flags & 4) && bpp == 32) { img->format = 0; blk = 0; }
    else { SDL_free(f); return 0; }
    img->file = f; img->w = w; img->h = h;
    for (level = 0; level < mips && level < TEXPACK_MAX_LEVELS; level++) {
        uint32_t lw = w >> level ? w >> level : 1, lh = h >> level ? h >> level : 1;
        uint32_t bytes = blk ? ((lw + 3) / 4) * ((lh + 3) / 4) * blk : lw * lh * 4;
        if ((size_t)at + bytes > size) break;
        if (blk == 0) {
            uint32_t rmask, i; memcpy(&rmask, f + 92, 4);
            if (rmask != 0x000000FF) for (i = 0; i < lw * lh; i++) {
                uint8_t t = f[at + i * 4]; f[at + i * 4] = f[at + i * 4 + 2]; f[at + i * 4 + 2] = t;
            }
        }
        img->data[level] = f + at; img->bytes[level] = bytes; at += bytes;
        if (lw == 1 && lh == 1) { level++; break; }
    }
    img->levels = (int)level;
    if (img->levels == 0) { SDL_free(f); memset(img, 0, sizeof(*img)); return 0; }
    return 1;
}

void TexPack_SetStage(int stage_id) {
    char path[512];
    size_t size = 0, tableSize;
    uint8_t *file = NULL;
    const uint8_t *footer, *table;
    uint64_t base, trailer, tableOffset;
    uint32_t count, tableCrc, i;
    if (stage_id == sEmbeddedStage) return;
    memset(&sDebug, 0, sizeof(sDebug));
    sDebug.stageId = stage_id; sDebug.lookupStatus = -1; sDebug.decodeStatus = -1;
    sEmbeddedStage = stage_id;
    sEmbeddedGeneration++;
    if (sEmbeddedGeneration == 0) sEmbeddedGeneration = 1;
    for (i = 0; i < sEmbeddedCount; i++) {
        EmbeddedEntry *e = &sEmbedded[i];
        if (e->active) {
            e->active = 0;
            if (sEmbeddedActiveCount) sEmbeddedActiveCount--;
            if (e->pins == 0) { embedded_image_free(e); e->state = 0; e->source = NULL; e->sourceSize = 0; }
        }
    }
    SDL_free(sEmbeddedFile);
    sEmbeddedFile = NULL;
    if (stage_id < PORT_STAGE_FIRST) return;
    if (!PortStages_Path(stage_id, path, sizeof(path))) {
        sDebug.stageStatus = 1;
        SDL_Log("bt3: stage HD: no path for stage %d", stage_id);
        return;
    }
    SDL_strlcpy(sDebug.path, path, sizeof(sDebug.path));
    file = SDL_LoadFile(path, &size);
    if (file == NULL || size < STAGE_HD_FOOTER_SIZE) {
        sDebug.stageStatus = 2;
        SDL_Log("bt3: stage HD: cannot read %s (size=%zu)", path, size);
        SDL_free(file); return;
    }
    footer = file + size - STAGE_HD_FOOTER_SIZE;
    if (memcmp(footer, "BT3HD01\0", 8) != 0 || stage_hd_u32(footer + 8) != 1 ||
        stage_hd_u32(footer + 12) != STAGE_HD_FOOTER_SIZE) {
        sDebug.stageStatus = 3;
        SDL_Log("bt3: stage HD: footer magic/version invalid in %s", path);
        SDL_free(file); return;
    }
    base = stage_hd_u64(footer + 16); trailer = stage_hd_u64(footer + 24);
    tableOffset = stage_hd_u64(footer + 32); count = stage_hd_u32(footer + 40); tableCrc = stage_hd_u32(footer + 44);
    if (base == 0 || base > size - STAGE_HD_FOOTER_SIZE || trailer != size - base ||
        count == 0 || count > STAGE_HD_MAX_ENTRIES) {
        sDebug.stageStatus = 4;
        SDL_Log("bt3: stage HD: invalid footer ranges base=%llu trailer=%llu count=%u size=%zu",
                (unsigned long long)base, (unsigned long long)trailer, count, size);
        SDL_free(file); return;
    }
    tableSize = (size_t)count * STAGE_HD_ENTRY_SIZE;
    if (tableOffset < base || tableOffset > size - STAGE_HD_FOOTER_SIZE ||
        tableSize > size - STAGE_HD_FOOTER_SIZE - tableOffset) {
        sDebug.stageStatus = 5;
        SDL_Log("bt3: stage HD: invalid table range offset=%llu bytes=%zu base=%llu size=%zu",
                (unsigned long long)tableOffset, tableSize, (unsigned long long)base, size);
        SDL_free(file); return;
    }
    table = file + tableOffset;
    if (stage_hd_crc32(table, tableSize) != tableCrc) {
        sDebug.stageStatus = 6;
        SDL_Log("bt3: stage HD: table CRC invalid in %s", path);
        SDL_free(file); return;
    }
    for (i = 0; i < count; i++) {
        const uint8_t *e = table + (size_t)i * STAGE_HD_ENTRY_SIZE;
        uint64_t off = stage_hd_u64(e + 24), bytes = stage_hd_u64(e + 32);
        uint32_t flags = stage_hd_u32(e + 20);
        if (flags > 1 || bytes == 0 || off < base || off > tableOffset || bytes > tableOffset - off) {
            sDebug.stageStatus = 7;
            SDL_Log("bt3: stage HD: invalid entry %u flags=%u offset=%llu bytes=%llu", i, flags,
                    (unsigned long long)off, (unsigned long long)bytes);
            SDL_free(file); return;
        }
    }
    sEmbeddedFile = file;
    sDebug.stageStatus = 8; sDebug.entries = count;
    sDebug.expectedTextureHash = stage_hd_u64(table);
    sDebug.expectedPaletteHash = stage_hd_u64(table + 8);
    sDebug.expectedBits = stage_hd_u32(table + 16);
    sDebug.expectedPal = stage_hd_u32(table + 20) & 1u;
    for (i = 0; i < count; i++) {
        const uint8_t *e = table + (size_t)i * STAGE_HD_ENTRY_SIZE;
        int slot = embedded_slot();
        EmbeddedEntry *dst;
        if (slot < 0) break;
        dst = &sEmbedded[slot];
        dst->tex = stage_hd_u64(e); dst->clut = stage_hd_u64(e + 8);
        dst->bits = stage_hd_u32(e + 16); dst->pal = (stage_hd_u32(e + 20) & 1) != 0;
        dst->source = file + stage_hd_u64(e + 24); dst->sourceSize = (size_t)stage_hd_u64(e + 32);
        dst->active = 1; dst->state = 0; dst->pins = 0;
        sEmbeddedActiveCount++;
    }
    {
        sDebug.activeEntries = sEmbeddedActiveCount;
        SDL_Log("bt3: stage HD: loaded stage=%d path=%s entries=%u active=%u bytes=%zu",
                stage_id, path, count, sEmbeddedActiveCount, size);
        for (i = 0; i < count; i++) {
            const uint8_t *e = table + (size_t)i * STAGE_HD_ENTRY_SIZE;
            SDL_Log("bt3: stage HD entry[%u]: tex=%016llx clut=%016llx bits=%08x pal=%u payload=%llu",
                    i, (unsigned long long)stage_hd_u64(e), (unsigned long long)stage_hd_u64(e + 8),
                    stage_hd_u32(e + 16), stage_hd_u32(e + 20) & 1u,
                    (unsigned long long)stage_hd_u64(e + 32));
        }
    }
}


static size_t image_bytes(const TexPackImage *img) {
    size_t n = 0;
    int level;
    for (level = 0; level < img->levels; level++) {
        n += img->bytes[level];
    }
    return n;
}


/*
 * Persistent cache for decoded replacement textures only.
 *
 * This stores the already-decoded pixels/mip levels of a texture-pack file. It does
 * not cache GS memory, meshes, animation, collision, render targets, or any stage
 * destruction state. The live GS texture hash is still calculated on every lookup,
 * so a destroyed/changed stage surface cannot be restored from this cache.
 */
extern int Port_Setting(const char *name, int def);

#define TEXPACK_CACHE_VERSION 1
#define TEXPACK_CACHE_LIMIT ((size_t)512 << 20)

typedef struct TexPackCacheHeader {
    char magic[8];
    uint32_t version, w, h, format, levels;
    uint32_t bytes[TEXPACK_MAX_LEVELS];
    uint64_t checksum;
} TexPackCacheHeader;

static int cache_image_valid(const TexPackCacheHeader *h, size_t *total) {
    uint32_t level;
    size_t sum = 0;
    if (h->version != TEXPACK_CACHE_VERSION || h->w == 0 || h->h == 0 ||
        h->w > 8192 || h->h > 8192 || h->format > 3 ||
        h->levels == 0 || h->levels > TEXPACK_MAX_LEVELS) {
        return 0;
    }
    for (level = 0; level < h->levels; level++) {
        uint32_t w = h->w >> level ? h->w >> level : 1;
        uint32_t height = h->h >> level ? h->h >> level : 1;
        size_t expected;
        if (h->format == 0) {
            expected = (size_t)w * height * 4;
        } else {
            size_t block = h->format == 1 ? 8 : 16;
            expected = (size_t)((w + 3) / 4) * ((height + 3) / 4) * block;
        }
        if (expected > UINT32_MAX || h->bytes[level] != expected ||
            sum > TEXPACK_CACHE_LIMIT - expected) {
            return 0;
        }
        sum += expected;
    }
    if (sum == 0 || sum > TEXPACK_CACHE_LIMIT) return 0;
    *total = sum;
    return 1;
}

static int cache_read(const char *cachePath, TexPackImage *img) {
    TexPackCacheHeader h;
    FILE *fp = fopen(cachePath, "rb");
    uint8_t *pixels;
    size_t total, at = 0;
    uint32_t level;
    int ok = 0;
    if (fp == NULL) return 0;
    memset(&h, 0, sizeof(h));
    if (fread(&h, 1, sizeof(h), fp) != sizeof(h) ||
        memcmp(h.magic, "BT3TC01", 7) != 0 || !cache_image_valid(&h, &total)) {
        goto done;
    }
    pixels = SDL_malloc(total);
    if (pixels == NULL) goto done;
    for (level = 0; level < h.levels; level++) {
        if (fread(pixels + at, 1, h.bytes[level], fp) != h.bytes[level]) {
            SDL_free(pixels);
            goto done;
        }
        at += h.bytes[level];
    }
    if (fgetc(fp) != EOF || XXH3_64bits(pixels, total) != h.checksum) {
        SDL_free(pixels);
        goto done;
    }
    img->file = pixels;
    img->w = h.w;
    img->h = h.h;
    img->format = (int)h.format;
    img->levels = (int)h.levels;
    at = 0;
    for (level = 0; level < h.levels; level++) {
        img->data[level] = pixels + at;
        img->bytes[level] = h.bytes[level];
        at += h.bytes[level];
    }
    ok = 1;
done:
    fclose(fp);
    return ok;
}

static void cache_write(const char *cachePath, const TexPackImage *img) {
    TexPackCacheHeader h;
    char tempPath[1024];
    uint8_t *pixels;
    size_t total = image_bytes(img), at = 0;
    uint32_t level;
    FILE *fp;
    if (total == 0 || total > TEXPACK_CACHE_LIMIT ||
        img->levels <= 0 || img->levels > TEXPACK_MAX_LEVELS) {
        return;
    }
    if (!SDL_CreateDirectory("texture_cache")) {
        /* SDL_CreateDirectory may report that the directory already exists. */
        SDL_PathInfo info;
        if (!SDL_GetPathInfo("texture_cache", &info) || info.type != SDL_PATHTYPE_DIRECTORY) return;
    }
    pixels = SDL_malloc(total);
    if (pixels == NULL) return;
    memset(&h, 0, sizeof(h));
    memcpy(h.magic, "BT3TC01", 7);
    h.version = TEXPACK_CACHE_VERSION;
    h.w = img->w;
    h.h = img->h;
    h.format = (uint32_t)img->format;
    h.levels = (uint32_t)img->levels;
    for (level = 0; level < h.levels; level++) {
        if (img->bytes[level] > total - at) {
            SDL_free(pixels);
            return;
        }
        h.bytes[level] = img->bytes[level];
        memcpy(pixels + at, img->data[level], img->bytes[level]);
        at += img->bytes[level];
    }
    if (at != total) {
        SDL_free(pixels);
        return;
    }
    h.checksum = XXH3_64bits(pixels, total);
    if (snprintf(tempPath, sizeof(tempPath), "%s.tmp", cachePath) >= (int)sizeof(tempPath)) {
        SDL_free(pixels);
        return;
    }
    fp = fopen(tempPath, "wb");
    if (fp != NULL) {
        int saved = fwrite(&h, 1, sizeof(h), fp) == sizeof(h) &&
                    fwrite(pixels, 1, total, fp) == total && fflush(fp) == 0;
        if (fclose(fp) != 0) saved = 0;
        if (!saved || rename(tempPath, cachePath) != 0) remove(tempPath);
    }
    SDL_free(pixels);
}

static int load_cached(const char *path, TexPackImage *img) {
    static int enabled = -1;
    void *source;
    size_t sourceSize = 0;
    uint64_t pathHash, sourceHash, key;
    char cachePath[1024];
    int ok;
    if (enabled < 0) enabled = Port_Setting("tex_cache", 0) != 0;
    if (!enabled) return load(path, img);

    /* Hash the actual source bytes so changed/replaced pack files cannot reuse stale pixels. */
    source = SDL_LoadFile(path, &sourceSize);
    if (source == NULL) return load(path, img);
    pathHash = XXH3_64bits(path, strlen(path));
    sourceHash = XXH3_64bits(source, sourceSize);
    key = pathHash ^ (sourceHash + 0x9E3779B97F4A7C15ull + (pathHash << 6) + (pathHash >> 2));
    SDL_free(source);
    if (snprintf(cachePath, sizeof(cachePath), "texture_cache/%016llx.tpc",
                 (unsigned long long)key) >= (int)sizeof(cachePath)) {
        return load(path, img);
    }
    memset(img, 0, sizeof(*img));
    if (cache_read(cachePath, img)) return 1;
    ok = load(path, img);
    if (ok) cache_write(cachePath, img);
    return ok;
}

/* Called with sLock held: a file read, into its entry */
static void store(uint32_t id, int ok, const TexPackImage *img) {
    Entry *e = &sEntries[id];
    if (!ok) {
        e->state = 3;
        return;
    }
    e->img = *img;
    e->held = image_bytes(img);
    e->state = 2;
    sHeld[sHeldCount++] = id;
    sHeldBytes += e->held;
}

static int SDLCALL reader(void *unused) {
    (void)unused;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_LOW);
    for (;;) {
        uint32_t id;
        TexPackImage img;
        int ok;
        SDL_LockMutex(sLock);
        while (sHead == sTail) {
            SDL_WaitCondition(sWake, sLock);
        }
        id = sQueue[sTail++ & (QUEUE - 1)];
        SDL_UnlockMutex(sLock);
        ok = load_cached(sEntries[id].path, &img);
        SDL_LockMutex(sLock);
        store(id, ok, &img);
        SDL_UnlockMutex(sLock);
    }
    return 0;
}

/* Over the budget: the files asked for longest ago leave memory, down to three quarters of it (not `keep`, the one
   just asked for). Only this thread frees them; the reader only adds. Called with sLock held. */
static void trim(uint32_t keep) {
    while (sHeldBytes > sBudget / 4 * 3 && sHeldCount > 1) {
        uint32_t i, old = sHeldCount;
        for (i = 0; i < sHeldCount; i++) {
            if (sHeld[i] != keep && sEntries[sHeld[i]].pins == 0 &&
                (old == sHeldCount || sEntries[sHeld[i]].used < sEntries[sHeld[old]].used)) {
                old = i;
            }
        }
        if (old == sHeldCount) {
            return;
        }
        {
            Entry *e = &sEntries[sHeld[old]];
            image_free(&e->img);
            sHeldBytes -= e->held;
            e->held = 0;
            e->state = 0;
            sHeld[old] = sHeld[--sHeldCount];
        }
    }
}

static int get(int id, TexPackImage *img, int pin) {
    Entry *e;
    int r;

    if (id < 0 || (uint32_t)id >= sCount) {
        return -1;
    }
    if (sSync < 0) {
        const char *mb = getenv("BT3_PACK_MB");
        sSync = getenv("BT3_PACK_SYNC") != NULL && atoi(getenv("BT3_PACK_SYNC")) != 0;
        sBudget = mb != NULL && atoi(mb) > 0 ? (size_t)atoi(mb) << 20 : default_budget();
        sHeld = malloc(sCount * sizeof(uint32_t));
        sLock = SDL_CreateMutex();
        sWake = SDL_CreateCondition();
        if (!sSync && sLock != NULL && sWake != NULL) {
            sReader = SDL_CreateThread(reader, "bt3-texpack", NULL);
        }
        if (sReader == NULL) {
            sSync = 1;
        }
    }
    e = &sEntries[id];
    SDL_LockMutex(sLock);
    e->used = ++sTick;
    if (e->state == 0 && sSync) {
        TexPackImage read;
        int ok = load_cached(e->path, &read);
        store((uint32_t)id, ok, &read);
    } else if (e->state == 0 && sHead - sTail < QUEUE) {
        sQueue[sHead++ & (QUEUE - 1)] = (uint32_t)id;
        e->state = 1;
        SDL_SignalCondition(sWake);
    }
    r = e->state == 2 ? 1 : e->state == 3 ? -1 : 0;
    if (r == 1) {
        if (pin) { e->pins++; }
        *img = e->img;
        trim((uint32_t)id);
    }
    SDL_UnlockMutex(sLock);
    return r;
}


static int embedded_get(int id, TexPackImage *img, int pin) {
    uint32_t index = (uint32_t)(id - TEXPACK_EMBED_ID_BASE);
    EmbeddedEntry *e;
    if (index >= sEmbeddedCount) return -1;
    e = &sEmbedded[index];
    if (!e->active && e->state != 2) return -1;
    if (e->state == 0) {
        size_t held;
        sDebug.decodeStatus = 0;
        if (!e->active || e->source == NULL || !load_memory(e->source, e->sourceSize, &e->img)) {
            sDebug.decodeStatus = 2;
            {
                SDL_Log("bt3: stage HD: payload decode failed index=%u active=%d source=%p bytes=%zu",
                        index, e->active, (const void *)e->source, e->sourceSize);
            }
            e->state = 3; return -1;
        }
        {
            sDebug.decodeStatus = 1; sDebug.imageW = e->img.w; sDebug.imageH = e->img.h;
            SDL_Log("bt3: stage HD: payload decoded index=%u image=%ux%u levels=%d",
                    index, e->img.w, e->img.h, e->img.levels);
        }
        held = image_bytes(&e->img);
        if (held > default_budget() || sEmbeddedHeldBytes > default_budget() - held) {
            sDebug.decodeStatus = 2;
            image_free(&e->img); e->state = 3; return -1;
        }
        e->held = held;
        sEmbeddedHeldBytes += held;
        e->state = 2;
    }
    if (e->state != 2) return -1;
    if (pin) e->pins++;
    *img = e->img;
    return 1;
}

int TexPack_Get(int id, TexPackImage *img) {
    return id >= TEXPACK_EMBED_ID_BASE ? embedded_get(id, img, 0) : get(id, img, 0);
}

int TexPack_GetPinned(int id, TexPackImage *img) {
    return id >= TEXPACK_EMBED_ID_BASE ? embedded_get(id, img, 1) : get(id, img, 1);
}

void TexPack_Release(int id) {
    if (id >= TEXPACK_EMBED_ID_BASE) {
        uint32_t index = (uint32_t)(id - TEXPACK_EMBED_ID_BASE);
        if (index < sEmbeddedCount && sEmbedded[index].pins != 0) {
            EmbeddedEntry *e = &sEmbedded[index];
            e->pins--;
            if (!e->active && e->pins == 0) { embedded_image_free(e); e->state = 0; e->source = NULL; e->sourceSize = 0; }
        }
        return;
    }
    if (id < 0 || (uint32_t)id >= sCount || sLock == NULL) return;
    SDL_LockMutex(sLock);
    if (sEntries[id].pins != 0) sEntries[id].pins--;
    SDL_UnlockMutex(sLock);
}
