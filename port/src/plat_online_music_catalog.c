#include "plat_online_music.h"

#include <string.h>

static int sRegistryIndices[PORT_ONLINE_MUSIC_CATALOG_MAX];
static int sCount;
static int sInitialized;

/* This is an opaque catalog identity, not a BGM file id or a value accepted by Bgm_Play(). */
void PortOnlineMusicCatalog_Init(void) {
    int i, j;
    int registryCount;

    if (sInitialized) return;
    registryCount = PortOnlineMusic_Count();
    /* A missing snapshot is retryable in the underlying registry; do not freeze an early empty catalog. */
    if (registryCount <= 0) return;

    for (i = 0; i < registryCount && sCount < PORT_ONLINE_MUSIC_CATALOG_MAX; ++i) {
        const PortOnlineMusicTrack *track = PortOnlineMusic_Get(i);
        int duplicate = 0;

        if (track == NULL || track->id[0] == '\0' || track->title[0] == '\0') continue;
        for (j = 0; j < sCount; ++j) {
            const PortOnlineMusicTrack *existing = PortOnlineMusic_Get(sRegistryIndices[j]);
            if (existing != NULL && strcmp(existing->id, track->id) == 0) {
                duplicate = 1;
                break;
            }
        }
        if (!duplicate) sRegistryIndices[sCount++] = i;
    }
    sInitialized = 1;
}

int PortOnlineMusicCatalog_Count(void) {
    PortOnlineMusicCatalog_Init();
    return sCount;
}

int PortOnlineMusicCatalog_VirtualId(int index) {
    PortOnlineMusicCatalog_Init();
    return index >= 0 && index < sCount
        ? PORT_ONLINE_MUSIC_VIRTUAL_ID_BASE + index
        : PORT_ONLINE_MUSIC_INVALID_ID;
}

const PortOnlineMusicTrack *PortOnlineMusicCatalog_Get(int index) {
    PortOnlineMusicCatalog_Init();
    if (index < 0 || index >= sCount) return NULL;
    return PortOnlineMusic_Get(sRegistryIndices[index]);
}

const PortOnlineMusicTrack *PortOnlineMusicCatalog_Find(int virtual_id) {
    PortOnlineMusicCatalog_Init();
    if (virtual_id < PORT_ONLINE_MUSIC_VIRTUAL_ID_BASE ||
        virtual_id >= PORT_ONLINE_MUSIC_VIRTUAL_ID_BASE + sCount) return NULL;
    return PortOnlineMusicCatalog_Get(virtual_id - PORT_ONLINE_MUSIC_VIRTUAL_ID_BASE);
}

int PortOnlineMusicCatalog_FindVirtualId(const char *stable_id) {
    int i;
    PortOnlineMusicCatalog_Init();
    if (stable_id == NULL || stable_id[0] == '\0') return PORT_ONLINE_MUSIC_INVALID_ID;
    for (i = 0; i < sCount; ++i) {
        const PortOnlineMusicTrack *track = PortOnlineMusicCatalog_Get(i);
        if (track != NULL && strcmp(track->id, stable_id) == 0) {
            return PORT_ONLINE_MUSIC_VIRTUAL_ID_BASE + i;
        }
    }
    return PORT_ONLINE_MUSIC_INVALID_ID;
}
