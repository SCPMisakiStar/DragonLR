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
static int sStageHdLookupLogged;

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
static int sInitialized; /* the directory index belongs to the GS lifetime, not a GPU backend */

#define TEXPACK_BUDGET ((size_t)256 << 20) /* upper default cap; low-RAM devices use less */
#define QUEUE 4096                          /* files waiting for the reader (a power of two) */
static SDL_Mutex *sLock;
static SDL_Condition *sWake;
static SDL_Thread *sReader;
static uint32_t sQueue[QUEUE], sHead, sTail; /* the reader takes from sTail */
static uint32_t *sHeld, sHeldCount;          /* the entries in memory (state 2) */
static size_t sHeldBytes, sBudget;
static size_t sRuntimeBudget;
static int sRuntimeBudgetValid, sBudgetExplicit;
static unsigned sTick;
static int sSync = -1;
static int sStopping;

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
    {
        size_t dirLen = strlen(dir);
        Entry *entries;
        uint32_t newCap;
        if (dirLen > SIZE_MAX - n - 1) {
            return;
        }
        e.path = malloc(dirLen + n + 1);
        if (e.path == NULL) {
            return;
        }
        memcpy(e.path, dir, dirLen);
        memcpy(e.path + dirLen, name, n + 1);
        if (sCount == sCap) {
            if (sCap == 0) {
                newCap = 4096;
            } else {
                if (sCap > UINT32_MAX / 2) {
                    free(e.path);
                    return;
                }
                newCap = sCap * 2;
            }
            if ((size_t)newCap > SIZE_MAX / sizeof(*entries)) {
                free(e.path);
                return;
            }
            entries = realloc(sEntries, (size_t)newCap * sizeof(*entries));
            if (entries == NULL) {
                free(e.path);
                return;
            }
            sEntries = entries;
            sCap = newCap;
        }
    }
    sEntries[sCount++] = e;
}

static SDL_EnumerationResult SDLCALL walk(void *userdata, const char *dir, const char *name) {
    size_t dirLen = strlen(dir), nameLen = strlen(name), n;
    char *path;
    SDL_PathInfo info;

    (void)userdata;
    if (dirLen > SIZE_MAX - nameLen - 2) {
        return SDL_ENUM_CONTINUE;
    }
    n = dirLen + nameLen + 2;
    path = malloc(n);
    if (path == NULL) {
        return SDL_ENUM_CONTINUE;
    }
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

static void discard_index(void) {
    uint32_t i;
    for (i = 0; i < sCount; i++) {
        free(sEntries[i].path);
    }
    free(sEntries);
    free(sBucket);
    sEntries = NULL;
    sBucket = NULL;
    sCount = sCap = sBuckets = 0;
}

void TexPack_Init(void) {
    /* GsGpu_Init may run again after a device/backend reset. The decoded-image index
       is CPU-side state and must not be enumerated or allocated twice in that lifetime. */
    if (sInitialized) {
        return;
    }
    sInitialized = 1;
    const char *root = getenv("BT3_TEXTURES") != NULL ? getenv("BT3_TEXTURES") : "textures";
    size_t n = strlen(root);
    char *dir;
    uint32_t i, dup = 0;
    SDL_PathInfo info;

    if (root[0] == '\0' || n > SIZE_MAX - 2) {
        return;
    }
    dir = malloc(n + 2);
    if (dir == NULL) {
        return;
    }
    if (!SDL_GetPathInfo(root, &info) || info.type != SDL_PATHTYPE_DIRECTORY) {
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
    if (sCount > UINT32_MAX / 2) {
        discard_index();
        return;
    }
    for (sBuckets = 1024; sBuckets < sCount * 2;) {
        if (sBuckets > UINT32_MAX / 2) {
            discard_index();
            return;
        }
        sBuckets *= 2;
    }
    sBucket = calloc(sBuckets, sizeof(uint32_t));
    if (sBucket == NULL) {
        discard_index();
        return;
    }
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
                if (!sStageHdLookupLogged) {
                    sStageHdLookupLogged = 1;
                    SDL_Log("bt3: stage HD lookup stage=%d: %s actual tex=%016llx pal=%016llx fullpal=%016llx bits=%08x used=%u..%u tbp=%x tbw=%u cbp=%x tcc=%u; expected tex=%016llx pal=%016llx bits=%08x palflag=%u; embedded=%d active=%u",
                            sEmbeddedStage, embedded >= 0 ? "MATCH" : "MISS",
                            (unsigned long long)tex, (unsigned long long)paletteHash,
                            (unsigned long long)fullPaletteHash, bits, lo, hi, tbp, tbw, cbp, tcc,
                            (unsigned long long)sDebug.expectedTextureHash,
                            (unsigned long long)sDebug.expectedPaletteHash,
                            sDebug.expectedBits, sDebug.expectedPal, embedded, sEmbeddedActiveCount);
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
    SDL_Surface *png = SDL_LoadPNG(path), *pixels;
    uint32_t w, h, total = 0, lw, lh, at = 0, x, y, c;
    int level, levels = 0;
    uint8_t *f;

    if (png == NULL) {
        return 0;
    }
    /* PNG decoders commonly produce RGBA32 already. Reuse that surface instead
       of allocating a second full-size converted surface before building mips. */
    if (png->format == SDL_PIXELFORMAT_RGBA32) {
        pixels = png;
    } else {
        pixels = SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(png);
    }
    if (pixels == NULL || pixels->w <= 0 || pixels->h <= 0 ||
        pixels->w > 8192 || pixels->h > 8192 ||
        pixels->pitch < pixels->w * 4) {
        SDL_DestroySurface(pixels);
        return 0;
    }
    w = (uint32_t)pixels->w;
    h = (uint32_t)pixels->h;
    for (lw = w, lh = h; levels < TEXPACK_MAX_LEVELS; lw = lw > 1 ? lw / 2 : 1, lh = lh > 1 ? lh / 2 : 1) {
        total += lw * lh * 4;
        levels++;
        if (lw == 1 && lh == 1) {
            break;
        }
    }
    f = SDL_malloc(total);
    if (f == NULL) {
        SDL_DestroySurface(pixels);
        return 0;
    }
    if ((uint32_t)pixels->pitch == w * 4) {
        /* Tight RGBA rows are contiguous: copy the base level in one operation. */
        memcpy(f, pixels->pixels, (size_t)w * h * 4);
    } else {
        /* Preserve row boundaries when SDL supplies padded rows. */
        for (y = 0; y < h; y++) {
            memcpy(f + (size_t)y * w * 4,
                   (const uint8_t *)pixels->pixels + (size_t)y * pixels->pitch,
                   (size_t)w * 4);
        }
    }
    SDL_DestroySurface(pixels);
    img->file = f;
    img->allocation_bytes = total;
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
    uint32_t headerSize, pfSize, caps, pfFlags, rmask, gmask, bmask, amask;

    memset(img, 0, sizeof(*img));
    if (strlen(path) > 4 && SDL_strcasecmp(path + strlen(path) - 4, ".png") == 0) {
        return load_png(path, img);
    }
    f = SDL_LoadFile(path, &size);
    if (f == NULL || size < 128 || memcmp(f, "DDS ", 4) != 0) {
        SDL_free(f);
        return 0;
    }
    memcpy(&headerSize, f + 4, 4);
    memcpy(&flags, f + 8, 4);
    memcpy(&h, f + 12, 4);
    memcpy(&w, f + 16, 4);
    memcpy(&mips, f + 28, 4);
    memcpy(&pfSize, f + 76, 4);
    memcpy(&pfFlags, f + 80, 4);
    memcpy(&fourcc, f + 84, 4);
    memcpy(&bpp, f + 88, 4);
    memcpy(&rmask, f + 92, 4);
    memcpy(&gmask, f + 96, 4);
    memcpy(&bmask, f + 100, 4);
    memcpy(&amask, f + 104, 4);
    memcpy(&caps, f + 108, 4);
    /* Only accept a standard 124-byte DDS header and a 32-byte pixel-format
       descriptor. Require the fields this loader consumes to be present. */
    if (headerSize != 124 || pfSize != 32 ||
        (flags & 0x1007u) != 0x1007u || (caps & 0x1000u) == 0 ||
        w == 0 || h == 0 || w > 8192 || h > 8192) {
        SDL_free(f);
        return 0;
    }
    if (mips == 0) {
        mips = 1;
    }
    if ((pfFlags & 4u) && fourcc == 0x31545844) { img->format = 1; blk = 8; }        /* DXT1 */
    else if ((pfFlags & 4u) && fourcc == 0x33545844) { img->format = 2; blk = 16; }  /* DXT3 */
    else if ((pfFlags & 4u) && fourcc == 0x35545844) { img->format = 3; blk = 16; }  /* DXT5 */
    else if ((pfFlags & 0x40u) && !(pfFlags & 4u) && bpp == 32 &&
             gmask == 0x0000FF00u &&
             ((rmask == 0x00FF0000u && bmask == 0x000000FFu) ||
              (rmask == 0x000000FFu && bmask == 0x00FF0000u)) &&
             (amask == 0u || amask == 0xFF000000u)) {
        img->format = 0;
        blk = 0;
    }
    else {
        SDL_free(f);
        return 0;
    }
    img->file = f;
    img->allocation_bytes = size;
    img->w = w;
    img->h = h;
    for (level = 0; level < mips && level < TEXPACK_MAX_LEVELS; level++) {
        uint32_t lw = w >> level ? w >> level : 1, lh = h >> level ? h >> level : 1;
        uint32_t bytes = blk ? ((lw + 3) / 4) * ((lh + 3) / 4) * blk : lw * lh * 4;
        if ((size_t)bytes > size - at) {
            break;
        }
        if (blk == 0) { /* plain pixels: B, G, R, A in the file unless the red mask says otherwise */
            uint32_t i;
            if (rmask == 0x00FF0000u) {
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
    img->allocation_bytes = 0;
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
        img->file = f; img->allocation_bytes = total; img->w = w; img->h = h; img->format = 0; img->levels = levels;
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
    img->file = f; img->allocation_bytes = size; img->w = w; img->h = h;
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
    uint32_t count, tableCrc, i, thumbnailCount = 0;
    if (stage_id == sEmbeddedStage) return;
    memset(&sDebug, 0, sizeof(sDebug));
    sStageHdLookupLogged = 0;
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
        if ((flags > 1 && flags != 2) || bytes == 0 || off < base || off > tableOffset || bytes > tableOffset - off) {
            sDebug.stageStatus = 7;
            SDL_Log("bt3: stage HD: invalid entry %u flags=%u offset=%llu bytes=%llu", i, flags,
                    (unsigned long long)off, (unsigned long long)bytes);
            SDL_free(file); return;
        }
        if (flags == 2) {
            const uint8_t *png = file + off;
            if (++thumbnailCount > 1 || stage_hd_u64(e) != 0 || stage_hd_u64(e + 8) != 0 ||
                stage_hd_u32(e + 16) != 0 || bytes < 24 || bytes > 8u * 1024u * 1024u ||
                memcmp(png, "\x89PNG\r\n\x1a\n", 8) != 0 || memcmp(png + 12, "IHDR", 4) != 0 ||
                ((uint32_t)png[16] << 24 | (uint32_t)png[17] << 16 | (uint32_t)png[18] << 8 | png[19]) != 640 ||
                ((uint32_t)png[20] << 24 | (uint32_t)png[21] << 16 | (uint32_t)png[22] << 8 | png[23]) != 360) {
                sDebug.stageStatus = 7;
                SDL_Log("bt3: stage HD: invalid embedded thumbnail entry %u", i);
                SDL_free(file); return;
            }
        }
    }
    sEmbeddedFile = file;
    sDebug.stageStatus = 8; sDebug.entries = count;
    for (i = 0; i < count; i++) {
        const uint8_t *e = table + (size_t)i * STAGE_HD_ENTRY_SIZE;
        if (stage_hd_u32(e + 20) != 2) {
            sDebug.expectedTextureHash = stage_hd_u64(e);
            sDebug.expectedPaletteHash = stage_hd_u64(e + 8);
            sDebug.expectedBits = stage_hd_u32(e + 16);
            sDebug.expectedPal = stage_hd_u32(e + 20) & 1u;
            break;
        }
    }
    for (i = 0; i < count; i++) {
        const uint8_t *e = table + (size_t)i * STAGE_HD_ENTRY_SIZE;
        int slot;
        EmbeddedEntry *dst;
        if (stage_hd_u32(e + 20) == 2) continue;
        slot = embedded_slot();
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


static size_t image_payload_bytes(const TexPackImage *img) {
    size_t n = 0;
    int level;
    if (img == NULL || img->levels <= 0 || img->levels > TEXPACK_MAX_LEVELS) {
        return 0;
    }
    for (level = 0; level < img->levels; level++) {
        if ((size_t)img->bytes[level] > SIZE_MAX - n) {
            return 0;
        }
        n += img->bytes[level];
    }
    return n;
}


/* Bytes retained by the backing allocation, including DDS headers and unused trailing data. */
static size_t image_allocation_bytes(const TexPackImage *img) {
    return img != NULL && img->allocation_bytes != 0 ? img->allocation_bytes : image_payload_bytes(img);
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
        /* A mip chain may be partial, but it cannot continue after reaching 1x1. */
        if (level > 0 && (h->w >> (level - 1) <= 1) && (h->h >> (level - 1) <= 1)) {
            return 0;
        }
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
        memcmp(h.magic, "BT3TC01", 7) != 0 || h.magic[7] != 0 || !cache_image_valid(&h, &total)) {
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
    if (fgetc(fp) != EOF || ferror(fp) || !feof(fp) ||
        XXH3_64bits(pixels, total) != h.checksum) {
        SDL_free(pixels);
        goto done;
    }
    img->file = pixels;
    img->allocation_bytes = total;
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
    size_t total = image_payload_bytes(img), at = 0;
    uint32_t level;
    FILE *fp;
    if (total == 0 || total > TEXPACK_CACHE_LIMIT ||
        img->levels <= 0 || img->levels > TEXPACK_MAX_LEVELS ||
        img->data[0] == NULL) {
        return;
    }
    if (!SDL_CreateDirectory("texture_cache")) {
        /* SDL_CreateDirectory may report that the directory already exists. */
        SDL_PathInfo info;
        if (!SDL_GetPathInfo("texture_cache", &info) || info.type != SDL_PATHTYPE_DIRECTORY) return;
    }
    memset(&h, 0, sizeof(h));
    memcpy(h.magic, "BT3TC01", 7);
    h.version = TEXPACK_CACHE_VERSION;
    h.w = img->w;
    h.h = img->h;
    h.format = (uint32_t)img->format;
    h.levels = (uint32_t)img->levels;
    for (level = 0; level < h.levels; level++) {
        if (img->data[level] == NULL || img->data[level] != img->data[0] + at ||
            img->bytes[level] > total - at) return;
        h.bytes[level] = img->bytes[level];
        at += img->bytes[level];
    }
    if (at != total) return;
    {
        size_t validatedTotal;
        if (!cache_image_valid(&h, &validatedTotal) || validatedTotal != total) return;
    }
    /* The decoded levels already occupy one contiguous allocation. Hash them in
       place and write each level directly, avoiding a second full-size pixel copy. */
    h.checksum = XXH3_64bits(img->data[0], total);
    if (snprintf(tempPath, sizeof(tempPath), "%s.tmp", cachePath) >= (int)sizeof(tempPath)) return;
    fp = fopen(tempPath, "wb");
    if (fp != NULL) {
        int saved = fwrite(&h, 1, sizeof(h), fp) == sizeof(h);
        for (level = 0; saved && level < h.levels; level++) {
            saved = fwrite(img->data[level], 1, img->bytes[level], fp) == img->bytes[level];
        }
        if (saved && fflush(fp) != 0) saved = 0;
        if (fclose(fp) != 0) saved = 0;
        if (!saved || rename(tempPath, cachePath) != 0) remove(tempPath);
    }
}

/* Hash source files incrementally: cache validation should not allocate a second
   full-file buffer just to calculate the key. The streaming digest matches XXH3_64bits. */
static int hash_file(const char *path, uint64_t *hash) {
    FILE *fp = fopen(path, "rb");
    XXH3_state_t state;
    uint8_t buffer[16 * 1024];
    size_t n;
    int ok = 1;

    if (fp == NULL) return 0;
    XXH3_64bits_reset(&state);
    while ((n = fread(buffer, 1, sizeof(buffer), fp)) != 0) {
        XXH3_64bits_update(&state, buffer, n);
    }
    if (ferror(fp)) ok = 0;
    if (fclose(fp) != 0) ok = 0;
    if (!ok) return 0;
    *hash = XXH3_64bits_digest(&state);
    return 1;
}

static int load_cached(const char *path, TexPackImage *img) {
    uint64_t pathHash, sourceHash, key;
    char cachePath[1024];
    int ok;
    /* Read at each load, not once: the settings window's switch applies to the next texture at once. */
    if (Port_Setting("tex_cache", 0) == 0) return load(path, img);

    /* Hash the actual source bytes so changed/replaced pack files cannot reuse stale pixels. */
    if (!hash_file(path, &sourceHash)) return load(path, img);
    pathHash = XXH3_64bits(path, strlen(path));
    key = pathHash ^ (sourceHash + 0x9E3779B97F4A7C15ull + (pathHash << 6) + (pathHash >> 2));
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

/* Called with sLock held. */
static void trim(uint32_t keep);

/* Called with sLock held: a file read, into its entry */
static void store(uint32_t id, int ok, const TexPackImage *img) {
    Entry *e = &sEntries[id];
    if (!ok) {
        e->state = 3;
        return;
    }
    e->img = *img;
    e->held = image_allocation_bytes(img);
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
        while (sHead == sTail && !sStopping) {
            SDL_WaitCondition(sWake, sLock);
        }
        if (sStopping) {
            SDL_UnlockMutex(sLock);
            break;
        }
        id = sQueue[sTail++ & (QUEUE - 1)];
        SDL_UnlockMutex(sLock);
        ok = load_cached(sEntries[id].path, &img);
        SDL_LockMutex(sLock);
        store(id, ok, &img);
        /* Async completions must participate in the cache budget immediately;
           otherwise a burst can accumulate decoded images until the next Get. */
        trim(UINT32_MAX);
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

    if (img == NULL || id < 0 || (uint32_t)id >= sCount) {
        return -1;
    }
    if (sSync < 0) {
        const char *mb = getenv("BT3_PACK_MB");
        int configuredMB = mb != NULL ? atoi(mb) : 0;
        sSync = getenv("BT3_PACK_SYNC") != NULL && atoi(getenv("BT3_PACK_SYNC")) != 0;
        sBudgetExplicit = configuredMB > 0;
        sBudget = sBudgetExplicit ? (size_t)configuredMB << 20 :
                  sRuntimeBudgetValid ? sRuntimeBudget : default_budget();
        if ((size_t)sCount > SIZE_MAX / sizeof(*sHeld)) {
            sSync = 1;
            return -1;
        }
        sHeld = malloc((size_t)sCount * sizeof(*sHeld));
        if (sHeld == NULL) {
            /* Keep the original game texture when the optional pack index cannot fit. */
            sSync = 1;
            return -1;
        }
        sLock = SDL_CreateMutex();
        if (sLock == NULL) {
            free(sHeld);
            sHeld = NULL;
            sSync = 1;
            return -1;
        }
        sWake = SDL_CreateCondition();
        if (!sSync && sWake != NULL) {
            sReader = SDL_CreateThread(reader, "bt3-texpack", NULL);
        }
        if (sReader == NULL) {
            /* Missing worker/condition: load synchronously using the valid mutex. */
            sSync = 1;
        }
    }
    if (sLock == NULL || sHeld == NULL) {
        return -1;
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
        held = image_allocation_bytes(&e->img);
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

/* Update the advisory decoded-image cache budget. BT3_PACK_MB remains an
   explicit override; callers apply runtime changes only at a renderer-safe point. */
void TexPack_SetBudget(size_t budget) {
    SDL_Mutex *lock = sLock;
    if (budget == 0) {
        return;
    }
    if (lock != NULL) {
        SDL_LockMutex(lock);
    }
    sRuntimeBudget = budget;
    sRuntimeBudgetValid = 1;
    if (lock != NULL) {
        if (sSync >= 0 && !sBudgetExplicit) {
            sBudget = budget;
            /* Apply a reduced runtime budget immediately at this renderer-safe
               call site; trim() retains pinned uploads and the least-recent
               unpinned image only when it is the sole remaining entry. */
            trim(UINT32_MAX);
        }
        SDL_UnlockMutex(lock);
    }
}

/* Called only after the render backend has reached frameEnd. Entries pinned by a
   pending upload are deliberately retained; queued reads are not in sHeld yet. */
void TexPack_TrimUnpinned(void) {
    uint32_t i = 0;
    if (sLock == NULL) {
        return;
    }
    SDL_LockMutex(sLock);
    while (i < sHeldCount) {
        uint32_t id = sHeld[i];
        Entry *e = &sEntries[id];
        if (e->pins != 0) {
            i++;
            continue;
        }
        image_free(&e->img);
        sHeldBytes -= e->held;
        e->held = 0;
        e->state = 0;
        sHeld[i] = sHeld[--sHeldCount];
    }
    SDL_UnlockMutex(sLock);
}


/* Stop the background reader before releasing entry paths and decoded images.
   The caller has already stopped the renderer and released every upload pin. */
void TexPack_Quit(void) {
    uint32_t i;
    if (sLock != NULL) {
        SDL_LockMutex(sLock);
        sStopping = 1;
        if (sWake != NULL) SDL_SignalCondition(sWake);
        SDL_UnlockMutex(sLock);
    }
    if (sReader != NULL) {
        SDL_WaitThread(sReader, NULL);
        sReader = NULL;
    }
    if (sLock != NULL) SDL_LockMutex(sLock);
    for (i = 0; i < sCount; i++) {
        image_free(&sEntries[i].img);
        free(sEntries[i].path);
        sEntries[i].path = NULL;
        sEntries[i].held = 0;
        sEntries[i].pins = 0;
        sEntries[i].state = 0;
    }
    free(sEntries); sEntries = NULL;
    free(sBucket); sBucket = NULL;
    free(sHeld); sHeld = NULL;
    sCount = sCap = sBuckets = sHeldCount = 0;
    sHeldBytes = sBudget = sRuntimeBudget = 0;
    sRuntimeBudgetValid = sBudgetExplicit = 0;
    sHead = sTail = sTick = 0;
    if (sLock != NULL) SDL_UnlockMutex(sLock);
    if (sWake != NULL) SDL_DestroyCondition(sWake);
    if (sLock != NULL) SDL_DestroyMutex(sLock);
    sWake = NULL;
    sLock = NULL;
    sSync = -1;
    sStopping = 0;
    sInitialized = 0;
}
