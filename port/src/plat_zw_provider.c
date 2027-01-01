#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include "../../include/sys/file.h"
#include "plat_zw_provider.h"
#include "plat_pak_inspector.h"

static int provider_valid_folder(const char *folder);
static int provider_fs_join(const PortZwProviderFilesystem *fs,
                            const char *relative, char *out, size_t capacity);

static const char *const sProviderRosterPrefix[] = {
#include "plat_zw_roster_prefix.inc"
};

typedef char ProviderRosterCountMustMatch[
    (sizeof(sProviderRosterPrefix) / sizeof(sProviderRosterPrefix[0]) ==
     PORT_ZW_PROVIDER_ROSTER_COUNT) ? 1 : -1];

static const char *const sProviderRosterName[] = {
#include "plat_zw_roster_names.inc"
};

typedef char ProviderRosterNameCountMustMatch[
    (sizeof(sProviderRosterName) / sizeof(sProviderRosterName[0]) ==
     PORT_ZW_PROVIDER_ROSTER_COUNT) ? 1 : -1];

int PortZwProvider_ResolveRosterFilename(void *context, const char *filename,
                                         int archive_index, int *fighter_id) {
    char lower[256];
    size_t i, n, best_length = 0u;
    int resolved_id = -1, best_id = -1;
    (void)context;
    if (filename == NULL || fighter_id == NULL) return -1;
    n = strlen(filename);
    if (n == 0u || n >= sizeof(lower)) return 0;
    for (i = 0u; i < n; ++i) {
        unsigned char ch = (unsigned char)filename[i];
        lower[i] = (char)(ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch);
    }
    lower[n] = '\0';
    if (archive_index >= 0) {
        uint32_t kind;
        if (!PortZwProvider_MapArchiveIndexWithLayout(
                (uint32_t)archive_index, PORT_ZW_PROVIDER_MODEL_FILE,
                PORT_ZW_PROVIDER_FACE_FILE, PORT_ZW_PROVIDER_DATA_FILE,
                PORT_ZW_PROVIDER_ROSTER_COUNT, &resolved_id, &kind) || kind >= 10u)
            return 0;
        *fighter_id = resolved_id;
        return 1;
    }
    /* Match the original chara_of(): choose the longest roster prefix, not
       whichever shorter alias happens to appear first in the table. */
    for (i = 0u; i < PORT_ZW_PROVIDER_ROSTER_COUNT; ++i) {
        const char *prefix = sProviderRosterPrefix[i];
        size_t prefix_len = strlen(prefix);
        size_t j;
        char lowered_prefix[64];
        if (prefix_len == 0u || prefix_len >= sizeof(lowered_prefix) ||
            prefix_len > n || prefix_len <= best_length) continue;
        for (j = 0u; j < prefix_len; ++j) {
            unsigned char ch = (unsigned char)prefix[j];
            lowered_prefix[j] = (char)(ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch);
        }
        lowered_prefix[prefix_len] = '\0';
        if (strncmp(lower, lowered_prefix, prefix_len) == 0 &&
            (lower[prefix_len] == '_' || lower[prefix_len] == '.')) {
            best_id = (int)i;
            best_length = prefix_len;
        }
    }
    if (best_id < 0) return 0;
    *fighter_id = best_id;
    return 1;
}


int PortZwProvider_ResolveRosterName(void *context, const char *fighter_name,
                                     int *fighter_id) {
    char name[192];
    const unsigned char *p;
    size_t n, i;
    int numeric = 1;
    unsigned long value = 0u;
    (void)context;
    if (fighter_name == NULL || fighter_id == NULL) return 0;
    while (*fighter_name == ' ' || *fighter_name == '\t') ++fighter_name;
    n = strlen(fighter_name);
    while (n > 0u && (fighter_name[n - 1u] == ' ' ||
           fighter_name[n - 1u] == '\t' || fighter_name[n - 1u] == '\r' ||
           fighter_name[n - 1u] == '\n')) --n;
    if (n == 0u || n >= sizeof(name)) return 0;
    memcpy(name, fighter_name, n);
    name[n] = '\0';
    for (p = (const unsigned char *)name; *p != '\0'; ++p) {
        unsigned long digit;
        if (*p < '0' || *p > '9') { numeric = 0; break; }
        digit = (unsigned long)(*p - '0');
        /* Bound before multiplication so even a very long decimal string cannot wrap. */
        if (value > ((unsigned long)PORT_ZW_PROVIDER_ROSTER_COUNT - 1u - digit) / 10u)
            return 0;
        value = value * 10u + digit;
    }
    if (numeric) {
        *fighter_id = (int)value;
        return 1;
    }
    for (i = 0u; i < PORT_ZW_PROVIDER_ROSTER_COUNT; ++i) {
        if (strcasecmp(name, sProviderRosterName[i]) == 0 ||
            strcasecmp(name, sProviderRosterPrefix[i]) == 0) {
            *fighter_id = (int)i;
            return 1;
        }
    }
    return 0;
}

static int provider_parse_integer(const char *value, int *out) {
    char *end;
    long parsed;
    if (value == NULL || value[0] == '\0') return 0;
    parsed = strtol(value, &end, 10);
    if (end == value || *end != '\0' || parsed < -1L || parsed > 2147483647L) return 0;
    *out = (int)parsed;
    return 1;
}

int PortZwProvider_ParseModMetadata(const char *folder, const void *text, size_t size,
                                    PortZwProviderModInfo *out) {
    const char *bytes = (const char *)text;
    PortZwProviderModInfo parsed;
    size_t pos = 0u;
    if (!provider_valid_folder(folder) || text == NULL || out == NULL ||
        size > 65536u || (size != 0u && memchr(text, '\0', size) != NULL)) return 0;
    memset(&parsed, 0, sizeof(parsed));
    parsed.target = -1;
    parsed.template_fighter = -1;
    parsed.chara = -1;
    if (strlen(folder) >= sizeof(parsed.folder)) return 0;
    strcpy(parsed.folder, folder);
    while (pos < size) {
        char line[256];
        size_t len = 0u, start, eq;
        while (pos < size && bytes[pos] != '\n' && bytes[pos] != '\r') {
            if (len + 1u >= sizeof(line)) return 0;
            line[len++] = bytes[pos++];
        }
        while (pos < size && (bytes[pos] == '\n' || bytes[pos] == '\r')) ++pos;
        line[len] = '\0';
        start = 0u;
        while (start < len && (line[start] == ' ' || line[start] == '\t')) ++start;
        if (start == len || line[start] == '#') continue;
        eq = start;
        while (eq < len && line[eq] != '=') ++eq;
        if (eq == len) continue;
        line[eq] = '\0';
        {
            size_t key_end = eq, value_start = eq + 1u, value_end = len;
            int number;
            while (key_end > start && (line[key_end - 1u] == ' ' || line[key_end - 1u] == '\t')) line[--key_end] = '\0';
            while (value_start < value_end && (line[value_start] == ' ' || line[value_start] == '\t')) ++value_start;
            while (value_end > value_start && (line[value_end - 1u] == ' ' || line[value_end - 1u] == '\t')) line[--value_end] = '\0';
            if (strcmp(line + start, "mode") == 0) {
                if (strcmp(line + value_start, "new") == 0) parsed.is_new = 1;
                else if (strcmp(line + value_start, "replace") == 0) parsed.is_new = 0;
                else return 0;
            } else if (strcmp(line + start, "target") == 0) {
                if (!provider_parse_integer(line + value_start, &number)) return 0;
                parsed.target = number;
            } else if (strcmp(line + start, "template") == 0) {
                if (!provider_parse_integer(line + value_start, &number)) return 0;
                parsed.template_fighter = number;
            }
        }
    }
    *out = parsed;
    return 1;
}

int PortZwProvider_BuildRegistry(const PortZwProviderFolderOps *ops,
                                 PortZwProviderRegistry *out) {
    PortZwProviderRegistry built;
    uint32_t index;
    if (ops == NULL || ops->list_folder == NULL || ops->read_metadata == NULL || out == NULL) return 0;
    memset(&built, 0, sizeof(built));
    for (index = 0u; index <= PORT_ZW_PROVIDER_MAX_MODS; ++index) {
        char folder[PORT_ZW_PROVIDER_FOLDER_CAPACITY];
        char metadata[PORT_ZW_PROVIDER_METADATA_CAPACITY];
        size_t metadata_size = 0u;
        int listed, read_status;
        PortZwProviderModInfo info;
        memset(folder, 0, sizeof(folder));
        listed = ops->list_folder(ops->context, index, folder, sizeof(folder));
        if (listed == 0) {
            *out = built;
            return 1;
        }
        if (index == PORT_ZW_PROVIDER_MAX_MODS || listed != 1 || folder[0] == '\0' ||
            strlen(folder) >= sizeof(folder) || !provider_valid_folder(folder)) return 0;
        if (PortZwProvider_FindMod(&built, folder) != NULL) continue;
        memset(&info, 0, sizeof(info));
        info.target = -1;
        info.template_fighter = -1;
        info.chara = -1;
        strcpy(info.folder, folder);
        read_status = ops->read_metadata(ops->context, folder, metadata, sizeof(metadata), &metadata_size);
        if (read_status < 0 || (read_status == 1 && metadata_size > sizeof(metadata))) return 0;
        if (read_status == 1 &&
            !PortZwProvider_ParseModMetadata(folder, metadata, metadata_size, &info)) return 0;
        if (built.count >= PORT_ZW_PROVIDER_MAX_MODS) return 0;
        built.mods[built.count++] = info;
    }
    /* Hitting the cap is not treated as a complete scan: never publish a partial registry. */
    return 0;
}

const PortZwProviderModInfo *PortZwProvider_FindMod(
    const PortZwProviderRegistry *registry, const char *folder) {
    uint32_t i;
    if (registry == NULL || folder == NULL || folder[0] == '\0') return NULL;
    for (i = 0u; i < registry->count && i < PORT_ZW_PROVIDER_MAX_MODS; ++i) {
        if (strcmp(registry->mods[i].folder, folder) == 0) return &registry->mods[i];
    }
    return NULL;
}


int PortZwProvider_MapArchiveIndex(int archive_index, int content_kind,
                                   int *fighter_out, int *kind_out) {
    const int model_base = 0x590;
    const int face_base = 0x2f9;
    const int data_base = 8;
    const int roster_count = 161;
    int file_id = archive_index + 1;
    int fighter, slot, kind;
    if (fighter_out == NULL || kind_out == NULL || archive_index < 0) return 0;
    if (file_id >= model_base && file_id < model_base + roster_count * 10) {
        fighter = (file_id - model_base) / 10;
        slot = (file_id - model_base) % 10;
        if (content_kind != (slot < 8 ? 0 : slot)) return 0;
        kind = slot;
    } else if (file_id >= face_base && file_id < face_base + roster_count) {
        fighter = file_id - face_base;
        kind = 10;
    } else if (file_id >= data_base && file_id < data_base + roster_count * 2) {
        fighter = (file_id - data_base) / 2;
        kind = -1;
    } else {
        return 0;
    }
    *fighter_out = fighter;
    *kind_out = kind;
    return 1;
}


static uint32_t provider_read_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Mirrors Dragon Rage's pak_count()/kind_by_content() checks. This classifies a
   candidate only; native model loading still performs stricter PAK/model validation. */
int PortZwProvider_InspectPakFile(const char *path, uint64_t size_bytes) {
    FILE *fp;
    unsigned char header[8];
    uint32_t count, first_offset;
    int valid;
    if (path == NULL || size_bytes < 16u || size_bytes > 0x1200000u) return -1;
    fp = fopen(path, "rb");
    if (fp == NULL) return -1;
    valid = fread(header, 1u, sizeof(header), fp) == sizeof(header);
    fclose(fp);
    if (!valid) return -1;
    count = provider_read_le32(header);
    first_offset = provider_read_le32(header + 4u);
    if (count < 1u || count >= 4096u ||
        (uint64_t)8u + (uint64_t)count * 4u > size_bytes ||
        first_offset < 4u * (count + 1u) ||
        first_offset > 4u * (count + 2u) + 0x800u ||
        first_offset >= size_bytes) return -1;
    if (count >= 200u && count < 320u) return 0;
    if (count >= 320u && count < 1024u) return 8;
    if (count <= 32u) return 9;
    return -1;
}

static int provider_ends_with(const char *text, const char *suffix) {
    size_t a = strlen(text), b = strlen(suffix);
    return a >= b && strcmp(text + a - b, suffix) == 0;
}

int PortZwProvider_ClassifyResource(const char *filename, int content_kind,
                                    uint32_t occupied_mask, int *kind_out) {
    static const char *const damaged[4][2] = {
        {"1p_dam", "1p_dmg"}, {"2p_dam", "2p_dmg"},
        {"3p_dam", "3p_dmg"}, {"4p_dam", "4p_dmg"}
    };
    static const char *const costumes[4] = {"1p", "2p", "3p", "4p"};
    char lower[256];
    size_t i, n;
    int kind = -1, unk;
    if (filename == NULL || kind_out == NULL) return 0;
    n = strlen(filename);
    if (n == 0u || n >= sizeof(lower)) return 0;
    for (i = 0u; i < n; ++i) {
        unsigned char c = (unsigned char)filename[i];
        lower[i] = (char)(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    lower[n] = '\0';
    unk = provider_ends_with(lower, ".unk");
    if (provider_ends_with(lower, ".cdbt") ||
        (unk && strstr(lower, "_img") != NULL)) {
        kind = 10;
    } else if (!provider_ends_with(lower, ".pak") && !unk) {
        return 0;
    } else {
        int k;
        for (k = 0; k < 4; ++k) {
            if (strstr(lower, damaged[k][0]) != NULL ||
                strstr(lower, damaged[k][1]) != NULL) {
                kind = 4 + k;
                break;
            }
        }
        if (kind < 0 && strstr(lower, "voice") == NULL) {
            if (strstr(lower, "anm") != NULL) kind = 8;
            else if (strstr(lower, "eff") != NULL) kind = 9;
            else {
                for (k = 0; k < 4; ++k) {
                    if (strstr(lower, costumes[k]) != NULL) {
                        kind = k;
                        break;
                    }
                }
            }
        }
    }
    if (content_kind == 0) {
        if (kind < 0 || kind > 7) {
            for (kind = 0; kind < 4; ++kind) {
                if ((occupied_mask & (1u << (unsigned)kind)) == 0u) break;
            }
            if (kind == 4) return 0;
        }
    } else if (content_kind > 0) {
        kind = content_kind;
    } else if (kind >= 0 && kind <= 9 &&
               !provider_ends_with(lower, ".pak") && !unk) {
        kind = -1;
    }
    if (kind < 0 || kind > 12) return 0;
    *kind_out = kind;
    return 1;
}


#define PROVIDER_SCAN_DEPTH_MAX 4u
#define PROVIDER_SCAN_NAME_CAPACITY 256u

typedef struct ProviderScanState {
    const PortZwProviderScanOps *ops;
    PortZwProviderScanResult result;
} ProviderScanState;

static int provider_scan_archive_index(const char *filename) {
    const char *open = strrchr(filename, '(');
    const char *close;
    unsigned long value = 0u;
    const char *p;
    if (open == NULL) return -1;
    close = strchr(open + 1, ')');
    if (close == NULL || close == open + 1) return -1;
    for (p = open + 1; p < close; ++p) {
        if (*p < '0' || *p > '9') return -1;
        {
            unsigned long digit = (unsigned long)(*p - '0');
            if (value > (0x7fffffffUL - digit) / 10u) return -1;
            value = value * 10u + digit;
        }
    }
    if (close[1] != '.' && close[1] != '\0') return -1;
    return (int)value;
}

static int provider_scan_fighter(ProviderScanState *state, int fighter_id) {
    uint32_t i;
    for (i = 0u; i < state->result.fighter_count; ++i)
        if (state->result.fighters[i].fighter_id == fighter_id) return (int)i;
    if (state->result.fighter_count >= PORT_ZW_PROVIDER_SCAN_MAX_FIGHTERS) return -1;
    i = state->result.fighter_count++;
    memset(&state->result.fighters[i], 0, sizeof(state->result.fighters[i]));
    state->result.fighters[i].fighter_id = fighter_id;
    return (int)i;
}

static int provider_scan_directory(ProviderScanState *state,
                                   const char *directory, uint32_t depth) {
    uint32_t index = 0u;
    for (;;) {
        char name[PROVIDER_SCAN_NAME_CAPACITY];
        char path[PORT_ZW_PROVIDER_PATH_CAPACITY];
        int is_directory = 0, is_symlink = 0, listed;
        uint64_t size_bytes = 0u;
        size_t dlen, nlen;
        memset(name, 0, sizeof(name));
        listed = state->ops->list_entry(state->ops->context, directory, index,
                                        name, sizeof(name), &is_directory,
                                        &is_symlink, &size_bytes);
        if (listed == 0) return 1;
        if (listed != 1 || (is_directory != 0 && is_directory != 1) ||
            (is_symlink != 0 && is_symlink != 1) ||
            memchr(name, '\0', sizeof(name)) == NULL || name[0] == '\0' ||
            strchr(name, '/') != NULL || strchr(name, '\\') != NULL ||
            strcmp(name, ".") == 0 || strcmp(name, "..") == 0) return 0;
        if (++state->result.entries_seen > PORT_ZW_PROVIDER_SCAN_BUDGET) return 0;
        ++index;
        if (is_symlink || name[0] == '.') continue;
        dlen = strlen(directory);
        nlen = strlen(name);
        if (dlen + (dlen != 0u ? 1u : 0u) + nlen >= sizeof(path)) return 0;
        if (dlen != 0u) {
            memcpy(path, directory, dlen);
            path[dlen] = '/';
            memcpy(path + dlen + 1u, name, nlen + 1u);
        } else {
            memcpy(path, name, nlen + 1u);
        }
        if (is_directory) {
            if (depth < PROVIDER_SCAN_DEPTH_MAX &&
                !provider_scan_directory(state, path, depth + 1u)) return 0;
            continue;
        }
        if (size_bytes < 16u || size_bytes > 0x900000u) continue;
        {
            int archive_index = provider_scan_archive_index(name);
            int content_kind = state->ops->inspect_content(
                state->ops->context, path, name, size_bytes);
            int fighter_id = -1, resolved, kind = -1, fighter_slot;
            if (content_kind != -1 && content_kind != 0 && content_kind != 8 &&
                content_kind != 9 && content_kind != 10) return 0;
            if (archive_index >= 0) {
                int mapped_fighter;
                uint32_t mapped_kind;
                if (!PortZwProvider_MapArchiveIndexWithLayout(
                        (uint32_t)archive_index, state->ops->model_file,
                        state->ops->face_file, state->ops->data_file,
                        state->ops->fighter_count, &mapped_fighter, &mapped_kind))
                    continue;
                if (mapped_kind >= 10u) continue; /* face/gauge and character tables are inference-only */
                if ((mapped_kind < 8u && content_kind != 0) ||
                    (mapped_kind == 8u && content_kind != 8) ||
                    (mapped_kind == 9u && content_kind != 9) ||
                    (mapped_kind == 10u && content_kind != 10)) continue;
                kind = (int)mapped_kind;
                fighter_id = mapped_fighter;
            } else {
                if (!PortZwProvider_ClassifyResource(name, content_kind, 0u, &kind))
                    continue;
                /* A portrait extension is only a hint; require the image validator to confirm it. */
                if (kind == 10 && content_kind != 10) continue;
                resolved = state->ops->resolve_fighter(
                    state->ops->context, name, archive_index, &fighter_id);
                if (resolved == 0) continue;
                if (resolved != 1 || fighter_id < 0 ||
                    (uint32_t)fighter_id >= state->ops->fighter_count) return 0;
            }
            if (kind < 0 || kind >= (int)PORT_ZW_PROVIDER_SCAN_KIND_COUNT) continue;
            fighter_slot = provider_scan_fighter(state, fighter_id);
            if (fighter_slot < 0) return 0;
            if (state->result.fighters[fighter_slot].files[kind][0] == '\0') {
                memcpy(state->result.fighters[fighter_slot].files[kind],
                       path, strlen(path) + 1u);
                state->result.fighters[fighter_slot].sizes[kind] = size_bytes;
            }
        }
    }
}

int PortZwProvider_ScanMod(const PortZwProviderScanOps *ops,
                           PortZwProviderScanResult *out) {
    ProviderScanState state;
    if (ops == NULL || out == NULL || ops->list_entry == NULL ||
        ops->inspect_content == NULL || ops->resolve_fighter == NULL ||
        ops->fighter_count == 0u || ops->model_file == 0u ||
        ops->face_file == 0u || ops->data_file == 0u) return 0;
    memset(&state, 0, sizeof(state));
    state.ops = ops;
    if (!provider_scan_directory(&state, "", 0u)) return 0;
    *out = state.result;
    return 1;
}


static int provider_fs_list_folder(void *context, uint32_t wanted,
                                     char *folder, size_t capacity) {
    PortZwProviderFilesystem *fs = (PortZwProviderFilesystem *)context;
    struct dirent **entries = NULL;
    struct stat st;
    int count, i, found = 0, result = -1;
    if (fs == NULL || folder == NULL || capacity == 0u) return -1;
    count = scandir(fs->root, &entries, NULL, alphasort);
    if (count < 0) return -1;
    for (i = 0; i < count; ++i) {
        char full[PORT_ZW_PROVIDER_PATH_CAPACITY];
        const char *name = entries[i]->d_name;
        size_t n;
        if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0 || name[0] == '.' ||
            strcasecmp(name, "characters") == 0 ||
            strcasecmp(name, "warrior-recipes") == 0) continue;
        n = strlen(name);
        if (n == 0u || n >= PORT_ZW_PROVIDER_FOLDER_CAPACITY) continue;
        {
            int path_len = snprintf(full, sizeof(full), "%s/%s", fs->root, name);
            if (path_len < 0 || (size_t)path_len >= sizeof(full)) goto done;
        }
        if (lstat(full, &st) != 0) goto done;
        if (S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode)) continue;
        if (found++ != (int)wanted) continue;
        if (n >= capacity) goto done;
        memcpy(folder, name, n + 1u);
        result = 1;
        goto done;
    }
    result = 0;
done:
    for (i = 0; i < count; ++i) free(entries[i]);
    free(entries);
    return result;
}

static int provider_fs_read_metadata(void *context, const char *folder,
                                     void *buffer, size_t capacity, size_t *size) {
    PortZwProviderFilesystem *fs = (PortZwProviderFilesystem *)context;
    char directory[PORT_ZW_PROVIDER_PATH_CAPACITY];
    char path[PORT_ZW_PROVIDER_PATH_CAPACITY];
    struct stat st;
    FILE *fp;
    size_t got;
    if (fs == NULL || !provider_valid_folder(folder) || buffer == NULL ||
        size == NULL || capacity == 0u ||
        !provider_fs_join(fs, folder, directory, sizeof(directory))) return -1;
    if (lstat(directory, &st) != 0 || S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode))
        return -1;
    {
        int path_len = snprintf(path, sizeof(path), "%s/mod.txt", directory);
        if (path_len < 0 || (size_t)path_len >= sizeof(path)) return -1;
    }
    if (lstat(path, &st) != 0) return errno == ENOENT ? 0 : -1;
    if (S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        (uint64_t)st.st_size > capacity || (uint64_t)st.st_size > PORT_ZW_PROVIDER_METADATA_CAPACITY)
        return -1;
    fp = fopen(path, "rb");
    if (fp == NULL) return -1;
    got = fread(buffer, 1u, (size_t)st.st_size, fp);
    {
        int failed = ferror(fp);
        if (fclose(fp) != 0) failed = 1;
        if (failed || got != (size_t)st.st_size) return -1;
    }
    *size = got;
    return 1;
}

int PortZwProvider_InitFilesystemFolderOps(PortZwProviderFilesystem *filesystem,
                                           const char *mods_root,
                                           PortZwProviderFolderOps *out_ops) {
    struct stat st;
    char normalized[PORT_ZW_PROVIDER_PATH_CAPACITY];
    size_t n;
    if (filesystem == NULL || mods_root == NULL || mods_root[0] == '\0' ||
        out_ops == NULL) return 0;
    n = strlen(mods_root);
    while (n > 1u && mods_root[n - 1u] == '/') --n;
    if (n >= sizeof(normalized)) return 0;
    memcpy(normalized, mods_root, n);
    normalized[n] = '\0';
    /* lstat the slash-trimmed path: a trailing slash would make POSIX follow a
       symlink to a directory and defeat the root-link check. */
    if (lstat(normalized, &st) != 0 || S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode))
        return 0;
    memcpy(filesystem->root, normalized, n + 1u);
    memset(out_ops, 0, sizeof(*out_ops));
    out_ops->context = filesystem;
    out_ops->list_folder = provider_fs_list_folder;
    out_ops->read_metadata = provider_fs_read_metadata;
    return 1;
}

int PortZwProvider_InitFilesystemFolderOpsFromEnv(PortZwProviderFilesystem *filesystem,
                                                  PortZwProviderFolderOps *out_ops) {
    const char *root = getenv("BT3_MODS");
    return root != NULL && root[0] != '\0' ?
        PortZwProvider_InitFilesystemFolderOps(filesystem, root, out_ops) : 0;
}

int PortZwProvider_InitSharedRegistry(PortZwProviderFilesystem *filesystem,
                                      PortZwProviderRegistry *out_registry) {
    PortZwProviderFolderOps ops;
    if (filesystem == NULL || out_registry == NULL ||
        !PortZwProvider_InitFilesystemFolderOpsFromEnv(filesystem, &ops)) return 0;
    return PortZwProvider_BuildRegistry(&ops, out_registry);
}

static int provider_fs_join(const PortZwProviderFilesystem *fs,
                            const char *relative, char *out, size_t capacity) {
    int n;
    if (fs == NULL || relative == NULL || out == NULL || capacity == 0u) return 0;
    if (relative[0] == '\0')
        n = snprintf(out, capacity, "%s", fs->root);
    else
        n = snprintf(out, capacity, "%s/%s", fs->root, relative);
    return n >= 0 && (size_t)n < capacity;
}

static int provider_fs_list_entry(void *context, const char *relative_directory,
                                  uint32_t wanted, char *name, size_t name_capacity,
                                  int *is_directory, int *is_symlink,
                                  uint64_t *size_bytes) {
    PortZwProviderFilesystem *fs = (PortZwProviderFilesystem *)context;
    struct dirent **entries = NULL;
    struct stat st;
    char directory[PORT_ZW_PROVIDER_PATH_CAPACITY];
    int count, i, found = 0, result = -1;
    if (name == NULL || name_capacity == 0u || is_directory == NULL ||
        is_symlink == NULL || size_bytes == NULL ||
        !provider_fs_join(fs, relative_directory, directory, sizeof(directory))) return -1;
    count = scandir(directory, &entries, NULL, alphasort);
    if (count < 0) return -1;
    for (i = 0; i < count; ++i) {
        const char *entry_name = entries[i]->d_name;
        char full_path[PORT_ZW_PROVIDER_PATH_CAPACITY];
        size_t len;
        if (strcmp(entry_name, ".") == 0 || strcmp(entry_name, "..") == 0) continue;
        if (found++ != (int)wanted) continue;
        len = strlen(entry_name);
        if (len == 0u || len >= name_capacity ||
            !provider_fs_join(fs, relative_directory, full_path, sizeof(full_path))) goto done;
        {
            size_t used = strlen(full_path);
            if (used + len + 2u > sizeof(full_path)) goto done;
            full_path[used++] = '/';
            memcpy(full_path + used, entry_name, len + 1u);
        }
        if (lstat(full_path, &st) != 0) goto done;
        memcpy(name, entry_name, len + 1u);
        *is_symlink = S_ISLNK(st.st_mode) ? 1 : 0;
        *is_directory = S_ISDIR(st.st_mode) && !*is_symlink ? 1 : 0;
        *size_bytes = S_ISREG(st.st_mode) && !*is_symlink && st.st_size >= 0
            ? (uint64_t)st.st_size : 0u;
        /* Non-regular special files are marked as links so the portable scanner skips them. */
        if (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)) *is_symlink = 1;
        result = 1;
        goto done;
    }
    result = 0;
done:
    for (i = 0; i < count; ++i) free(entries[i]);
    free(entries);
    return result;
}

static uint32_t provider_fs_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Exact legacy portrait_ok() bounds from Dragon Rage's Mod Manager. */
static int provider_fs_portrait_kind(const char *path, uint64_t size_bytes) {
    FILE *fp;
    unsigned char header[8];
    uint32_t width, payload;
    int valid;
    if (size_bytes < 16u || size_bytes > 0x16800u) return -1;
    fp = fopen(path, "rb");
    if (fp == NULL) return -1;
    valid = fread(header, 1u, sizeof(header), fp) == sizeof(header);
    fclose(fp);
    if (!valid) return -1;
    width = provider_fs_le32(header);
    payload = provider_fs_le32(header + 4u);
    return width >= 0x100u && width <= 0x20800u && payload > 0u &&
           (uint64_t)payload + 8u <= size_bytes ? 10 : -1;
}

static int provider_fs_ignored_resource_name(const char *filename) {
    static const char *const suffixes[] = {
        ".png", ".jpg", ".jpeg", ".bmp", ".gif", ".txt", ".md", ".ini",
        ".zip", ".7z", ".rar", ".exe", ".dll", ".db", ".json", ".xml",
        ".mp4", ".wav", ".mp3", ".ogg", ".adx", ".afs"
    };
    char lower[256];
    size_t i, n;
    if (filename == NULL) return 1;
    n = strlen(filename);
    if (n == 0u || n >= sizeof(lower)) return 1;
    for (i = 0u; i < n; ++i) {
        unsigned char ch = (unsigned char)filename[i];
        lower[i] = (char)(ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch);
    }
    lower[n] = '\0';
    if (strstr(lower, "voice") != NULL ||
        strcmp(lower, "portrait_custom.bin") == 0 ||
        strcmp(lower, "hud_photo.raw") == 0) return 1;
    for (i = 0u; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
        size_t suffix_len = strlen(suffixes[i]);
        if (n >= suffix_len && strcmp(lower + n - suffix_len, suffixes[i]) == 0)
            return 1;
    }
    return 0;
}

static int provider_fs_inspect_content(void *context, const char *relative_path,
                                       const char *filename, uint64_t size_bytes) {
    PortZwProviderFilesystem *fs = (PortZwProviderFilesystem *)context;
    char full_path[PORT_ZW_PROVIDER_PATH_CAPACITY];
    int kind = -1;
    size_t n;
    if (provider_fs_ignored_resource_name(filename) ||
        !provider_fs_join(fs, relative_path, full_path, sizeof(full_path))) return -1;
    n = strlen(filename);
    if (n >= 4u &&
        (strcasecmp(filename + n - 4u, ".pak") == 0 ||
         strcasecmp(filename + n - 4u, ".unk") == 0))
        kind = PortZwProvider_InspectPakFile(full_path, size_bytes);
    if (kind >= 0) return kind;
    /* Original kind_by_content() falls through to portrait_ok() for any
       otherwise-unrecognized file, regardless of its suffix. */
    return provider_fs_portrait_kind(full_path, size_bytes);
}

static int provider_fs_resolve_fighter(void *context, const char *filename,
                                         int archive_index, int *fighter_id) {
    PortZwProviderFilesystem *fs = (PortZwProviderFilesystem *)context;
    if (fs == NULL || fs->resolve_fighter == NULL) return -1;
    return fs->resolve_fighter(fs->fighter_context, filename, archive_index, fighter_id);
}

int PortZwProvider_InitFilesystemScan(PortZwProviderFilesystem *filesystem,
                                      const char *root, uint32_t model_file,
                                      uint32_t face_file, uint32_t data_file,
                                      uint32_t fighter_count,
                                      int (*resolve_fighter)(void *context, const char *filename,
                                                             int archive_index, int *fighter_id),
                                      void *fighter_context,
                                      PortZwProviderScanOps *out_ops) {
    size_t n;
    char normalized[PORT_ZW_PROVIDER_PATH_CAPACITY];
    struct stat root_stat;
    if (filesystem == NULL || root == NULL || root[0] == '\0' ||
        out_ops == NULL || model_file == 0u || face_file == 0u ||
        data_file == 0u || fighter_count == 0u ||
        fighter_count > 0xffffffffu / 10u) return 0;
    n = strlen(root);
    while (n > 1u && root[n - 1u] == '/') --n;
    if (n >= sizeof(normalized)) return 0;
    memcpy(normalized, root, n);
    normalized[n] = '\0';
    if (lstat(normalized, &root_stat) != 0 ||
        !S_ISDIR(root_stat.st_mode) || S_ISLNK(root_stat.st_mode)) return 0;
    memcpy(filesystem->root, normalized, n + 1u);
    filesystem->model_file = model_file;
    filesystem->face_file = face_file;
    filesystem->data_file = data_file;
    filesystem->fighter_count = fighter_count;
    filesystem->resolve_fighter = resolve_fighter != NULL ? resolve_fighter :
        PortZwProvider_ResolveRosterFilename;
    filesystem->fighter_context = fighter_context;
    memset(out_ops, 0, sizeof(*out_ops));
    out_ops->context = filesystem;
    out_ops->list_entry = provider_fs_list_entry;
    out_ops->inspect_content = provider_fs_inspect_content;
    out_ops->resolve_fighter = provider_fs_resolve_fighter;
    out_ops->model_file = model_file;
    out_ops->face_file = face_file;
    out_ops->data_file = data_file;
    out_ops->fighter_count = fighter_count;
    return 1;
}


static int provider_fs_ensure_mod_scan(PortZwProviderFilesystemModContext *context,
                                         const char *folder) {
    PortZwProviderScanOps scan_ops;
    PortZwProviderScanResult result;
    size_t n;
    if (context == NULL || !context->registry_ready ||
        !provider_valid_folder(folder)) return 0;
    if (context->scan_ready && strcmp(context->cached_folder, folder) == 0)
        return context->scan.fighter_count == 1u;
    if (PortZwProvider_FindMod(&context->registry, folder) == NULL) return 0;
    memset(&result, 0, sizeof(result));
    if (!PortZwProvider_InitFilesystemModScan(&context->filesystem,
            context->mods_root, folder, &scan_ops) ||
        !PortZwProvider_ScanMod(&scan_ops, &result)) {
        context->scan_ready = 0;
        context->cached_folder[0] = '\0';
        memset(&context->scan, 0, sizeof(context->scan));
        return 0;
    }
    n = strlen(folder);
    if (n >= sizeof(context->cached_folder)) return 0;
    context->scan = result;
    memcpy(context->cached_folder, folder, n + 1u);
    context->scan_ready = 1;
    /* Dragon Rage marks multi-fighter folders as a batch problem; never silently
       combine unrelated fighter resources into one donor. */
    return result.fighter_count == 1u;
}

int PortZwProvider_FilesystemInspectMod(void *context, const char *folder,
                                        const char *currently_building_folder,
                                        PortZwProviderModInfo *out) {
    PortZwProviderFilesystemModContext *filesystem =
        (PortZwProviderFilesystemModContext *)context;
    const PortZwProviderModInfo *metadata;
    if (filesystem == NULL || out == NULL || !provider_valid_folder(folder) ||
        (currently_building_folder != NULL &&
         strcmp(folder, currently_building_folder) == 0)) return 0;
    metadata = PortZwProvider_FindMod(&filesystem->registry, folder);
    if (metadata == NULL ||
        !provider_fs_ensure_mod_scan(filesystem, folder)) return 0;
    *out = *metadata;
    out->chara = filesystem->scan.fighters[0].fighter_id;
    return 1;
}

int PortZwProvider_FilesystemModFile(void *context, const char *folder,
                                     uint32_t kind, char *path,
                                     size_t path_capacity) {
    PortZwProviderFilesystemModContext *filesystem =
        (PortZwProviderFilesystemModContext *)context;
    const char *relative;
    char full_path[PORT_ZW_PROVIDER_PATH_CAPACITY];
    struct stat st;
    int n;
    if (filesystem == NULL || path == NULL || path_capacity == 0u ||
        path_capacity > 0x7fffffffu || kind >= PORT_ZW_PROVIDER_SCAN_KIND_COUNT ||
        !provider_fs_ensure_mod_scan(filesystem, folder)) return 0;
    relative = filesystem->scan.fighters[0].files[kind];
    if (relative[0] == '\0') return 0;
    n = snprintf(full_path, sizeof(full_path), "%s/%s/%s",
                 filesystem->mods_root, folder, relative);
    if (n < 0 || (size_t)n >= sizeof(full_path) ||
        lstat(full_path, &st) != 0 || S_ISLNK(st.st_mode) ||
        !S_ISREG(st.st_mode) || st.st_size < 0 ||
        (uint64_t)st.st_size != filesystem->scan.fighters[0].sizes[kind]) return 0;
    if ((size_t)n >= path_capacity) return 0;
    memcpy(path, full_path, (size_t)n + 1u);
    return 1;
}

int PortZwProvider_FilesystemStockFile(void *context, int fighter_id,
                                       uint32_t kind, char *path,
                                       size_t path_capacity) {
    PortZwProviderFilesystemModContext *filesystem =
        (PortZwProviderFilesystemModContext *)context;
    if (filesystem == NULL) return 0;
    return PortZwProvider_StockFileFromArchive(&filesystem->stock_archive,
        fighter_id, kind, path, path_capacity);
}

int PortZwProvider_InitFilesystemProvider(
    PortZwProviderFilesystemModContext *context, const char *mods_root,
    PortZwProvider *out_provider) {
    PortZwProviderFolderOps folder_ops;
    size_t n;
    if (context == NULL || mods_root == NULL || out_provider == NULL) return 0;
    memset(context, 0, sizeof(*context));
    if (!PortZwProvider_InitFilesystemFolderOps(&context->filesystem,
            mods_root, &folder_ops) ||
        !PortZwProvider_BuildRegistry(&folder_ops, &context->registry)) return 0;
    n = strlen(mods_root);
    if (n >= sizeof(context->mods_root)) return 0;
    memcpy(context->mods_root, mods_root, n + 1u);
    context->stock_archive.model_file = PORT_ZW_PROVIDER_MODEL_FILE;
    context->stock_archive.face_file = PORT_ZW_PROVIDER_FACE_FILE;
    context->stock_archive.data_file = PORT_ZW_PROVIDER_DATA_FILE;
    context->stock_archive.fighter_count = PORT_ZW_PROVIDER_ROSTER_COUNT;
    context->registry_ready = 1;
    memset(out_provider, 0, sizeof(*out_provider));
    out_provider->context = context;
    out_provider->resolve_roster = PortZwProvider_ResolveRosterName;
    out_provider->inspect_mod = PortZwProvider_FilesystemInspectMod;
    out_provider->mod_file = PortZwProvider_FilesystemModFile;
    out_provider->stock_file = PortZwProvider_FilesystemStockFile;
    return 1;
}

int PortZwProvider_InitFilesystemProviderFromEnv(
    PortZwProviderFilesystemModContext *context,
    PortZwProvider *out_provider) {
    const char *root = getenv("BT3_MODS");
    return root != NULL && root[0] != '\0' ?
        PortZwProvider_InitFilesystemProvider(context, root,
            out_provider) : 0;
}

int PortZwProvider_InitFilesystemModScan(PortZwProviderFilesystem *filesystem,
                                         const char *mods_root, const char *folder,
                                         PortZwProviderScanOps *out_ops) {
    char root[PORT_ZW_PROVIDER_PATH_CAPACITY];
    char normalized_mods_root[PORT_ZW_PROVIDER_PATH_CAPACITY];
    struct stat root_stat;
    size_t root_length;
    int n;
    if (mods_root == NULL || mods_root[0] == '\0' ||
        !provider_valid_folder(folder)) return 0;
    root_length = strlen(mods_root);
    while (root_length > 1u && mods_root[root_length - 1u] == '/') --root_length;
    if (root_length >= sizeof(normalized_mods_root)) return 0;
    memcpy(normalized_mods_root, mods_root, root_length);
    normalized_mods_root[root_length] = '\0';
    if (lstat(normalized_mods_root, &root_stat) != 0 ||
        S_ISLNK(root_stat.st_mode) || !S_ISDIR(root_stat.st_mode)) return 0;
    n = snprintf(root, sizeof(root), "%s/%s", normalized_mods_root, folder);
    if (n < 0 || (size_t)n >= sizeof(root)) return 0;
    return PortZwProvider_InitFilesystemScan(
        filesystem, root, PORT_ZW_PROVIDER_MODEL_FILE,
        PORT_ZW_PROVIDER_FACE_FILE, PORT_ZW_PROVIDER_DATA_FILE,
        PORT_ZW_PROVIDER_ROSTER_COUNT, NULL, NULL, out_ops);
}

static int provider_valid_folder(const char *folder) {
    const unsigned char *p = (const unsigned char *)folder;
    if (folder == NULL || folder[0] == '\0' ||
        strcmp(folder, ".") == 0 || strcmp(folder, "..") == 0) return 0;
    while (*p != '\0') {
        if (*p == '/' || *p == '\\' || *p == ':' || *p < 0x20u || *p == 0x7fu) return 0;
        ++p;
    }
    return 1;
}

static int provider_copy_path(char *out, size_t capacity, const char *path) {
    size_t n;
    if (out == NULL || capacity == 0u || path == NULL || path[0] == '\0') return 0;
    n = strlen(path);
    if (n >= capacity) return 0;
    memcpy(out, path, n + 1u);
    return 1;
}

extern int Port_FilePath(int partition_id, int file_id, const char *filename,
                          char *out, int out_capacity);

int PortZwProvider_StockFileFromArchive(void *context, int fighter_id,
                                        uint32_t kind, char *path,
                                        size_t path_capacity) {
    const PortZwProviderStockArchive *archive =
        (const PortZwProviderStockArchive *)context;
    char resolved[PORT_ZW_PROVIDER_PATH_CAPACITY];
    uint64_t file_id;
    int ptid, flid, status, n;
    size_t length;
    if (archive == NULL || path == NULL || path_capacity == 0u ||
        path_capacity > 0x7fffffffu || fighter_id < 0 ||
        (uint32_t)fighter_id >= archive->fighter_count) return 0;
    if (kind <= 9u) {
        if (archive->model_file == 0u) return 0;
        file_id = (uint64_t)archive->model_file +
            (uint64_t)(uint32_t)fighter_id * 10u + kind;
    } else if (kind == 10u) {
        if (archive->face_file == 0u) return 0;
        file_id = (uint64_t)archive->face_file + (uint32_t)fighter_id;
    } else if (kind == 11u || kind == 12u) {
        if (archive->data_file == 0u) return 0;
        file_id = (uint64_t)archive->data_file +
            (uint64_t)(uint32_t)fighter_id * 2u + (kind - 11u);
    } else {
        return 0;
    }
    if (file_id == 0u || file_id > 0x7fffffffULL) return 0;
    if (file_id < FILE_PT2_FIRST_ID) {
        ptid = 1;
        flid = (int)file_id - FILE_PT1_FIRST_ID;
    } else {
        ptid = 2;
        flid = (int)(file_id - FILE_PT2_FIRST_ID);
    }
    resolved[0] = '\0';
    status = Port_FilePath(ptid, flid, NULL, resolved, (int)sizeof(resolved));
    if (status != 1 || resolved[0] == '\0') {
        n = snprintf(resolved, sizeof(resolved), "@afs:%u", (unsigned int)file_id);
        if (n < 0 || (size_t)n >= sizeof(resolved)) return 0;
    }
    length = strlen(resolved);
    if (length >= path_capacity) return 0;
    memcpy(path, resolved, length + 1u);
    return 1;
}

static uint32_t provider_costume_kind(uint32_t kind, uint32_t costume) {
    if (costume == 0u || kind >= 8u) return kind;
    return (costume - 1u) + (kind >= 4u ? 4u : 0u);
}

static int provider_find_mod_override(const PortZwProvider *provider,
                                        const char *folder, uint32_t kind,
                                        char *path, size_t capacity) {
    uint32_t candidates[3];
    uint32_t count = 1u, i;
    candidates[0] = kind;
    if (kind >= 4u && kind < 8u) {
        candidates[count++] = kind - 4u;
        if (kind != 4u) candidates[count++] = 0u;
    } else if (kind >= 1u && kind < 4u) {
        candidates[count++] = 0u;
    }
    for (i = 0u; i < count; ++i) {
        int status;
        path[0] = '\0';
        status = provider->mod_file(provider->context, folder, candidates[i],
                                    path, capacity);
        if (status == 1) return path[0] != '\0' ? 1 : -1;
        if (status != 0) return -1;
    }
    return 0;
}

int PortZwProvider_ResolveResource(const PortZwProvider *provider,
                                   const PortZwRecipeDonorIdentity *donor,
                                   const char *currently_building_folder,
                                   uint32_t kind, char *out_path,
                                   size_t out_path_capacity) {
    char path[PORT_ZW_PROVIDER_PATH_CAPACITY];
    uint32_t resolved_kind;
    int fighter_id;
    if (provider == NULL || donor == NULL || out_path == NULL ||
        out_path_capacity == 0u || kind > 12u || donor->costume > 4u ||
        donor->name[0] == '\0') return 0;
    resolved_kind = provider_costume_kind(kind, donor->costume);
    path[0] = '\0';

    if (donor->kind == PORT_ZW_RECIPE_DONOR_ROSTER) {
        if (provider->resolve_roster == NULL || provider->stock_file == NULL ||
            !provider->resolve_roster(provider->context, donor->name, &fighter_id) ||
            fighter_id < 0 ||
            !provider->stock_file(provider->context, fighter_id, resolved_kind,
                                  path, sizeof(path)) ||
            !provider_copy_path(out_path, out_path_capacity, path)) return 0;
        return 1;
    }

    if (donor->kind == PORT_ZW_RECIPE_DONOR_MOD_FOLDER) {
        PortZwProviderModInfo info;
        int template_fighter, status;
        if (provider->inspect_mod == NULL || provider->mod_file == NULL ||
            provider->stock_file == NULL || !provider_valid_folder(donor->name) ||
            (currently_building_folder != NULL &&
             strcmp(donor->name, currently_building_folder) == 0)) return 0;
        memset(&info, 0, sizeof(info));
        info.target = -1;
        info.template_fighter = -1;
        info.chara = -1;
        if (!provider->inspect_mod(provider->context, donor->name,
                                   currently_building_folder, &info) ||
            strcmp(info.folder, donor->name) != 0) return 0;
        template_fighter = info.is_new
            ? (info.template_fighter >= 0 ? info.template_fighter : info.chara)
            : (info.target >= 0 ? info.target : info.chara);
        if (template_fighter < 0) return 0;

        status = provider_find_mod_override(provider, donor->name,
                                            resolved_kind, path, sizeof(path));
        if (status < 0) return 0; /* malformed/unreadable override is not "missing" */
        if (status == 0) {
            path[0] = '\0';
            if (!provider->stock_file(provider->context, template_fighter,
                                      resolved_kind, path, sizeof(path))) return 0;
        }
        if (!provider_copy_path(out_path, out_path_capacity, path)) return 0;
        return 1;
    }
    return 0;
}


int PortZwProvider_MapArchiveIndexWithLayout(uint32_t archive_index, uint32_t model_file,
                                   uint32_t face_file, uint32_t data_file,
                                   uint32_t fighter_count, int *fighter_id,
                                   uint32_t *kind) {
    uint32_t file_id, offset, fighter, resource_kind;
    if (fighter_id == NULL || kind == NULL || fighter_count == 0u ||
        fighter_count > 0xffffffffu / 10u ||
        fighter_count > 0xffffffffu / 2u ||
        archive_index == 0xffffffffu) return 0;
    file_id = archive_index + 1u;
    if (file_id <= archive_index) return 0;
    if (file_id >= model_file &&
        file_id - model_file < fighter_count * 10u) {
        offset = file_id - model_file;
        fighter = offset / 10u;
        resource_kind = offset % 10u;
    } else if (file_id >= face_file &&
               file_id - face_file < fighter_count) {
        fighter = file_id - face_file;
        resource_kind = 10u;
    } else if (file_id >= data_file &&
               file_id - data_file < fighter_count * 2u) {
        offset = file_id - data_file;
        fighter = offset / 2u;
        resource_kind = 11u + (offset % 2u);
    } else {
        return 0;
    }
    if (fighter > 0x7fffffffU) return 0;
    *fighter_id = (int)fighter;
    *kind = resource_kind;
    return 1;
}
