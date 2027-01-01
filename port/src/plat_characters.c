/*
 * Character package registry.
 *
 * This module owns the installed-package registry and typed resource metadata.
 * Character select retains a package runtime ID while passing its validated base ID
 * to stock gameplay tables; battle loading consumes the package resources separately.
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "plat_characters.h"
#if defined(__GNUC__) || defined(__clang__)
extern int PortZwRuntime_ProcessPendingRecipes(void) __attribute__((weak));
#endif

#define PORT_CHAR_MANIFEST "character.json"
#define PORT_CHAR_MANIFEST_MAX (64 * 1024)
#define PORT_CHAR_MAX_ASSETS 128
#define PORT_CHAR_ASSET_MAX (128L * 1024L * 1024L)
#define PORT_CHAR_TOTAL_MAX (512L * 1024L * 1024L)
#define PORT_CHAR_PATH_MAX 512
#define PORT_CHAR_DEPTH_MAX 16
#define PORT_CHAR_FILE_SECTOR 2048L

/* File_Request reads whole sectors into fixed game buffers. These are the actual
   capacities used by the portrait, fighter model/animation, voice and member-data loaders. */
static const long sResourceBufferCapacity[PORT_CHAR_RESOURCE_COUNT] = {
    0x16800L,   /* character-select portrait */
    0xCE000L,   /* fighter model */
    0x160800L,  /* animation A */
    0xCE800L,   /* animation B */
    0x90800L,   /* character voice bank */
    0x1000L     /* per-side character data */
};

static int resource_fits_buffer(PortCharacterResource role, long file_size) {
    long transfer_size;
    if (role < 0 || role >= PORT_CHAR_RESOURCE_COUNT || file_size <= 0) return 0;
    /* File_Request/ADXF transfer complete 2048-byte sectors, not just file_size bytes. */
    transfer_size = ((file_size + PORT_CHAR_FILE_SECTOR - 1) / PORT_CHAR_FILE_SECTOR) * PORT_CHAR_FILE_SECTOR;
    return transfer_size <= sResourceBufferCapacity[role];
}

unsigned PortCharacters_ResourceCapacity(PortCharacterResource role) {
    if (role < 0 || role >= PORT_CHAR_RESOURCE_COUNT) return 0;
    return (unsigned)sResourceBufferCapacity[role];
}

typedef struct Json {
    const char *p;
    const char *end;
    int depth;
} Json;

typedef struct CharPackage {
    PortCharacterInfo info;
    int asset_count;
} CharPackage;

static CharPackage sPackages[PORT_CHARACTER_MAX];
static int sCount;
static int sDone;
static char sDirectory[512];

static void ws(Json *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\r' || *j->p == '\n')) {
        j->p++;
    }
}

/* Decodes a JSON string into a bounded UTF-8 byte buffer. Unicode escapes are rejected rather than
   incorrectly converting a surrogate pair or silently changing a package ID/path. */
static int string_value(Json *j, char *out, size_t cap) {
    size_t n = 0;
    ws(j);
    if (j->p >= j->end || *j->p++ != '"') return 0;
    while (j->p < j->end && *j->p != '"') {
        unsigned char c = (unsigned char)*j->p++;
        if (c == '\\') {
            if (j->p >= j->end) return 0;
            c = (unsigned char)*j->p++;
            switch (c) {
                case '"': case '\\': case '/': break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case 'u': return 0;
                default: return 0;
            }
        }
        if (c < 0x20 || n + 1 >= cap) return 0;
        out[n++] = (char)c;
    }
    if (j->p >= j->end || *j->p++ != '"') return 0;
    out[n] = '\0';
    return 1;
}

static int skip_value(Json *j);

static int skip_array(Json *j) {
    ws(j);
    if (j->p >= j->end || *j->p++ != '[') return 0;
    ws(j);
    if (j->p < j->end && *j->p == ']') { j->p++; return 1; }
    for (;;) {
        if (!skip_value(j)) return 0;
        ws(j);
        if (j->p >= j->end) return 0;
        if (*j->p == ']') { j->p++; return 1; }
        if (*j->p++ != ',') return 0;
        ws(j);
        if (j->p < j->end && *j->p == ']') return 0;
    }
}

static int skip_object(Json *j) {
    char key[256];
    ws(j);
    if (j->p >= j->end || *j->p++ != '{') return 0;
    ws(j);
    if (j->p < j->end && *j->p == '}') { j->p++; return 1; }
    for (;;) {
        if (!string_value(j, key, sizeof(key))) return 0;
        ws(j);
        if (j->p >= j->end || *j->p++ != ':') return 0;
        if (!skip_value(j)) return 0;
        ws(j);
        if (j->p >= j->end) return 0;
        if (*j->p == '}') { j->p++; return 1; }
        if (*j->p++ != ',') return 0;
        ws(j);
        if (j->p < j->end && *j->p == '}') return 0;
    }
}

/* Used only when skipping a JSON string whose value is not needed. */
static int skip_long_string(Json *j) {
    int escaped = 0;
    /* The cursor points at the opening quote; consume it before scanning content. */
    if (j->p >= j->end || *j->p++ != '"') return 0;
    while (j->p < j->end) {
        char c = *j->p++;
        if (escaped) escaped = 0;
        else if (c == '\\') escaped = 1;
        else if (c == '"') return 1;
        else if ((unsigned char)c < 0x20) return 0;
    }
    return 0;
}

static int skip_value(Json *j) {
    ws(j);
    if (j->p >= j->end || j->depth >= PORT_CHAR_DEPTH_MAX) return 0;
    if (*j->p == '"') return skip_long_string(j);
    if (*j->p == '{') { j->depth++; { int ok = skip_object(j); j->depth--; return ok; } }
    if (*j->p == '[') { j->depth++; { int ok = skip_array(j); j->depth--; return ok; } }
    {
        const char *start = j->p;
        const char *p;
        if (j->end - j->p >= 4 && memcmp(j->p, "true", 4) == 0) j->p += 4;
        else if (j->end - j->p >= 5 && memcmp(j->p, "false", 5) == 0) j->p += 5;
        else if (j->end - j->p >= 4 && memcmp(j->p, "null", 4) == 0) j->p += 4;
        else {
            p = j->p;
            if (p < j->end && *p == '-') p++;
            if (p >= j->end) return 0;
            if (*p == '0') p++;
            else {
                if (*p < '1' || *p > '9') return 0;
                while (p < j->end && *p >= '0' && *p <= '9') p++;
            }
            if (p < j->end && *p == '.') {
                p++;
                if (p >= j->end || *p < '0' || *p > '9') return 0;
                while (p < j->end && *p >= '0' && *p <= '9') p++;
            }
            if (p < j->end && (*p == 'e' || *p == 'E')) {
                p++;
                if (p < j->end && (*p == '+' || *p == '-')) p++;
                if (p >= j->end || *p < '0' || *p > '9') return 0;
                while (p < j->end && *p >= '0' && *p <= '9') p++;
            }
            j->p = p;
        }
        if (j->p == start) return 0;
        if (j->p < j->end && *j->p != ',' && *j->p != ']' && *j->p != '}' &&
            *j->p != ' ' && *j->p != '\t' && *j->p != '\r' && *j->p != '\n') return 0;
        return 1;
    }
}

/* Finds a top-level property and returns its raw JSON value span. */
static int field_span(const char *data, size_t size, const char *wanted, const char **begin, const char **end) {
    Json j;
    char key[256];
    j.p = data; j.end = data + size; j.depth = 0;
    ws(&j);
    if (j.p >= j.end || *j.p++ != '{') return 0;
    ws(&j);
    {
        int found = 0;
        const char *saved_begin = NULL, *saved_end = NULL;
        while (j.p < j.end && *j.p != '}') {
            const char *value;
            Json v;
            if (!string_value(&j, key, sizeof(key))) return 0;
            ws(&j);
            if (j.p >= j.end || *j.p++ != ':') return 0;
            ws(&j);
            value = j.p;
            v = j;
            if (!skip_value(&v)) return 0;
            if (strcmp(key, wanted) == 0) {
                if (found) return 0;
                found = 1;
                saved_begin = value;
                saved_end = v.p;
            }
            j = v;
            ws(&j);
            if (j.p < j.end && *j.p == ',') {
                j.p++; ws(&j);
                if (j.p < j.end && *j.p == '}') return 0;
            } else break;
        }
        if (j.p >= j.end || *j.p++ != '}') return 0;
        ws(&j);
        if (j.p != j.end || !found) return 0;
        *begin = saved_begin;
        *end = saved_end;
        return 1;
    }
}

static int read_string_field(const char *data, size_t size, const char *key, char *out, size_t cap) {
    const char *b, *e;
    Json j;
    if (!field_span(data, size, key, &b, &e)) return 0;
    j.p = b; j.end = e; j.depth = 0;
    return string_value(&j, out, cap) && j.p == j.end;
}

static int read_int_field(const char *data, size_t size, const char *key, int *out) {
    const char *b, *e;
    char num[32], *tail;
    size_t n;
    long value;
    if (!field_span(data, size, key, &b, &e)) return 0;
    n = (size_t)(e - b);
    if (n == 0 || n >= sizeof(num)) return 0;
    memcpy(num, b, n); num[n] = '\0';
    errno = 0;
    value = strtol(num, &tail, 10);
    if (errno != 0 || tail == num || *tail != '\0' || value < 0 || value > 0x7fffffffL) return 0;
    *out = (int)value;
    return 1;
}

static int safe_relative_path(const char *path) {
    const char *p = path, *part = path;
    if (path[0] == '\0' || path[0] == '/' || strchr(path, '\\') != NULL || strchr(path, ':') != NULL) return 0;
    while (*p != '\0') {
        if (*p == '/') {
            size_t n = (size_t)(p - part);
            if (n == 0 || (n == 1 && part[0] == '.') || (n == 2 && part[0] == '.' && part[1] == '.')) return 0;
            part = p + 1;
        }
        p++;
    }
    return p != part && !(p - part == 1 && part[0] == '.') &&
           !(p - part == 2 && part[0] == '.' && part[1] == '.');
}

static int validate_asset(const char *package_dir, const char *relative, long *size_out) {
    char walk[PORT_CHAR_PATH_MAX + 512];
    struct stat st;
    const char *p;
    size_t n, walk_len, package_len, relative_len;
    if (!safe_relative_path(relative)) return 0;
    package_len = strlen(package_dir);
    relative_len = strlen(relative);
    if (package_len + relative_len + 2 >= sizeof(walk)) return 0;
    memcpy(walk, package_dir, package_len + 1u);
    walk_len = package_len;
    p = relative;
    while (*p != '\0') {
        const char *slash = strchr(p, '/');
        n = slash != NULL ? (size_t)(slash - p) : strlen(p);
        if (walk_len + n + 2 >= sizeof(walk)) return 0;
        walk[walk_len++] = '/';
        memcpy(walk + walk_len, p, n);
        walk_len += n;
        walk[walk_len] = '\0';
        if (lstat(walk, &st) != 0) return 0;
        if (slash != NULL) {
            if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode)) return 0;
            p = slash + 1;
        } else {
            if (!S_ISREG(st.st_mode) || S_ISLNK(st.st_mode) || st.st_size <= 0 ||
                st.st_size > PORT_CHAR_ASSET_MAX) return 0;
            *size_out = (long)st.st_size;
            return 1;
        }
    }
    return 0;
}

/* Check earlier entries in-place so manifest validation does not reserve a
   64 KiB path matrix on the caller's stack. The allow-list is capped at 128 items. */
static int asset_seen_before(const char *array_begin, const char *current,
                             const char *array_end, const char *wanted) {
    Json previous;
    char asset[PORT_CHAR_PATH_MAX];

    previous.p = array_begin;
    previous.end = array_end;
    previous.depth = 0;
    ws(&previous);
    if (previous.p >= previous.end || *previous.p++ != '[') return -1;
    ws(&previous);
    while (previous.p < current) {
        if (!string_value(&previous, asset, sizeof(asset))) return -1;
        if (strcmp(asset, wanted) == 0) return 1;
        ws(&previous);
        if (previous.p < current) {
            if (previous.p >= previous.end || *previous.p++ != ',') return -1;
            ws(&previous);
        }
    }
    return previous.p == current ? 0 : -1;
}

static int read_assets(const char *data, size_t size, CharPackage *pkg, const char *dir,
                       int target_index, char *target_path, size_t target_capacity,
                       long *target_size, PortCharacterAssetInfo *assets_out,
                       int assets_capacity,
                       const char *const resource_paths[PORT_CHAR_RESOURCE_COUNT],
                       long resource_sizes[PORT_CHAR_RESOURCE_COUNT]) {
    const char *b, *e;
    Json j;
    long total = 0;
    int resource_found[PORT_CHAR_RESOURCE_COUNT] = {0};
    int i;
    if ((resource_paths == NULL) != (resource_sizes == NULL)) return 0;
    if (target_index >= 0 &&
        (target_path == NULL || target_capacity == 0 || target_size == NULL)) return 0;
    if (assets_out != NULL && assets_capacity <= 0) return 0;
    if (!field_span(data, size, "assets", &b, &e)) return 0;
    j.p = b; j.end = e; j.depth = 0;
    ws(&j);
    if (j.p >= j.end || *j.p++ != '[') return 0;
    ws(&j);
    while (j.p < j.end && *j.p != ']') {
        const char *asset_begin = j.p;
        char asset[PORT_CHAR_PATH_MAX];
        long bytes;
        int duplicate;
        if (pkg->asset_count >= PORT_CHAR_MAX_ASSETS || !string_value(&j, asset, sizeof(asset))) return 0;
        duplicate = asset_seen_before(b, asset_begin, e, asset);
        if (duplicate != 0) return 0;
        if (!validate_asset(dir, asset, &bytes) || total > PORT_CHAR_TOTAL_MAX - bytes) return 0;
        total += bytes;
        if (resource_paths != NULL) {
            for (i = 0; i < PORT_CHAR_RESOURCE_COUNT; i++) {
                if (strcmp(asset, resource_paths[i]) == 0) {
                    resource_found[i] = 1;
                    resource_sizes[i] = bytes;
                }
            }
        }
        if (pkg->asset_count == target_index) {
            size_t path_size = strlen(asset) + 1u;
            if (path_size > target_capacity) return 0;
            memcpy(target_path, asset, path_size);
            *target_size = bytes;
        }
        if (assets_out != NULL) {
            PortCharacterAssetInfo *item;
            size_t path_size = strlen(asset) + 1u;
            if (pkg->asset_count >= assets_capacity ||
                path_size > sizeof(assets_out[0].relative_path)) return 0;
            item = &assets_out[pkg->asset_count];
            memcpy(item->relative_path, asset, path_size);
            item->size_bytes = (uint64_t)bytes;
        }
        pkg->asset_count++;
        ws(&j);
        if (j.p < j.end && *j.p == ',') {
            j.p++; ws(&j);
            if (j.p < j.end && *j.p == ']') return 0;
        } else break;
    }
    if (j.p >= j.end || *j.p++ != ']') return 0;
    ws(&j);
    return j.p == j.end && pkg->asset_count > 0;
}

static uint32_t package_hash(const char *id) {
    uint32_t h = 2166136261u;
    const unsigned char *p = (const unsigned char *)id;
    while (*p != 0) { h ^= *p++; h *= 16777619u; }
    return 0x80000000u | (h & 0x7fffffffu);
}

static int valid_id(const char *id) {
    size_t n = strlen(id), i;
    if (n < 2 || n > 64 || !isalnum((unsigned char)id[0])) return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)id[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '.' && c != '_' && c != '-') return 0;
    }
    return 1;
}


static const char *sResourceKeys[PORT_CHAR_RESOURCE_COUNT] = {
    "portrait", "model", "animation_a", "animation_b", "voice", "side_data"
};

/* Parse the entire allow-list; do not accept a match in a malformed/truncated array. */
static int asset_is_declared(const char *data, size_t size, const char *wanted) {
    const char *b, *e;
    Json j;
    int found = 0;
    if (!field_span(data, size, "assets", &b, &e)) return 0;
    j.p = b; j.end = e; j.depth = 0;
    ws(&j);
    if (j.p >= j.end || *j.p++ != '[') return 0;
    ws(&j);
    while (j.p < j.end && *j.p != ']') {
        char asset[PORT_CHAR_PATH_MAX];
        if (!string_value(&j, asset, sizeof(asset))) return 0;
        if (strcmp(asset, wanted) == 0) found = 1;
        ws(&j);
        if (j.p < j.end && *j.p == ',') {
            j.p++; ws(&j);
            if (j.p < j.end && *j.p == ']') return 0;
        } else break;
    }
    if (j.p >= j.end || *j.p++ != ']') return 0;
    ws(&j);
    return j.p == e && found;
}

/* Resolve all required resource-role spans in one traversal of resources{}.
   Unknown properties remain accepted for forward-compatible manifest extensions. */
static int resource_field_spans(const char *data, size_t size,
                                const char **begins, const char **ends) {
    Json j;
    int found[PORT_CHAR_RESOURCE_COUNT] = {0};
    char key[256];
    int i;

    j.p = data;
    j.end = data + size;
    j.depth = 0;
    ws(&j);
    if (j.p >= j.end || *j.p++ != '{') return 0;
    ws(&j);
    while (j.p < j.end && *j.p != '}') {
        const char *value_begin;
        Json value;
        int role = -1;

        if (!string_value(&j, key, sizeof(key))) return 0;
        for (i = 0; i < PORT_CHAR_RESOURCE_COUNT; i++) {
            if (strcmp(key, sResourceKeys[i]) == 0) {
                role = i;
                break;
            }
        }
        ws(&j);
        if (j.p >= j.end || *j.p++ != ':') return 0;
        ws(&j);
        value_begin = j.p;
        value = j;
        if (!skip_value(&value)) return 0;
        if (role >= 0) {
            if (found[role]) return 0;
            found[role] = 1;
            begins[role] = value_begin;
            ends[role] = value.p;
        }
        j = value;
        ws(&j);
        if (j.p < j.end && *j.p == ',') {
            j.p++;
            ws(&j);
            if (j.p < j.end && *j.p == '}') return 0;
        } else {
            break;
        }
    }
    if (j.p >= j.end || *j.p++ != '}') return 0;
    ws(&j);
    if (j.p != j.end) return 0;
    for (i = 0; i < PORT_CHAR_RESOURCE_COUNT; i++) {
        if (!found[i]) return 0;
    }
    return 1;
}

/* Extract and validate the typed resource paths before validating assets. */
static int resource_is_optional(PortCharacterResource role) {
    return role == PORT_CHAR_RESOURCE_VOICE || role == PORT_CHAR_RESOURCE_SIDE_DATA;
}

static int read_resource_paths(const char *data, size_t size,
                               char paths[PORT_CHAR_RESOURCE_COUNT][PORT_CHAR_PATH_MAX]) {
    const char *rb, *re;
    const char *begins[PORT_CHAR_RESOURCE_COUNT];
    const char *ends[PORT_CHAR_RESOURCE_COUNT];
    int i;
    if (!field_span(data, size, "resources", &rb, &re) ||
        !resource_field_spans(rb, (size_t)(re - rb), begins, ends)) return 0;
    for (i = 0; i < PORT_CHAR_RESOURCE_COUNT; i++) {
        Json value;
        value.p = begins[i];
        value.end = ends[i];
        value.depth = 0;
        if (!string_value(&value, paths[i], sizeof(paths[i])) || value.p != value.end)
            return 0;
        if (paths[i][0] == '\0') {
            if (!resource_is_optional((PortCharacterResource)i)) return 0;
            continue;
        }
        if (!safe_relative_path(paths[i])) return 0;
    }
    return 1;
}

/* Sizes come from read_assets(), which already performed the filesystem checks. */
static int validate_resource_roles(
        const char paths[PORT_CHAR_RESOURCE_COUNT][PORT_CHAR_PATH_MAX],
        const long sizes[PORT_CHAR_RESOURCE_COUNT]) {
    int i;
    for (i = 0; i < PORT_CHAR_RESOURCE_COUNT; i++) {
        if (paths[i][0] == '\0' && resource_is_optional((PortCharacterResource)i))
            continue;
        if (!resource_fits_buffer((PortCharacterResource)i, sizes[i])) return 0;
    }
    return 1;
}

/* Read one bounded regular-file manifest and verify both read and close results. */
static int read_manifest_file(const char *manifest,
                              char data[PORT_CHAR_MANIFEST_MAX + 1],
                              size_t *size_out) {
    struct stat st;
    FILE *fp;
    size_t got;
    int read_error, close_error;
    if (manifest == NULL || size_out == NULL ||
        lstat(manifest, &st) != 0 || !S_ISREG(st.st_mode) || S_ISLNK(st.st_mode) ||
        st.st_size <= 0 || st.st_size > PORT_CHAR_MANIFEST_MAX) return 0;
    fp = fopen(manifest, "rb");
    if (fp == NULL) return 0;
    got = fread(data, 1, (size_t)st.st_size, fp);
    read_error = ferror(fp);
    close_error = fclose(fp);
    if (read_error || close_error != 0 || got != (size_t)st.st_size) return 0;
    data[got] = '\0';
    *size_out = got;
    return 1;
}

static int load_package(const char *dir, const char *folder, CharPackage *pkg, int diagnostics) {
    char manifest[1024], package_dir[1024], data[PORT_CHAR_MANIFEST_MAX + 1];
    char type[32];
    char resource_paths[PORT_CHAR_RESOURCE_COUNT][PORT_CHAR_PATH_MAX];
    long resource_sizes[PORT_CHAR_RESOURCE_COUNT] = {0};
    const char *resource_path_refs[PORT_CHAR_RESOURCE_COUNT];
    int resource_index;
    size_t got;
    int schema, base;
    long name_len;
    memset(pkg, 0, sizeof(*pkg));
    if (snprintf(package_dir, sizeof(package_dir), "%s/%s", dir, folder) >= (int)sizeof(package_dir) ||
        snprintf(manifest, sizeof(manifest), "%s/%s", package_dir, PORT_CHAR_MANIFEST) >= (int)sizeof(manifest)) return 0;
    if (!read_manifest_file(manifest, data, &got)) return 0;
    if (!read_int_field(data, got, "schema", &schema) || schema != 2) {
        if (diagnostics) fprintf(stderr, "bt3: characters: %s: invalid schema\\n", folder); return 0;
    }
    if (!read_string_field(data, got, "package_type", type, sizeof(type)) || strcmp(type, "fighter") != 0) {
        if (diagnostics) fprintf(stderr, "bt3: characters: %s: invalid package_type\\n", folder); return 0;
    }
    if (!read_string_field(data, got, "id", pkg->info.package_id, sizeof(pkg->info.package_id)) ||
        !valid_id(pkg->info.package_id)) {
        if (diagnostics) fprintf(stderr, "bt3: characters: %s: invalid id\\n", folder); return 0;
    }
    if (!read_string_field(data, got, "name", pkg->info.name, sizeof(pkg->info.name)) ||
        pkg->info.name[0] == '\0') {
        if (diagnostics) fprintf(stderr, "bt3: characters: %s: invalid name\\n", folder); return 0;
    }
    if (!read_string_field(data, got, "version", pkg->info.version, sizeof(pkg->info.version)) ||
        pkg->info.version[0] == '\0') {
        if (diagnostics) fprintf(stderr, "bt3: characters: %s: invalid version\\n", folder); return 0;
    }
    if (!read_int_field(data, got, "base_character_id", &base) || base > 0xA0) {
        if (diagnostics) fprintf(stderr, "bt3: characters: %s: invalid base_character_id\\n", folder); return 0;
    }
    if (!read_resource_paths(data, got, resource_paths)) {
        if (diagnostics) fprintf(stderr, "bt3: characters: %s: invalid resources map or file capacity\\n", folder); return 0;
    }
    for (resource_index = 0; resource_index < PORT_CHAR_RESOURCE_COUNT; resource_index++)
        resource_path_refs[resource_index] = resource_paths[resource_index];
    if (!read_assets(data, got, pkg, package_dir, -1, NULL, 0, NULL, NULL, 0,
                     resource_path_refs, resource_sizes)) {
        if (diagnostics) fprintf(stderr, "bt3: characters: %s: invalid assets list or file\\n", folder); return 0;
    }
    if (!validate_resource_roles(resource_paths, resource_sizes)) {
        if (diagnostics) fprintf(stderr, "bt3: characters: %s: invalid resources map or file capacity\\n", folder); return 0;
    }
    pkg->info.base_character_id = base;
    pkg->info.runtime_id = package_hash(pkg->info.package_id);
    name_len = snprintf(pkg->info.directory, sizeof(pkg->info.directory), "%s", package_dir);
    return name_len > 0 && name_len < (long)sizeof(pkg->info.directory);
}

static int folder_cmp(const void *a, const void *b) {
    return strcasecmp((const char *)a, (const char *)b);
}

static int scan_directory(const char *directory, CharPackage *packages,
                           int capacity, int diagnostics) {
    char folders[PORT_CHARACTER_MAX * 2][128];
    DIR *d;
    struct dirent *de;
    int n = 0, i, count = 0;
    size_t directory_len;
    if (directory == NULL || packages == NULL || capacity <= 0) return 0;
    directory_len = strlen(directory);
    d = opendir(directory);
    if (d == NULL) return 0;
    while ((de = readdir(d)) != NULL && n < PORT_CHARACTER_MAX * 2) {
        char path[1024];
        struct stat st;
        size_t name_len;
        if (de->d_name[0] == '.') continue;
        name_len = strlen(de->d_name);
        if (name_len >= sizeof(folders[0]) ||
            directory_len + name_len + 2u >= sizeof(path)) continue;
        memcpy(path, directory, directory_len);
        path[directory_len] = '/';
        memcpy(path + directory_len + 1u, de->d_name, name_len + 1u);
        if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode))
            memcpy(folders[n++], de->d_name, name_len + 1u);
    }
    closedir(d);
    qsort(folders, (size_t)n, sizeof(folders[0]), folder_cmp);
    for (i = 0; i < n && count < capacity; i++) {
        CharPackage candidate;
        int k, collision = 0;
        if (!load_package(directory, folders[i], &candidate, diagnostics)) {
            if (diagnostics) fprintf(stderr, "bt3: characters: ignored invalid package folder '%s'\\n", folders[i]);
            continue;
        }
        for (k = 0; k < count; k++) {
            if (strcmp(packages[k].info.package_id, candidate.info.package_id) == 0 ||
                packages[k].info.runtime_id == candidate.info.runtime_id) {
                collision = 1;
                break;
            }
        }
        if (collision) {
            if (diagnostics) fprintf(stderr, "bt3: characters: duplicate package id/hash '%s' ignored\\n", candidate.info.package_id);
            continue;
        }
        packages[count++] = candidate;
        if (diagnostics) fprintf(stderr, "bt3: characters: registered fighter '%s' (base 0x%02X; battle entry gated)\\n",
                                 candidate.info.name, candidate.info.base_character_id);
    }
    if (diagnostics && n > PORT_CHARACTER_MAX)
        fprintf(stderr, "bt3: characters: package scan limit reached\\n");
    return count;
}

static void scan_packages(void) {
    const char *mods = getenv("BT3_MODS");
    const char *override = getenv("BT3_CHARACTERS");
    if (override != NULL && override[0] != '\0')
        snprintf(sDirectory, sizeof(sDirectory), "%s", override);
    else
        snprintf(sDirectory, sizeof(sDirectory), "%s/characters", mods != NULL ? mods : "gamedata/mods");
    sCount = scan_directory(sDirectory, sPackages, PORT_CHARACTER_MAX, 1);
}

int PortCharacters_EnumerateDirectory(const char *directory,
                                      PortCharacterInfo *out, int capacity) {
    CharPackage packages[PORT_CHARACTER_MAX];
    int count, i, limit;
    if (directory == NULL || directory[0] == '\0' || out == NULL || capacity <= 0) return -1;
    limit = capacity > PORT_CHARACTER_MAX ? PORT_CHARACTER_MAX : capacity;
    memset(out, 0, (size_t)limit * sizeof(*out));
    count = scan_directory(directory, packages, PORT_CHARACTER_MAX, 0);
    if (count > limit) count = limit;
    for (i = 0; i < count; i++) out[i] = packages[i].info;
    return count;
}


/* Custom runtime IDs are namespaced with the high bit. The registry lookup is still
   required: an arbitrary high-bit value is not a valid installed character. */
int PortCharacters_IsCustomRuntimeId(uint32_t runtime_id) {
    return (runtime_id & PORT_CHARACTER_ID_CUSTOM) != 0 &&
           PortCharacters_Find(runtime_id) != NULL;
}

/* Gameplay tables are indexed by the stock base ID, while package resources remain
   addressed by runtime_id. Keep the two identities separate at every call site. */
int PortCharacters_GetBaseCharacterId(uint32_t runtime_id, int *base_character_id) {
    const PortCharacterInfo *info;
    if (base_character_id == NULL) return 0;
    *base_character_id = -1;
    info = PortCharacters_Find(runtime_id);
    if (info == NULL || info->base_character_id < 0 || info->base_character_id > 0xA0) return 0;
    *base_character_id = info->base_character_id;
    return 1;
}

/* Shared manifest reader: validates the package directory and checks read/close errors. */
static int read_package_manifest(const PortCharacterInfo *info,
                                 char data[PORT_CHAR_MANIFEST_MAX + 1],
                                 size_t *size_out);

/* Resolve one typed resource role. Both the role map and assets allow-list are checked. */
int PortCharacters_ResolveResource(uint32_t runtime_id, PortCharacterResource role,
                                   char *out, unsigned capacity) {
    const PortCharacterInfo *info = PortCharacters_Find(runtime_id);
    char data[PORT_CHAR_MANIFEST_MAX + 1], relative[PORT_CHAR_PATH_MAX];
    size_t got;
    const char *rb, *re, *b, *e;
    Json value;
    long ignored_size;

    if (info == NULL || role < 0 || role >= PORT_CHAR_RESOURCE_COUNT ||
        out == NULL || capacity == 0 ||
        !read_package_manifest(info, data, &got)) return 0;

    if (!field_span(data, got, "resources", &rb, &re) ||
        !field_span(rb, (size_t)(re - rb), sResourceKeys[role], &b, &e)) return 0;
    value.p = b; value.end = e; value.depth = 0;
    if (!string_value(&value, relative, sizeof(relative)) || value.p != value.end ||
        !safe_relative_path(relative) || !asset_is_declared(data, got, relative) ||
        !validate_asset(info->directory, relative, &ignored_size) ||
        !resource_fits_buffer(role, ignored_size)) return 0;
    if (snprintf(out, capacity, "%s/%s", info->directory, relative) >= (int)capacity) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

/* Resolve only files explicitly listed in a package's validated assets array.
   This is a package-level resolver, not yet connected to stock character file IDs. */
int PortCharacters_ResolveAsset(uint32_t runtime_id, const char *relative, char *out, unsigned capacity) {
    const PortCharacterInfo *info = PortCharacters_Find(runtime_id);
    char data[PORT_CHAR_MANIFEST_MAX + 1];
    size_t got;
    const char *b, *e;
    Json j;
    int found = 0;
    long ignored_size;

    if (info == NULL || relative == NULL || out == NULL || capacity == 0 ||
        !safe_relative_path(relative) ||
        !read_package_manifest(info, data, &got)) return 0;

    if (!field_span(data, got, "assets", &b, &e)) return 0;
    j.p = b; j.end = e; j.depth = 0;
    ws(&j);
    if (j.p >= j.end || *j.p++ != '[') return 0;
    ws(&j);
    while (j.p < j.end && *j.p != ']') {
        char asset[PORT_CHAR_PATH_MAX];
        if (!string_value(&j, asset, sizeof(asset))) return 0;
        if (strcmp(asset, relative) == 0) found = 1;
        ws(&j);
        if (j.p < j.end && *j.p == ',') {
            j.p++; ws(&j);
            if (j.p < j.end && *j.p == ']') return 0;
        } else break;
    }
    if (j.p >= j.end || *j.p++ != ']' || !found) return 0;
    ws(&j);
    if (j.p != j.end || !validate_asset(info->directory, relative, &ignored_size)) return 0;
    if (snprintf(out, capacity, "%s/%s", info->directory, relative) >= (int)capacity) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

/* Read the current manifest again for metadata enumeration. The registry remains a
   startup snapshot, but files may be changed or removed while the process is alive. */
static int read_package_manifest(const PortCharacterInfo *info,
                                 char data[PORT_CHAR_MANIFEST_MAX + 1],
                                 size_t *size_out) {
    char manifest[1024];
    struct stat package_st;
    if (info == NULL || size_out == NULL ||
        lstat(info->directory, &package_st) != 0 ||
        !S_ISDIR(package_st.st_mode) || S_ISLNK(package_st.st_mode) ||
        snprintf(manifest, sizeof(manifest), "%s/%s",
                 info->directory, PORT_CHAR_MANIFEST) >= (int)sizeof(manifest)) return 0;
    return read_manifest_file(manifest, data, size_out);
}

static int package_asset_count(const PortCharacterInfo *info) {
    char data[PORT_CHAR_MANIFEST_MAX + 1];
    CharPackage verified;
    size_t size;
    if (info == NULL) return 0;
    memset(&verified, 0, sizeof(verified));
    if (!read_package_manifest(info, data, &size) ||
        !read_assets(data, size, &verified, info->directory, -1, NULL, 0, NULL, NULL, 0, NULL, NULL)) return 0;
    return verified.asset_count;
}

int PortCharacters_GetPackageAssetCount(const PortCharacterInfo *info) {
    return package_asset_count(info);
}

static int package_get_asset(const PortCharacterInfo *info, int expected_count,
                             int index, PortCharacterAssetInfo *out) {
    char data[PORT_CHAR_MANIFEST_MAX + 1];
    CharPackage verified;
    size_t size;
    int count;
    long bytes = 0;
    if (out == NULL) return 0;
    memset(out, 0, sizeof(*out));
    memset(&verified, 0, sizeof(verified));
    if (info == NULL || index < 0 ||
        !read_package_manifest(info, data, &size)) return 0;
    if (!read_assets(data, size, &verified, info->directory, index,
                     out->relative_path, sizeof(out->relative_path), &bytes, NULL, 0, NULL, NULL)) {
        memset(out, 0, sizeof(*out));
        return 0;
    }
    count = verified.asset_count;
    if ((expected_count >= 0 && count != expected_count) || index >= count) {
        memset(out, 0, sizeof(*out));
        return 0;
    }
    out->size_bytes = (uint64_t)bytes;
    return 1;
}

int PortCharacters_GetPackageAsset(const PortCharacterInfo *info, int index,
                                   PortCharacterAssetInfo *out) {
    return package_get_asset(info, -1, index, out);
}

/* Validate and enumerate the complete allow-list with one manifest read per package. */
int PortCharacters_GetPackageAssets(const PortCharacterInfo *info,
                                    PortCharacterAssetInfo *out, int capacity) {
    char data[PORT_CHAR_MANIFEST_MAX + 1];
    CharPackage verified;
    size_t size;
    int count;
    if (out == NULL || capacity <= 0 || capacity > PORT_CHARACTER_MAX_ASSETS) return 0;
    memset(out, 0, (size_t)capacity * sizeof(*out));
    memset(&verified, 0, sizeof(verified));
    if (info == NULL || !read_package_manifest(info, data, &size) ||
        !read_assets(data, size, &verified, info->directory, -1, NULL, 0, NULL,
                     out, capacity, NULL, NULL)) {
        memset(out, 0, (size_t)capacity * sizeof(*out));
        return 0;
    }
    count = verified.asset_count;
    return count;
}

int PortCharacters_AssetCount(uint32_t runtime_id) {
    int i;
    if (PortCharacters_Find(runtime_id) == NULL) return 0;
    for (i = 0; i < sCount; i++) {
        if (sPackages[i].info.runtime_id == runtime_id) return sPackages[i].asset_count;
    }
    return 0;
}

int PortCharacters_GetAsset(uint32_t runtime_id, int index, PortCharacterAssetInfo *out) {
    const PortCharacterInfo *info = PortCharacters_Find(runtime_id);
    int count = PortCharacters_AssetCount(runtime_id);
    if (info == NULL) {
        if (out != NULL) memset(out, 0, sizeof(*out));
        return 0;
    }
    return package_get_asset(info, count, index, out);
}

void PortCharacters_Init(void) {
    if (sDone) return;
    sDone = 1;
#if defined(__GNUC__) || defined(__clang__)
    if (PortZwRuntime_ProcessPendingRecipes != NULL)
        (void)PortZwRuntime_ProcessPendingRecipes();
#endif
    scan_packages();
}

void PortCharacters_Refresh(void) {
    memset(sPackages, 0, sizeof(sPackages));
    sCount = 0;
    sDone = 0;
    sDirectory[0] = '\0';
    PortCharacters_Init();
}

int PortCharacters_Count(void) {
    PortCharacters_Init();
    return sCount;
}

const PortCharacterInfo *PortCharacters_Get(int index) {
    PortCharacters_Init();
    return index >= 0 && index < sCount ? &sPackages[index].info : NULL;
}

const PortCharacterInfo *PortCharacters_Find(uint32_t runtime_id) {
    int i;
    PortCharacters_Init();
    for (i = 0; i < sCount; i++) {
        if (sPackages[i].info.runtime_id == runtime_id) return &sPackages[i].info;
    }
    return NULL;
}
