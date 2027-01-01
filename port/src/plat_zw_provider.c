#include <string.h>
#include <stdlib.h>
#include "plat_zw_provider.h"

static int provider_valid_folder(const char *folder);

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
