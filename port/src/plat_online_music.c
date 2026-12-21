#include "plat_online_music.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SNAPSHOT_MAX_BYTES (2u * 1024u * 1024u)

static PortOnlineMusicTrack sTracks[PORT_ONLINE_MUSIC_MAX];
static int sCount;
static int sInitialized;

static const char *skip_space(const char *p) {
    while (*p != '\0' && isspace((unsigned char)*p)) ++p;
    return p;
}

static const char *skip_string(const char *p) {
    if (*p != '"') return NULL;
    ++p;
    while (*p != '\0') {
        if (*p == '\\') {
            if (p[1] == '\0') return NULL;
            p += 2;
        } else if (*p++ == '"') {
            return p;
        }
    }
    return NULL;
}

static const char *skip_value(const char *p) {
    p = skip_space(p);
    if (*p == '"') return skip_string(p);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']';
        ++p;
        for (;;) {
            p = skip_space(p);
            if (*p == close) return p + 1;
            if (*p == '\0') return NULL;
            if (*p == ',' || *p == ':') { ++p; continue; }
            const char *next = skip_value(p);
            if (next == NULL || next <= p) return NULL;
            p = next;
        }
    }
    while (*p != '\0' && *p != ',' && *p != '}' && *p != ']' && !isspace((unsigned char)*p)) ++p;
    return p;
}

static int decode_string(const char *p, char *out, size_t capacity, const char **after) {
    size_t used = 0;
    if (*p != '"' || capacity == 0) return 0;
    ++p;
    while (*p != '\0' && *p != '"') {
        unsigned char c = (unsigned char)*p++;
        if (c == '\\') {
            c = (unsigned char)*p++;
            if (c == '"' || c == '\\' || c == '/') {
            } else if (c == 'b') c = '\b';
            else if (c == 'f') c = '\f';
            else if (c == 'n') c = '\n';
            else if (c == 'r') c = '\r';
            else if (c == 't') c = '\t';
            else if (c == 'u') {
                /* JSONObject emits UTF-8 for ordinary text; retain escaped BMP values safely as '?'. */
                int i;
                for (i = 0; i < 4; ++i) {
                    if (!isxdigit((unsigned char)p[i])) return 0;
                }
                p += 4;
                c = '?';
            } else return 0;
        }
        if (used + 1 >= capacity) return 0;
        out[used++] = (char)c;
    }
    if (*p != '"') return 0;
    out[used] = '\0';
    if (after != NULL) *after = p + 1;
    return 1;
}

static int object_field(const char *begin, const char *end, const char *wanted,
                        char *out, size_t capacity, int required) {
    const char *p = begin;
    size_t keyLength = strlen(wanted);
    while (p < end) {
        p = skip_space(p);
        if (p >= end || *p == '}') break;
        if (*p != '"') return 0;
        char key[64];
        const char *afterKey;
        if (!decode_string(p, key, sizeof(key), &afterKey)) return 0;
        p = skip_space(afterKey);
        if (p >= end || *p++ != ':') return 0;
        p = skip_space(p);
        if (strlen(key) == keyLength && memcmp(key, wanted, keyLength) == 0) {
            if (*p == 'n' && strncmp(p, "null", 4) == 0) {
                if (capacity != 0) out[0] = '\0';
                return required ? 0 : 1;
            }
            return decode_string(p, out, capacity, NULL);
        }
        const char *next = skip_value(p);
        if (next == NULL || next > end) return 0;
        p = skip_space(next);
        if (*p == ',') ++p;
        else if (*p != '}') return 0;
    }
    return required ? 0 : (capacity != 0 ? (out[0] = '\0', 1) : 0);
}

static int object_duration(const char *begin, const char *end, unsigned long long *value) {
    const char *p = begin;
    while (p < end) {
        p = skip_space(p);
        if (*p != '"') return 0;
        char key[64];
        const char *afterKey;
        if (!decode_string(p, key, sizeof(key), &afterKey)) return 0;
        p = skip_space(afterKey);
        if (*p++ != ':') return 0;
        p = skip_space(p);
        if (strcmp(key, "duration_ms") == 0) {
            char *tail;
            unsigned long long n = strtoull(p, &tail, 10);
            if (tail == p || tail > end) return 0;
            *value = n;
            return 1;
        }
        const char *next = skip_value(p);
        if (next == NULL || next > end) return 0;
        p = skip_space(next);
        if (*p == ',') ++p;
        else if (*p != '}') return 0;
    }
    return 0;
}

static int parse_track(const char *begin, const char *end, PortOnlineMusicTrack *track) {
    memset(track, 0, sizeof(*track));
    if (!object_field(begin, end, "id", track->id, sizeof(track->id), 1) ||
        !object_field(begin, end, "provider", track->provider, sizeof(track->provider), 1) ||
        !object_field(begin, end, "provider_track_id", track->provider_track_id,
                      sizeof(track->provider_track_id), 1) ||
        !object_field(begin, end, "title", track->title, sizeof(track->title), 1)) return 0;
    if (!object_field(begin, end, "artist", track->artist, sizeof(track->artist), 0) ||
        !object_field(begin, end, "album", track->album, sizeof(track->album), 0) ||
        !object_field(begin, end, "artwork_uri", track->artwork_uri, sizeof(track->artwork_uri), 0) ||
        !object_field(begin, end, "license_uri", track->license_uri, sizeof(track->license_uri), 0) ||
        !object_field(begin, end, "attribution", track->attribution, sizeof(track->attribution), 0)) return 0;
    if (!object_duration(begin, end, &track->duration_ms)) return 0;
    return 1;
}

static int parse_snapshot(const char *json) {
    const char *tracks = strstr(json, "\"tracks\"");
    const char *p;
    if (strstr(json, "\"schema\":1") == NULL || tracks == NULL) return 0;
    p = strchr(tracks, '[');
    if (p == NULL) return 0;
    ++p;
    for (;;) {
        const char *begin, *end, *next;
        p = skip_space(p);
        if (*p == ']') return 1;
        if (*p != '{') return 0;
        if (sCount >= PORT_ONLINE_MUSIC_MAX) return 1;
        begin = ++p;
        /* Find this object's closing brace while respecting quoted strings and nested values. */
        {
            int depth = 1, quoted = 0, escaped = 0;
            for (; *p != '\0' && depth > 0; ++p) {
                if (quoted) {
                    if (escaped) escaped = 0;
                    else if (*p == '\\') escaped = 1;
                    else if (*p == '"') quoted = 0;
                } else if (*p == '"') quoted = 1;
                else if (*p == '{') ++depth;
                else if (*p == '}') --depth;
            }
            if (depth != 0) return 0;
            end = p - 1;
        }
        if (!parse_track(begin, end, &sTracks[sCount])) return 0;
        ++sCount;
        next = skip_space(p);
        if (*next == ',') p = next + 1;
        else if (*next == ']') return 1;
        else return 0;
    }
}

void PortOnlineMusic_Init(void) {
    const char *path;
    FILE *file;
    char *json;
    long size;
    if (sInitialized) return;
    path = getenv("BT3_ONLINE_MUSIC_SNAPSHOT");
    if (path == NULL || path[0] == '\0') return;
    file = fopen(path, "rb");
    if (file == NULL) return;
    if (fseek(file, 0, SEEK_END) != 0 || (size = ftell(file)) < 0 ||
        (unsigned long)size > SNAPSHOT_MAX_BYTES || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return;
    }
    json = (char *)malloc((size_t)size + 1);
    if (json == NULL) {
        fclose(file);
        return;
    }
    if (fread(json, 1, (size_t)size, file) != (size_t)size) {
        free(json);
        fclose(file);
        return;
    }
    fclose(file);
    json[size] = '\0';
    if (!parse_snapshot(json)) {
        memset(sTracks, 0, sizeof(sTracks));
        sCount = 0;
    }
    free(json);
    sInitialized = 1;
}

int PortOnlineMusic_Count(void) {
    PortOnlineMusic_Init();
    return sCount;
}

const PortOnlineMusicTrack *PortOnlineMusic_Get(int index) {
    PortOnlineMusic_Init();
    return index >= 0 && index < sCount ? &sTracks[index] : NULL;
}

const PortOnlineMusicTrack *PortOnlineMusic_Find(const char *stable_id) {
    int i;
    PortOnlineMusic_Init();
    if (stable_id == NULL || stable_id[0] == '\0') return NULL;
    for (i = 0; i < sCount; ++i) {
        if (strcmp(sTracks[i].id, stable_id) == 0) return &sTracks[i];
    }
    return NULL;
}
