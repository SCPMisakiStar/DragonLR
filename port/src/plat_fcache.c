/*
 * The host's open files behind the game's file handles (plat_file.c).
 *
 * A handle the game holds says only which file it is and where its read position is: things that can be saved and
 * restored with the game's state. The operating system's file objects are kept here, outside that state, found by
 * the file's relative path and opened when first needed; a read always says where in the file it reads. So a frame
 * that is run again after a restore (online play rewinds and replays frames) opens and reads the same files and
 * gets the same data, and nothing is opened or closed twice. A few dozen files stay open; the one unused longest
 * is closed when another is needed.
 * (Its variables must NOT be part of the saved state: port/tools/make_state.py leaves this file out.)
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
extern void Port_StateTouch(void *p, unsigned long n); /* gs/state.c */

extern const char *Port_FileRoot(void); /* plat_file.c: BT3_DATA or "gamedata" */

enum { SLOTS = 32 };
/* Keep physical and game-visible lengths separate: BT3HD01 is private to the port. */
static struct { char rel[128]; FILE *fp; long size, gameSize; unsigned long used; } sSlot[SLOTS];
static unsigned long sClock;
static volatile int sLock;

/* A candidate path is usable only when its complete spelling fits the destination. */
static int path_set(char *path, size_t n, const char *root, const char *rel, int kind) {
    int written;

    if (path == NULL || n == 0) {
        return 0;
    }
    if (kind == 0) {
        written = snprintf(path, n, "%s", rel);
    } else if (kind == 1) {
        written = snprintf(path, n, "%s/%s", root, rel);
    } else {
        written = snprintf(path, n, "%s/mods/%s", root, rel);
    }
    return written >= 0 && (size_t)written < n;
}

/* Opens the host file the game gets for `rel` (its path under the data root) and says which it is: a stage or a
   song added from outside the disc (the stage / song list names the file), else the file under mods/, else the
   original. NULL if there is none; `path` then holds the last place looked at. This is the ONE place that
   decides which file is loaded: the gameplay fingerprint (plat_fprint.c) hashes what this opens. */
FILE *Port_FileOpenHost(const char *rel, char *path, size_t n) {
    extern int PortStages_Alias(const char *rel, char *out, unsigned n); /* plat_stages.c */
    extern int PortSongs_Alias(const char *rel, char *out, unsigned n);  /* plat_songs.c: the same for a song */
    const char *root = Port_FileRoot();
    char target[256];
    FILE *fp = NULL;

    if (path == NULL || n == 0 || rel == NULL) {
        return NULL;
    }

    /* a stage added from outside the disc: the game asks for a file id past the disc's own, and the file is
       the one the stage list names (plat_stages.c), under the data folder */
    if (PortStages_Alias(rel, target, (unsigned)sizeof(target)) || PortSongs_Alias(rel, target, (unsigned)sizeof(target))) {
        if (path_set(path, n, NULL, target, 0)) {
            fp = fopen(path, "rb");
        }
        if (fp == NULL && path_set(path, n, root, target, 1)) {
            fp = fopen(path, "rb");
        }
    }
    if (fp == NULL) { /* a file under mods/ wins over the original */
        if (path_set(path, n, root, rel, 2)) {
            fp = fopen(path, "rb");
        }
    }
    if (fp == NULL) {
        if (path_set(path, n, root, rel, 1)) {
            fp = fopen(path, "rb");
        }
    }
    return fp;
}

static int slot_of(const char *rel) {
    char path[512];
    int i, old = 0;
    FILE *fp;
    long size, gameSize;

    path[0] = '\0';
    for (i = 0; i < SLOTS; i++) {
        if (sSlot[i].fp != NULL && strcmp(sSlot[i].rel, rel) == 0) {
            sSlot[i].used = ++sClock;
            return i;
        }
    }
    fp = Port_FileOpenHost(rel, path, sizeof(path));
    if (fp == NULL) {
        fprintf(stderr, "bt3: file not found: %s\n", path);
        return -1;
    }
    /* Validate the stream before evicting a usable cache entry. */
    if (fseek(fp, 0, SEEK_END) != 0 || (size = ftell(fp)) < 0) {
        fclose(fp);
        return -1;
    }
    {
        /* The game reads only the original .unk prefix; TexPack reads the trailer from the host path. */
        extern long PortStages_GameSize(FILE *fp, long physical_size);
        gameSize = PortStages_GameSize(fp, size);
    }
    for (i = 0; i < SLOTS; i++) {
        if (sSlot[i].fp == NULL) {
            old = i;
            break;
        }
        if (sSlot[i].used < sSlot[old].used) {
            old = i;
        }
    }
    if (sSlot[old].fp != NULL) {
        fclose(sSlot[old].fp);
    }
    snprintf(sSlot[old].rel, sizeof(sSlot[old].rel), "%s", rel);
    sSlot[old].fp = fp;
    sSlot[old].size = size;
    sSlot[old].gameSize = gameSize;
    {
        extern int Port_StageFits(const char *rel, long size); /* plat_stages.c */
        extern int Port_StageBufSize(void);
        if (!Port_StageFits(rel, sSlot[old].gameSize)) {
            fprintf(stderr, "bt3: the stage file %s is %ld game-visible bytes (physical %ld); the game has room for %d. It cannot be loaded.\n",
                    path, sSlot[old].gameSize, sSlot[old].size, Port_StageBufSize());
            exit(2);
        }
    }
    sSlot[old].used = ++sClock;
    return old;
}

/* The file's size in bytes, or -1 if there is no such file. */
long Port_FileSize(const char *rel) {
    long size;
    int i;
    while (__sync_lock_test_and_set(&sLock, 1)) {
    }
    i = slot_of(rel);
    size = i < 0 ? -1 : sSlot[i].gameSize;
    __sync_lock_release(&sLock);
    return size;
}

/* Reads `bytes` bytes at `offset`; returns how many there were. */
/* Android may ask the process to release cached host resources under memory pressure.
   * Game handles store paths and offsets, not FILE pointers; every read seeks explicitly, so
   * closing these host streams is safe. The same lock excludes concurrent reads and slot reuse. */
extern void Gs_AndroidTrimTransientMemory(void); /* gs/gs_core.c */

extern void CoreRuntime_MemoryPressure(int level); /* gs/core_runtime.c */

void Port_AndroidTrimCaches(void) {
    int i;
    CoreRuntime_MemoryPressure(1);
    while (__sync_lock_test_and_set(&sLock, 1)) {
    }
    for (i = 0; i < SLOTS; i++) {
        if (sSlot[i].fp != NULL) {
            fclose(sSlot[i].fp);
            memset(&sSlot[i], 0, sizeof(sSlot[i]));
        }
    }
    __sync_lock_release(&sLock);
    Gs_AndroidTrimTransientMemory();
}

size_t Port_FileReadAt(const char *rel, long offset, void *buf, size_t bytes) {
    size_t got = 0;
    int i;

    if (rel == NULL || offset < 0 || (bytes != 0 && buf == NULL)) {
        return 0;
    }
    while (__sync_lock_test_and_set(&sLock, 1)) {
    }
    i = slot_of(rel);
    if (i >= 0 && bytes != 0) {
        /* Track the full destination: ADXF_ReadNw zero-fills any unread tail afterwards. */
        Port_StateTouch(buf, bytes); /* (gs/state.c: file data straight into watched memory) */
        if (offset <= sSlot[i].gameSize) {
            unsigned long remaining = (unsigned long)(sSlot[i].gameSize - offset);
            if (bytes > remaining) {
                bytes = (size_t)remaining;
            }
            if (bytes != 0 && fseek(sSlot[i].fp, offset, SEEK_SET) == 0) {
                got = fread(buf, 1, bytes, sSlot[i].fp);
            }
        }
    }
    __sync_lock_release(&sLock);
    return got;
}
