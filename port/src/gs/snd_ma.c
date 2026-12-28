/*
 * MP3, WAV and FLAC streams used by mods and added songs.
 *
 * These files are decoded by miniaudio, but their samples are submitted to the
 * same SDL audio device used by the game's ADX music and sound effects. Do not
 * create a second audio engine/device here: on Android that can cause the
 * platform to treat the mod audio as a separate playback session and duck the
 * game's music when weather ambience or thunder starts.
 *
 * SDL owns the output device and mixes/resamples every stream. Miniaudio is
 * only the file decoder. Each PortMaSound owns one decoder and one SDL stream.
 */
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_IMPLEMENTATION
#include "../../third_party/miniaudio/miniaudio.h"

#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MA_PAN_AUTO (-128)
#define MA_LIFT_DEFAULT 1.5f
#define DECODE_FRAMES 2048

typedef struct PortMaSound {
    ma_decoder decoder;
    SDL_AudioStream *stream;
    int loop;
    int ended;
    int paused;
    ma_uint32 channels;
    float gain;
    float pan;
    float samples[DECODE_FRAMES * 2];
} PortMaSound;

static int sMono;
static float sLift;
static int sLiftRead;

extern SDL_AudioDeviceID Port_AudioDevice(void);

static float native_lift(void) {
    if (!sLiftRead) {
        const char *e = getenv("BT3_MA_GAIN");
        float g = e != NULL && e[0] != '\0' ? (float)atof(e) : MA_LIFT_DEFAULT;
        sLift = g > 0.0f && g <= 16.0f ? g : MA_LIFT_DEFAULT;
        sLiftRead = 1;
    }
    return sLift;
}

/* Whether path ends in ext, without regard to case. */
static int ends_in(const char *path, const char *ext) {
    size_t pl = strlen(path), el = strlen(ext);
    size_t i;

    if (pl <= el || path[pl - el - 1] != '.') return 0;
    for (i = 0; i < el; i++) {
        char a = path[pl - el + i], b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

static int magic(const char *path, uint8_t *out, size_t n) {
    FILE *fp = fopen(path, "rb");
    size_t got;
    if (fp == NULL) return 0;
    got = fread(out, 1, n, fp);
    fclose(fp);
    return got == n;
}

int PortMa_Format(const char *path) {
    uint8_t h[4];
    if (ends_in(path, "mp3") || ends_in(path, "wav") || ends_in(path, "flac")) return 1;
    if (!magic(path, h, sizeof(h))) return 0;
    if (memcmp(h, "RIFF", 4) == 0 || memcmp(h, "fLaC", 4) == 0 ||
        memcmp(h, "ID3", 3) == 0) return 1;
    return h[0] == 0xFF && (h[1] & 0xE0) == 0xE0;
}

void PortMa_SetMono(int mono) {
    sMono = mono != 0;
}

/*
 * SDL asks for more source-format bytes on its audio thread. Decode only the
 * requested frames and feed them into this stream; SDL performs the final
 * conversion and mixes it with all the game's other streams on one device.
 */
static void SDLCALL feed(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount) {
    PortMaSound *s = (PortMaSound *)userdata;
    int frame_bytes, remaining;

    (void)total_amount;
    if (s == NULL || s->paused || s->ended || additional_amount <= 0) return;
    frame_bytes = (int)(sizeof(float) * s->channels);
    if (frame_bytes <= 0) return;
    remaining = additional_amount;

    while (remaining >= frame_bytes && !s->paused && !s->ended) {
        ma_uint64 wanted = (ma_uint64)(remaining / frame_bytes);
        ma_uint64 got = 0;
        ma_result result;
        ma_uint64 i;
        float left_gain, right_gain;

        if (wanted > DECODE_FRAMES) wanted = DECODE_FRAMES;
        result = ma_decoder_read_pcm_frames(&s->decoder, s->samples, wanted, &got);
        if (result != MA_SUCCESS && got == 0) {
            if (s->loop && ma_decoder_seek_to_pcm_frame(&s->decoder, 0) == MA_SUCCESS) {
                continue;
            }
            s->ended = 1;
            break;
        }
        if (got == 0) {
            if (s->loop && ma_decoder_seek_to_pcm_frame(&s->decoder, 0) == MA_SUCCESS) {
                continue;
            }
            s->ended = 1;
            break;
        }

        left_gain = s->gain * (s->pan > 0.0f ? 1.0f - s->pan : 1.0f);
        right_gain = s->gain * (s->pan < 0.0f ? 1.0f + s->pan : 1.0f);
        if (s->channels == 2) {
            for (i = 0; i < got; i++) {
                s->samples[i * 2] *= left_gain;
                s->samples[i * 2 + 1] *= right_gain;
            }
        } else {
            for (i = 0; i < got; i++) s->samples[i] *= s->gain;
        }

        if (!SDL_PutAudioStreamData(stream, s->samples, (int)(got * (ma_uint64)frame_bytes))) {
            s->ended = 1;
            break;
        }
        remaining -= (int)(got * (ma_uint64)frame_bytes);
        if (got < wanted && !s->loop) {
            s->ended = 1;
            break;
        }
    }
}

void *PortMa_Start(const char *path, int loop, int paused) {
    PortMaSound *s;
    SDL_AudioDeviceID device;
    SDL_AudioSpec spec;
    ma_decoder_config config;
    ma_result result;

    device = Port_AudioDevice();
    if (device == 0) return NULL;

    s = (PortMaSound *)calloc(1, sizeof(*s));
    if (s == NULL) return NULL;

    config = ma_decoder_config_init_default();
    config.format = ma_format_f32;
    config.channels = sMono ? 1 : 2;
    result = ma_decoder_init_file(path, &config, &s->decoder);
    if (result != MA_SUCCESS) {
        fprintf(stderr, "bt3: miniaudio: cannot read %s\n", path);
        free(s);
        return NULL;
    }

    s->channels = s->decoder.outputChannels;
    if (s->channels < 1 || s->channels > 2 || s->decoder.outputSampleRate == 0) {
        ma_decoder_uninit(&s->decoder);
        free(s);
        return NULL;
    }

    memset(&spec, 0, sizeof(spec));
    spec.format = SDL_AUDIO_F32;
    spec.channels = (Uint8)s->channels;
    spec.freq = (int)s->decoder.outputSampleRate;
    s->stream = SDL_CreateAudioStream(&spec, NULL);
    if (s->stream == NULL) {
        fprintf(stderr, "bt3: sound stream: %s\n", SDL_GetError());
        ma_decoder_uninit(&s->decoder);
        free(s);
        return NULL;
    }

    s->loop = loop != 0;
    s->paused = paused != 0;
    s->gain = 1.0f;
    s->pan = 0.0f;
    SDL_SetAudioStreamGetCallback(s->stream, feed, s);
    if (!SDL_BindAudioStream(device, s->stream)) {
        fprintf(stderr, "bt3: sound stream bind: %s\n", SDL_GetError());
        SDL_SetAudioStreamGetCallback(s->stream, NULL, NULL);
        SDL_DestroyAudioStream(s->stream);
        ma_decoder_uninit(&s->decoder);
        free(s);
        return NULL;
    }
    return s;
}

void PortMa_Stop(void *handle) {
    PortMaSound *s = (PortMaSound *)handle;
    if (s == NULL) return;

    /* Setting the callback already takes the stream lock and waits for an
       in-flight callback to finish; do not take the lock first (that deadlocks). */
    SDL_SetAudioStreamGetCallback(s->stream, NULL, NULL);
    SDL_UnbindAudioStream(s->stream);
    SDL_DestroyAudioStream(s->stream);
    ma_decoder_uninit(&s->decoder);
    free(s);
}

void PortMa_SetVolume(void *handle, float gain) {
    PortMaSound *s = (PortMaSound *)handle;
    if (s == NULL) return;
    if (gain < 0.0f) gain = 0.0f;
    SDL_LockAudioStream(s->stream);
    s->gain = gain * native_lift();
    SDL_UnlockAudioStream(s->stream);
}

void PortMa_SetModVolume(void *handle, float gain) {
    PortMaSound *s = (PortMaSound *)handle;
    if (s == NULL) return;
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 1.0f) gain = 1.0f;
    SDL_LockAudioStream(s->stream);
    s->gain = gain;
    SDL_UnlockAudioStream(s->stream);
}

void PortMa_SetPan(void *handle, int pan0, int pan1) {
    PortMaSound *s = (PortMaSound *)handle;
    float pan;
    if (s == NULL) return;
    if (pan0 == MA_PAN_AUTO) pan0 = 0;
    if (pan1 == MA_PAN_AUTO) pan1 = 0;
    pan = (float)(pan0 + pan1) / 30.0f;
    if (pan < -1.0f) pan = -1.0f;
    if (pan > 1.0f) pan = 1.0f;
    SDL_LockAudioStream(s->stream);
    s->pan = pan;
    SDL_UnlockAudioStream(s->stream);
}

void PortMa_Pause(void *handle, int paused) {
    PortMaSound *s = (PortMaSound *)handle;
    if (s == NULL) return;
    SDL_LockAudioStream(s->stream);
    s->paused = paused != 0;
    if (s->paused) SDL_ClearAudioStream(s->stream);
    SDL_UnlockAudioStream(s->stream);
}

int PortMa_AtEnd(void *handle) {
    PortMaSound *s = (PortMaSound *)handle;
    int ended;
    if (s == NULL) return 1;
    SDL_LockAudioStream(s->stream);
    ended = s->ended;
    SDL_UnlockAudioStream(s->stream);
    return ended;
}

int PortMa_Blanks(const char *path) {
    ma_decoder decoder;
    ma_uint64 frames = 0;
    ma_uint32 rate;

    if (ma_decoder_init_file(path, NULL, &decoder) != MA_SUCCESS) return 0;
    if (ma_decoder_get_length_in_pcm_frames(&decoder, &frames) != MA_SUCCESS) frames = 0;
    rate = decoder.outputSampleRate;
    ma_decoder_uninit(&decoder);
    if (rate == 0) return 0;
    return (int)((frames * 60000 + (ma_uint64)rate * 1001 - 1) / ((ma_uint64)rate * 1001)) + 1;
}
