/* The manifest of stages added from outside the disc (see plat_stages.h). Runs before the game's menus: the ids,
   the display names and the file aliases the game and the file layer use all come from here. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "plat_stages.h"

/* The added stages' models: files 70000.. of the second archive, past its end (65,201 files); the same number
   as PORT_ADDED_STAGE_FILE in src/battle/battle_load.c. */
#define PORT_STAGE_FILE_INDEX 70000

char gPortStageNames[PORT_STAGE_MAX][64];
int gPortExtraStageCount;
int gPortExtraStages[PORT_STAGE_MAX];

typedef struct StageAlias {
    char rel[48];   /* the path the game asks for, under the data root */
    char target[256]; /* where it is served from */
} StageAlias;

static StageAlias sAliases[PORT_STAGE_MAX * 2];
static int sAliasCount;
static int sDone;
static long sLargest; /* the largest added stage file */

/* The game loads every stage of a battle into one buffer of 0x6CB800 bytes (BTL_STAGE_BUF_SIZE), sized for the
   disc's stages on a console with 32 MB. A stage made for the port can be larger: the buffer then is as large as
   the largest added stage, up to PORT_STAGE_BUF_MAX (it comes out of the game's own 28 MB heap, which a battle
   also needs for its fighters). With no larger stage installed, and in an online session (where added stages are
   not offered), it is the game's own size, so nothing about the game's memory changes. BT3_STAGE_BUF=<bytes>
   names a size (testing: a stage put in a disc stage's place through the mods folder). */
#define PORT_STAGE_BUF_GAME 0x6CB800
#define PORT_STAGE_BUF_MAX 0x4000000 /* 64 MB: a larger buffer than the game's is not in its heap (Port_GameBigAlloc) */
static int sShared; /* the first folder exists */
static char sDir[256]; /* the folder the stages are in (plat_extras.c) */
static char sFiles[PORT_STAGE_MAX][128];
/* A second folder, private to the app (BT3_STAGES_PRIVATE): the maps the launcher downloaded. Read like the first one,
   after it; a file of the same name in the first folder wins. */
static char sPrivDir[256];
static unsigned char sPriv[PORT_STAGE_MAX]; /* 1: this stage's file is in sPrivDir */
static int sAddPriv;                        /* add_stage: the file being added is in sPrivDir */

extern int PortExtras_Dir(const char *kind, const char *env, char *out, unsigned size);
extern int PortExtras_Scan(const char *dir, const char *ext, char names[][128], int max);
extern void PortExtras_NameFromFile(const char *file, char *name, unsigned size);

void PortStages_Init(void);

const char *PortStages_Dir(void) {
    PortStages_Init(); /* (the overlay may ask before the game has started) */
    return sDir;
}

static const char *data_root(void) {
    const char *r = getenv("BT3_DATA");
    return r != NULL ? r : "gamedata";
}

/* BT3HD01: optional texture payloads appended to a custom .unk. The game must see only the original prefix.
   The table CRC and every payload range are checked before accepting the trailer; unknown/corrupt trailers are
   treated as ordinary file bytes rather than changing the behaviour of existing maps. */
#define STAGE_HD_FOOTER_SIZE 48
#define STAGE_HD_ENTRY_SIZE 40
#define STAGE_HD_MAX_ENTRIES 256

static uint32_t stage_hd_u32(const unsigned char *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
static uint64_t stage_hd_u64(const unsigned char *p) {
    return (uint64_t)stage_hd_u32(p) | (uint64_t)stage_hd_u32(p + 4) << 32;
}
static uint32_t stage_hd_crc32(const unsigned char *p, size_t n) {
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    for (i = 0; i < n; i++) {
        unsigned k;
        crc ^= p[i];
        for (k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

long PortStages_GameSize(FILE *fp, long physical_size) {
    unsigned char footer[STAGE_HD_FOOTER_SIZE];
    unsigned char table[STAGE_HD_MAX_ENTRIES * STAGE_HD_ENTRY_SIZE];
    uint64_t base, trailer, table_offset;
    uint32_t count, table_crc, i;
    long restore;
    size_t table_size;
    if (fp == NULL || physical_size < STAGE_HD_FOOTER_SIZE) return physical_size;
    restore = ftell(fp);
    if (fseek(fp, physical_size - STAGE_HD_FOOTER_SIZE, SEEK_SET) != 0 ||
        fread(footer, 1, sizeof(footer), fp) != sizeof(footer)) goto invalid;
    if (memcmp(footer, "BT3HD01\0", 8) != 0 || stage_hd_u32(footer + 8) != 1 ||
        stage_hd_u32(footer + 12) != STAGE_HD_FOOTER_SIZE) goto invalid;
    base = stage_hd_u64(footer + 16);
    trailer = stage_hd_u64(footer + 24);
    table_offset = stage_hd_u64(footer + 32);
    count = stage_hd_u32(footer + 40);
    table_crc = stage_hd_u32(footer + 44);
    if (base == 0 || base > (uint64_t)(physical_size - STAGE_HD_FOOTER_SIZE) ||
        trailer != (uint64_t)physical_size - base || count == 0 || count > STAGE_HD_MAX_ENTRIES) goto invalid;
    table_size = (size_t)count * STAGE_HD_ENTRY_SIZE;
    if (table_offset < base || table_offset > (uint64_t)(physical_size - STAGE_HD_FOOTER_SIZE) ||
        table_size > (uint64_t)(physical_size - STAGE_HD_FOOTER_SIZE) - table_offset) goto invalid;
    if (fseek(fp, (long)table_offset, SEEK_SET) != 0 || fread(table, 1, table_size, fp) != table_size ||
        stage_hd_crc32(table, table_size) != table_crc) goto invalid;
    for (i = 0; i < count; i++) {
        const unsigned char *e = table + (size_t)i * STAGE_HD_ENTRY_SIZE;
        uint64_t offset = stage_hd_u64(e + 24), bytes = stage_hd_u64(e + 32);
        if (bytes == 0 || offset < base || offset > table_offset || bytes > table_offset - offset) goto invalid;
    }
    if (restore >= 0) fseek(fp, restore, SEEK_SET);
    return (long)base;
invalid:
    if (restore >= 0) fseek(fp, restore, SEEK_SET);
    return physical_size;
}

static char *trim(char *s) {
    char *e;
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) {
        *--e = '\0';
    }
    return s;
}

/* Adds one added stage: its next id, its display name, and the file aliases it needs. */
static void add_stage(const char *file, const char *name) {
    int id, i;

    if (gPortExtraStageCount >= PORT_STAGE_MAX) {
        fprintf(stderr, "bt3: stages: more than %d added maps, the rest are ignored\n", PORT_STAGE_MAX);
        return;
    }
    for (i = 0; i < gPortExtraStageCount; i++) {
        if (strcmp(sFiles[i], file) == 0) {
            return; /* (in the list and found in the folder: once) */
        }
    }
    {
        /* its size decides the buffer the game loads stages into (Port_StageBufSize) */
        char path[512];
        FILE *fp;
        long size = 0;
        snprintf(path, sizeof(path), "%s/%s", sAddPriv ? sPrivDir : sDir, file);
        fp = fopen(path, "rb");
        if (fp != NULL) {
            fseek(fp, 0, SEEK_END);
            size = PortStages_GameSize(fp, ftell(fp));
            fclose(fp);
        }
        if (size > PORT_STAGE_BUF_MAX) {
            fprintf(stderr, "bt3: stages: %s is %ld bytes, more than the %d a stage can have here: left out\n", file, size, PORT_STAGE_BUF_MAX);
            return;
        }
        if (size > sLargest) {
            sLargest = size;
        }
    }
    i = gPortExtraStageCount;
    snprintf(sFiles[i], sizeof(sFiles[i]), "%s", file);
    sPriv[i] = (unsigned char)(sAddPriv != 0);
    id = PORT_STAGE_FIRST + i;
    snprintf(gPortStageNames[i], 64, "%s", name);
    gPortExtraStages[i] = id;

    /* Its model: the game asks for a file id of the stage's own, 70000 + n past the start of the second archive
       (battle_load.c, PORT_ADDED_STAGE_FILE), where the disc has nothing. (It used to be 0x171 + stage, which is
       also the split-screen model of a disc stage from the fourth added stage on; and a second redirection, for
       a sound bank at 0x14E + stage, took the place of the disc stages' own models, the first added stage that
       of stage 1: with a stage added, a one-player fight on that disc stage was given the wrong file.) */
    snprintf(sAliases[sAliasCount].rel, sizeof(sAliases[sAliasCount].rel), "pzs3us2/%05d.bin", PORT_STAGE_FILE_INDEX + i);
    snprintf(sAliases[sAliasCount].target, sizeof(sAliases[sAliasCount].target), "%s/%s", sAddPriv ? sPrivDir : sDir, file);
    sAliasCount++;

    gPortExtraStageCount++;
}

/* No manifest: the old comma-separated BT3_EXTRA_STAGES=0x24,0x25 still names the ids (aliases then come from
   BT3_FILE_ALIAS, which plat_file.c reads). Kept so the tests and a manual run still work. */
static void from_env(void) {
    const char *p = getenv("BT3_EXTRA_STAGES");

    while (p != NULL && *p != '\0' && gPortExtraStageCount < PORT_STAGE_MAX) {
        char *end;
        long id = strtol(p, &end, 0);
        if (end == p) {
            break;
        }
        gPortExtraStages[gPortExtraStageCount] = (int)id;
        gPortStageNames[gPortExtraStageCount][0] = '\0';
        gPortExtraStageCount++;
        p = end;
        while (*p == ',' || *p == ' ') {
            p++;
        }
    }
}

void PortStages_Init(void) {
    char path[512];
    char line[256];
    FILE *fp;

    if (sDone) {
        return;
    }
    sDone = 1;
    {
        const char *priv = getenv("BT3_STAGES_PRIVATE");
        sPrivDir[0] = '\0';
        if (priv != NULL && priv[0] != '\0') {
            snprintf(sPrivDir, sizeof(sPrivDir), "%s", priv);
        }
    }
    sShared = PortExtras_Dir("stages", "BT3_STAGES", sDir, sizeof(sDir));
    if (!sShared && sPrivDir[0] == '\0') {
        from_env();
        if (gPortExtraStageCount > 0) {
            fprintf(stderr, "bt3: stages: %d from BT3_EXTRA_STAGES (no stages folder)\n", gPortExtraStageCount);
        }
        return;
    }
    /* the list first (its names and its order), then whatever else is in the folder, by name */
    snprintf(path, sizeof(path), "%s/maps.txt", sDir);
    fp = sShared ? fopen(path, "rb") : NULL;
    while (fp != NULL && fgets(line, sizeof(line), fp) != NULL) {
        char *bar, *file;
        if (line[0] == '\0' || line[0] == '#' || line[0] == '\n' || line[0] == '\r') {
            continue;
        }
        bar = strchr(line, '|');
        if (bar == NULL) {
            continue;
        }
        *bar = '\0';
        file = trim(line);
        add_stage(file, trim(bar + 1));
    }
    if (fp != NULL) {
        fclose(fp);
    }
    {
        static char found[PORT_STAGE_MAX][128];
        int n = sShared ? PortExtras_Scan(sDir, ".unk", found, PORT_STAGE_MAX) : 0, k;
        for (k = 0; k < n; k++) {
            char name[64];
            PortExtras_NameFromFile(found[k], name, sizeof(name));
            add_stage(found[k], name);
        }
        if (sPrivDir[0] != '\0') {
            int before = gPortExtraStageCount;
            n = PortExtras_Scan(sPrivDir, ".unk", found, PORT_STAGE_MAX);
            sAddPriv = 1;
            for (k = 0; k < n; k++) {
                char name[64];
                PortExtras_NameFromFile(found[k], name, sizeof(name));
                add_stage(found[k], name);
            }
            sAddPriv = 0;
            fprintf(stderr, "bt3: stages: %d from the app's private folder\n", gPortExtraStageCount - before);
        }
    }
    if (gPortExtraStageCount > 0) {
        fprintf(stderr, "bt3: stages: %d added from %s\n", gPortExtraStageCount, sDir);
    }
}

int PortStages_Count(void) {
    return gPortExtraStageCount;
}

const char *PortStages_Name(int index) {
    if (index < 0 || index >= gPortExtraStageCount) {
        return "";
    }
    return gPortStageNames[index];
}

int PortStages_Alias(const char *rel, char *out, unsigned n) {
    int i;
    for (i = 0; i < sAliasCount; i++) {
        if (strcmp(sAliases[i].rel, rel) == 0) {
            snprintf(out, n, "%s", sAliases[i].target);
            return 1;
        }
    }
    return 0;
}

int PortStages_Path(int stage_id, char *out, unsigned n) {
    int index = stage_id - PORT_STAGE_FIRST;
    PortStages_Init();
    const char *dir = index >= 0 && index < PORT_STAGE_MAX && sPriv[index] ? sPrivDir : sDir;
    if (index < 0 || index >= gPortExtraStageCount || dir[0] == '\0' || sFiles[index][0] == '\0') {
        return 0;
    }
    snprintf(out, n, "%s/%s", dir, sFiles[index]);
    return 1;
}

/* Copies the embedded stage thumbnail without exposing trailer bytes to the game's file layer. */
int PortStages_ReadThumbnail(int stage_id, unsigned char **data, size_t *size) {
    char path[512];
    FILE *fp = NULL;
    unsigned char footer[STAGE_HD_FOOTER_SIZE];
    unsigned char table[STAGE_HD_MAX_ENTRIES * STAGE_HD_ENTRY_SIZE];
    unsigned char entry[STAGE_HD_ENTRY_SIZE];
    unsigned char *png = NULL;
    uint64_t base, trailer, table_offset, offset, bytes;
    uint32_t count, table_crc, i, found = 0;
    long physical_size;
    size_t table_size;
    int ok = 0;

    if (data == NULL || size == NULL) return 0;
    *data = NULL;
    *size = 0;
    if (!PortStages_Path(stage_id, path, sizeof(path))) return 0;
    fp = fopen(path, "rb");
    if (fp == NULL || fseek(fp, 0, SEEK_END) != 0) goto done;
    physical_size = ftell(fp);
    if (physical_size < STAGE_HD_FOOTER_SIZE ||
        fseek(fp, physical_size - STAGE_HD_FOOTER_SIZE, SEEK_SET) != 0 ||
        fread(footer, 1, sizeof(footer), fp) != sizeof(footer)) goto done;
    if (memcmp(footer, "BT3HD01\0", 8) != 0 || stage_hd_u32(footer + 8) != 1 ||
        stage_hd_u32(footer + 12) != STAGE_HD_FOOTER_SIZE) goto done;
    base = stage_hd_u64(footer + 16);
    trailer = stage_hd_u64(footer + 24);
    table_offset = stage_hd_u64(footer + 32);
    count = stage_hd_u32(footer + 40);
    table_crc = stage_hd_u32(footer + 44);
    if (base == 0 || base > (uint64_t)(physical_size - STAGE_HD_FOOTER_SIZE) ||
        trailer != (uint64_t)physical_size - base || count == 0 || count > STAGE_HD_MAX_ENTRIES) goto done;
    table_size = (size_t)count * STAGE_HD_ENTRY_SIZE;
    if (table_offset < base || table_offset > (uint64_t)(physical_size - STAGE_HD_FOOTER_SIZE) ||
        table_size > (uint64_t)(physical_size - STAGE_HD_FOOTER_SIZE) - table_offset ||
        fseek(fp, (long)table_offset, SEEK_SET) != 0 ||
        fread(table, 1, table_size, fp) != table_size || stage_hd_crc32(table, table_size) != table_crc) goto done;

    for (i = 0; i < count; i++) {
        const unsigned char *e = table + (size_t)i * STAGE_HD_ENTRY_SIZE;
        uint32_t flags = stage_hd_u32(e + 20);
        offset = stage_hd_u64(e + 24);
        bytes = stage_hd_u64(e + 32);
        if (bytes == 0 || offset < base || offset > table_offset || bytes > table_offset - offset) goto done;
        if (flags == 2) {
            if (found || stage_hd_u64(e) != 0 || stage_hd_u64(e + 8) != 0 ||
                stage_hd_u32(e + 16) != 0 || bytes > 8u * 1024u * 1024u || bytes < 24) goto done;
            if (fseek(fp, (long)offset, SEEK_SET) != 0 ||
                fread(entry, 1, 24, fp) != 24 ||
                memcmp(entry, "\x89PNG\r\n\x1a\n", 8) != 0 ||
                memcmp(entry + 12, "IHDR", 4) != 0 ||
                ((uint32_t)entry[16] << 24 | (uint32_t)entry[17] << 16 |
                 (uint32_t)entry[18] << 8 | entry[19]) != 640 ||
                ((uint32_t)entry[20] << 24 | (uint32_t)entry[21] << 16 |
                 (uint32_t)entry[22] << 8 | entry[23]) != 360) goto done;
            found = 1;
        } else if (flags > 1) {
            goto done;
        }
    }
    if (!found) goto done;
    for (i = 0; i < count; i++) {
        const unsigned char *e = table + (size_t)i * STAGE_HD_ENTRY_SIZE;
        if (stage_hd_u32(e + 20) == 2) {
            offset = stage_hd_u64(e + 24);
            bytes = stage_hd_u64(e + 32);
            break;
        }
    }
    png = (unsigned char *)malloc((size_t)bytes);
    if (png == NULL || fseek(fp, (long)offset, SEEK_SET) != 0 ||
        fread(png, 1, (size_t)bytes, fp) != (size_t)bytes) goto done;
    *data = png;
    *size = (size_t)bytes;
    png = NULL;
    ok = 1;
done:
    free(png);
    if (fp != NULL) fclose(fp);
    return ok;
}

int Port_StageBufSize(void) {
    extern int Port_NetSession(void); /* gs/net.c */
    const char *e = getenv("BT3_STAGE_BUF");
    long size = PORT_STAGE_BUF_GAME;

    PortStages_Init();
    if (e != NULL) {
        size = strtol(e, NULL, 0);
    } else if (!Port_NetSession() && sLargest > size) {
        size = sLargest;
    }
    if (size < PORT_STAGE_BUF_GAME) {
        size = PORT_STAGE_BUF_GAME;
    }
    if (size > PORT_STAGE_BUF_MAX) {
        size = PORT_STAGE_BUF_MAX;
    }
    return (int)((size + 0x7FF) & ~0x7FFL); /* whole sectors, as the reads are */
}

/* A stage file about to be read: 0 if it does not fit the buffer (the caller says so and stops; reading it
   would overrun the buffer and corrupt the game's heap, which showed as a crash seconds later). */
int Port_StageFits(const char *rel, long size) {
    int index = -1;
    if (strncmp(rel, "pzs3us2/", 8) == 0 && sscanf(rel + 8, "%d", &index) == 1 && index >= PORT_STAGE_FILE_INDEX) {
        return size <= Port_StageBufSize(); /* an added stage */
    }
    if (strncmp(rel, "pzs3us1/", 8) != 0 || sscanf(rel + 8, "%d", &index) != 1) {
        return 1;
    }
    /* the disc's stage models: 368..402 for one screen, 407..441 split (a file in mods/ may stand in for one) */
    if ((index >= 368 && index <= 402) || (index >= 407 && index <= 441)) {
        return size <= Port_StageBufSize();
    }
    return 1;
}

/* BT3_TEST_STAGE=<id>: every battle is set up on that stage, whatever the menus chose (testing: a recorded
   session can then be played on any stage, an added one too: 0x24 is the first). -1 without it. */
int Port_TestStage(void) {
    const char *e = getenv("BT3_TEST_STAGE");
    return e != NULL ? (int)strtol(e, NULL, 0) : -1;
}

/* BT3_TEST_SCREEN=<mode>: the same for the screen mode (0 one screen, 1 split): a two-player recording then
   loads the one-screen model of its stage. */
int Port_TestScreen(void) {
    const char *e = getenv("BT3_TEST_SCREEN");
    return e != NULL ? (int)strtol(e, NULL, 0) : -1;
}
