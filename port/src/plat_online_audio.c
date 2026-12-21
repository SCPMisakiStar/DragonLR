/*
 * Bounded PCM input for online music.
 *
 * A producer (future authorized network/decoder worker) writes decoded PCM
 * frames. SDL's existing game audio device consumes them through this stream.
 * The callback never performs I/O, allocates memory, waits, or decodes audio.
 *
 * This is deliberately a standalone backend: it does not start or stop ADXT
 * players, alter game state, or make virtual catalog IDs valid file IDs.
 */
#include <SDL3/SDL.h>
#include "plat_online_music.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#define PORT_ONLINE_AUDIO_RING_FRAMES 16384u
#define PORT_ONLINE_AUDIO_RING_MASK (PORT_ONLINE_AUDIO_RING_FRAMES - 1u)
#define PORT_ONLINE_AUDIO_CALLBACK_FRAMES 1024u
#define PORT_ONLINE_AUDIO_MIN_RATE 8000
#define PORT_ONLINE_AUDIO_MAX_RATE 96000

typedef struct PortOnlineAudioState {
    SDL_AudioStream *stream;
    float samples[PORT_ONLINE_AUDIO_RING_FRAMES * 2u];
    uint32_t read_frame;
    uint32_t write_frame;
    int sample_rate;
    int channels;
    int active;
    int paused;
    float volume;
} PortOnlineAudioState;

static PortOnlineAudioState sOnlineAudio;
static pthread_mutex_t sOnlineAudioLifecycleLock = PTHREAD_MUTEX_INITIALIZER;

extern SDL_AudioDeviceID Port_AudioDevice(void);

static void SDLCALL online_audio_feed(void *userdata, SDL_AudioStream *stream,
                                      int additional_amount, int total_amount) {
    PortOnlineAudioState *state = (PortOnlineAudioState *)userdata;
    float output[PORT_ONLINE_AUDIO_CALLBACK_FRAMES * 2u];
    uint32_t channels;
    uint32_t frame_bytes;
    uint32_t remaining;

    (void)total_amount;
    if (state == NULL || !__atomic_load_n(&state->active, __ATOMIC_ACQUIRE) ||
        additional_amount <= 0) {
        return;
    }
    channels = (uint32_t)state->channels;
    frame_bytes = channels * (uint32_t)sizeof(float);
    if (frame_bytes == 0) return;

    remaining = (uint32_t)additional_amount / frame_bytes;
    while (remaining != 0) {
        uint32_t count = remaining > PORT_ONLINE_AUDIO_CALLBACK_FRAMES
                       ? PORT_ONLINE_AUDIO_CALLBACK_FRAMES : remaining;
        uint32_t read_frame;
        uint32_t write_frame;
        uint32_t available;
        uint32_t copied;
        uint32_t i;
        float volume = __atomic_load_n(&state->volume, __ATOMIC_RELAXED);

        if (__atomic_load_n(&state->paused, __ATOMIC_RELAXED)) {
            memset(output, 0, (size_t)count * channels * sizeof(float));
        } else {
            read_frame = __atomic_load_n(&state->read_frame, __ATOMIC_RELAXED);
            write_frame = __atomic_load_n(&state->write_frame, __ATOMIC_ACQUIRE);
            available = write_frame - read_frame;
            copied = available < count ? available : count;

            for (i = 0; i < copied; ++i) {
                uint32_t slot = (read_frame + i) & PORT_ONLINE_AUDIO_RING_MASK;
                uint32_t channel;
                for (channel = 0; channel < channels; ++channel) {
                    output[i * channels + channel] =
                        state->samples[slot * channels + channel] * volume;
                }
            }
            if (copied != 0) {
                __atomic_store_n(&state->read_frame, read_frame + copied, __ATOMIC_RELEASE);
            }
            if (copied < count) {
                memset(output + copied * channels, 0,
                       (size_t)(count - copied) * channels * sizeof(float));
            }
        }

        if (!SDL_PutAudioStreamData(stream, output,
                                    (int)(count * frame_bytes))) {
            return;
        }
        remaining -= count;
    }
}

/*
 * Starts the single online BGM stream on the already-owned game audio device.
 * sample_rate must be 8-96 kHz; channels must be mono or stereo.
 */
int PortOnlineAudio_Start(int sample_rate, int channels) {
    SDL_AudioDeviceID device;
    SDL_AudioSpec spec;
    SDL_AudioStream *stream;
    int result = 0;

    if (sample_rate < PORT_ONLINE_AUDIO_MIN_RATE ||
        sample_rate > PORT_ONLINE_AUDIO_MAX_RATE ||
        (channels != 1 && channels != 2)) {
        return 0;
    }

    pthread_mutex_lock(&sOnlineAudioLifecycleLock);
    if (sOnlineAudio.stream != NULL) goto done;

    device = Port_AudioDevice();
    if (device == 0) goto done;

    memset(&spec, 0, sizeof(spec));
    spec.format = SDL_AUDIO_F32;
    spec.channels = (Uint8)channels;
    spec.freq = sample_rate;
    stream = SDL_CreateAudioStream(&spec, NULL);
    if (stream == NULL) goto done;

    memset(sOnlineAudio.samples, 0, sizeof(sOnlineAudio.samples));
    sOnlineAudio.read_frame = 0;
    sOnlineAudio.write_frame = 0;
    sOnlineAudio.sample_rate = sample_rate;
    sOnlineAudio.channels = channels;
    __atomic_store_n(&sOnlineAudio.paused, 0, __ATOMIC_RELEASE);
    sOnlineAudio.volume = 1.0f;
    sOnlineAudio.stream = stream;
    __atomic_store_n(&sOnlineAudio.active, 1, __ATOMIC_RELEASE);

    SDL_SetAudioStreamGetCallback(stream, online_audio_feed, &sOnlineAudio);
    if (!SDL_BindAudioStream(device, stream)) {
        SDL_SetAudioStreamGetCallback(stream, NULL, NULL);
        SDL_DestroyAudioStream(stream);
        sOnlineAudio.stream = NULL;
        __atomic_store_n(&sOnlineAudio.active, 0, __ATOMIC_RELEASE);
        sOnlineAudio.sample_rate = 0;
        sOnlineAudio.channels = 0;
        goto done;
    }
    result = 1;

done:
    pthread_mutex_unlock(&sOnlineAudioLifecycleLock);
    return result;
}

/*
 * Writes interleaved normalized float PCM. This is a non-blocking SPSC write:
 * the return value is the number of frames accepted; callers retry the
 * remainder after the consumer advances. The producer must be a single thread.
 */
int PortOnlineAudio_Write(const float *samples, int frames) {
    uint32_t read_frame;
    uint32_t write_frame;
    uint32_t used;
    uint32_t free_frames;
    uint32_t count;
    uint32_t i;
    uint32_t channels;

    if (samples == NULL || frames <= 0 ||
        !__atomic_load_n(&sOnlineAudio.active, __ATOMIC_ACQUIRE) ||
        __atomic_load_n(&sOnlineAudio.paused, __ATOMIC_ACQUIRE)) {
        return 0;
    }

    channels = (uint32_t)sOnlineAudio.channels;
    read_frame = __atomic_load_n(&sOnlineAudio.read_frame, __ATOMIC_ACQUIRE);
    write_frame = __atomic_load_n(&sOnlineAudio.write_frame, __ATOMIC_RELAXED);
    used = write_frame - read_frame;
    if (used >= PORT_ONLINE_AUDIO_RING_FRAMES) {
        return 0;
    }
    free_frames = PORT_ONLINE_AUDIO_RING_FRAMES - used;
    count = (uint32_t)frames < free_frames ? (uint32_t)frames : free_frames;

    for (i = 0; i < count; ++i) {
        uint32_t slot = (write_frame + i) & PORT_ONLINE_AUDIO_RING_MASK;
        uint32_t channel;
        for (channel = 0; channel < channels; ++channel) {
            float sample = samples[i * channels + channel];
            if (!(sample == sample)) sample = 0.0f;
            if (sample > 1.0f) sample = 1.0f;
            if (sample < -1.0f) sample = -1.0f;
            sOnlineAudio.samples[slot * channels + channel] = sample;
        }
    }

    __atomic_store_n(&sOnlineAudio.write_frame, write_frame + count, __ATOMIC_RELEASE);
    return (int)count;
}

void PortOnlineAudio_SetPaused(int paused) {
    SDL_AudioStream *stream;
    pthread_mutex_lock(&sOnlineAudioLifecycleLock);
    stream = sOnlineAudio.stream;
    if (stream != NULL) {
        SDL_LockAudioStream(stream);
        __atomic_store_n(&sOnlineAudio.paused, paused != 0, __ATOMIC_RELEASE);
        if (paused) {
            /* Drop converted output but retain unread PCM for resume. */
            SDL_ClearAudioStream(stream);
        }
        SDL_UnlockAudioStream(stream);
    }
    pthread_mutex_unlock(&sOnlineAudioLifecycleLock);
}

void PortOnlineAudio_SetVolume(float volume) {
    if (!(volume == volume) || volume < 0.0f) volume = 0.0f;
    if (volume > 4.0f) volume = 4.0f;
    __atomic_store_n(&sOnlineAudio.volume, volume, __ATOMIC_RELAXED);
}

void PortOnlineAudio_Stop(void) {
    SDL_AudioStream *stream;
    PortOnlineAudio_StopProducer();
    pthread_mutex_lock(&sOnlineAudioLifecycleLock);
    stream = sOnlineAudio.stream;
    if (stream != NULL) {
        /* Clearing the callback waits for any in-flight consumer before teardown. */
        SDL_SetAudioStreamGetCallback(stream, NULL, NULL);
        SDL_UnbindAudioStream(stream);
        SDL_DestroyAudioStream(stream);
        sOnlineAudio.stream = NULL;
        __atomic_store_n(&sOnlineAudio.active, 0, __ATOMIC_RELEASE);
        __atomic_store_n(&sOnlineAudio.paused, 0, __ATOMIC_RELEASE);
        sOnlineAudio.sample_rate = 0;
        sOnlineAudio.channels = 0;
        sOnlineAudio.read_frame = 0;
        sOnlineAudio.write_frame = 0;
    }
    pthread_mutex_unlock(&sOnlineAudioLifecycleLock);
}

int PortOnlineAudio_IsActive(void) {
    return __atomic_load_n(&sOnlineAudio.active, __ATOMIC_ACQUIRE) && sOnlineAudio.stream != NULL;
}

int PortOnlineAudio_FreeFrames(void) {
    uint32_t read_frame;
    uint32_t write_frame;
    uint32_t used;
    if (!PortOnlineAudio_IsActive()) return 0;
    read_frame = __atomic_load_n(&sOnlineAudio.read_frame, __ATOMIC_ACQUIRE);
    write_frame = __atomic_load_n(&sOnlineAudio.write_frame, __ATOMIC_ACQUIRE);
    used = write_frame - read_frame;
    return used >= PORT_ONLINE_AUDIO_RING_FRAMES
         ? 0 : (int)(PORT_ONLINE_AUDIO_RING_FRAMES - used);
}

/*
 * Optional decoder/network producer. The callback runs only on this worker,
 * never on SDL's audio callback. Return 1..capacity frames, 0 when temporarily
 * starved, or a negative value on end/error. It must be bounded and return
 * periodically so StopProducer can join it promptly.
 */
static SDL_Thread *sProducerThread;
static PortOnlineAudioReadFn sProducerRead;
static void *sProducerUserdata;
static int sProducerStop;
static int sProducerRunning;

static int SDLCALL online_audio_producer(void *unused) {
    float pending[2048 * 2];
    int pending_frames = 0;
    int pending_offset = 0;
    (void)unused;

    while (!__atomic_load_n(&sProducerStop, __ATOMIC_ACQUIRE)) {
        if (__atomic_load_n(&sOnlineAudio.paused, __ATOMIC_ACQUIRE)) {
            SDL_Delay(4);
            continue;
        }

        if (pending_offset >= pending_frames) {
            pending_offset = 0;
            pending_frames = sProducerRead(sProducerUserdata, pending, 2048);
            if (pending_frames < 0) break;
            if (pending_frames == 0) {
                SDL_Delay(4);
                continue;
            }
            if (pending_frames > 2048) break;
        }

        {
            int channels = sOnlineAudio.channels;
            int accepted = PortOnlineAudio_Write(
                pending + (size_t)pending_offset * (size_t)channels,
                pending_frames - pending_offset);
            if (accepted > 0) {
                pending_offset += accepted;
            } else {
                SDL_Delay(2);
            }
        }
    }

    __atomic_store_n(&sProducerRunning, 0, __ATOMIC_RELEASE);
    return 0;
}

int PortOnlineAudio_StartProducer(PortOnlineAudioReadFn read_pcm, void *userdata) {
    if (read_pcm == NULL || !PortOnlineAudio_IsActive() || sProducerThread != NULL) {
        return 0;
    }
    sProducerRead = read_pcm;
    sProducerUserdata = userdata;
    __atomic_store_n(&sProducerStop, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&sProducerRunning, 1, __ATOMIC_RELEASE);
    sProducerThread = SDL_CreateThread(online_audio_producer, "online-music-pcm", NULL);
    if (sProducerThread == NULL) {
        __atomic_store_n(&sProducerRunning, 0, __ATOMIC_RELEASE);
        sProducerRead = NULL;
        sProducerUserdata = NULL;
        return 0;
    }
    return 1;
}

void PortOnlineAudio_StopProducer(void) {
    SDL_Thread *thread = sProducerThread;
    if (thread == NULL) return;
    __atomic_store_n(&sProducerStop, 1, __ATOMIC_RELEASE);
    SDL_WaitThread(thread, NULL);
    sProducerThread = NULL;
    sProducerRead = NULL;
    sProducerUserdata = NULL;
    __atomic_store_n(&sProducerRunning, 0, __ATOMIC_RELEASE);
}

int PortOnlineAudio_IsProducerRunning(void) {
    return __atomic_load_n(&sProducerRunning, __ATOMIC_ACQUIRE);
}
