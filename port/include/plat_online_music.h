#ifndef PORT_PLAT_ONLINE_MUSIC_H
#define PORT_PLAT_ONLINE_MUSIC_H

/* Independent, read-only metadata snapshot. This registry does not alter the local song
   manifest, game music offsets, save data, mods, or online-match state. */
#define PORT_ONLINE_MUSIC_MAX 128

typedef struct PortOnlineMusicTrack {
    char id[320];
    char provider[48];
    char provider_track_id[257];
    char title[257];
    char artist[257];
    char album[257];
    char artwork_uri[1025];
    char license_uri[1025];
    char attribution[513];
    unsigned long long duration_ms;
} PortOnlineMusicTrack;

/* Loads a bounded JSON snapshot once on the game thread. Missing/invalid data yields an empty registry. */
void PortOnlineMusic_Init(void);
int PortOnlineMusic_Count(void);
const PortOnlineMusicTrack *PortOnlineMusic_Get(int index);
const PortOnlineMusicTrack *PortOnlineMusic_Find(const char *stable_id);

#endif
