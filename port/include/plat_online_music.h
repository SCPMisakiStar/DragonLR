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


/* The menu-facing virtual catalog is a separate namespace. These ids are opaque identities:
   never pass them to Bgm_Play(), PORT_BGM_FILE(), file APIs, save data, or network state. */
#define PORT_ONLINE_MUSIC_CATALOG_MAX 40
#define PORT_ONLINE_MUSIC_VIRTUAL_ID_BASE 0x40000000
#define PORT_ONLINE_MUSIC_INVALID_ID (-1)

void PortOnlineMusicCatalog_Init(void);
int PortOnlineMusicCatalog_Count(void);
int PortOnlineMusicCatalog_VirtualId(int index);
const PortOnlineMusicTrack *PortOnlineMusicCatalog_Get(int index);
const PortOnlineMusicTrack *PortOnlineMusicCatalog_Find(int virtual_id);
int PortOnlineMusicCatalog_FindVirtualId(const char *stable_id);


/*
 * Online PCM output on the existing SDL game device.
 * Start() binds to the already-owned game device; it never opens a device.
 * The optional source callback runs on a worker thread, not SDL's audio thread.
 * It returns 1..capacity frames, 0 when temporarily starved, or <0 at end/error.
 * The callback must return periodically; StopProducer joins it synchronously.
 * Only one producer may run. StopProducer must be called from a control thread,
 * never from inside the source callback.
 * Write() is non-blocking and may accept fewer frames than requested.
 */
typedef int (*PortOnlineAudioReadFn)(void *userdata, float *output, int capacity_frames);
int PortOnlineAudio_Start(int sample_rate, int channels);
int PortOnlineAudio_StartProducer(PortOnlineAudioReadFn read_pcm, void *userdata);
void PortOnlineAudio_StopProducer(void);
int PortOnlineAudio_IsProducerRunning(void);
int PortOnlineAudio_Write(const float *interleaved_samples, int frames);
void PortOnlineAudio_SetPaused(int paused);
void PortOnlineAudio_SetVolume(float volume);
void PortOnlineAudio_Stop(void);
int PortOnlineAudio_IsActive(void);
int PortOnlineAudio_FreeFrames(void);

#endif
