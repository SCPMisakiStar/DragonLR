#include <string.h>
#include <stdlib.h>
#include "plat_zw_provider.h"

static int provider_valid_folder(const char *folder);

static int provider_parse_integer(const char *value, int *out) {
    char *end;
    long parsed;
    if (value == NULL || value[0] == '\\0') return 0;
    parsed = strtol(value, &end, 10);
    if (end == value || *end != '\\0' || parsed < -1L || parsed > 2147483647L) return 0;
    *out = (int)parsed;
    return 1;
}

int PortZwProvider_ParseModMetadata(const char *folder, const void *text, size_t size,
                                    PortZwProviderModInfo *out) {
    const char *bytes = (const char *)text;
    PortZwProviderModInfo parsed;
    size_t pos = 0u;
    if (!provider_valid_folder(folder) || text == NULL || out == NULL ||
        size > 65536u || (size != 0u && memchr(text, '\\0', size) != NULL)) return 0;
    memset(&parsed, 0, sizeof(parsed));
    parsed.target = -1;
    parsed.template_fighter = -1;
    parsed.chara = -1;
    if (strlen(folder) >= sizeof(parsed.folder)) return 0;
    strcpy(parsed.folder, folder);
    while (pos < size) {
        char line[256];
        size_t len = 0u, start, eq;
        while (pos < size && bytes[pos] != '\\n' && bytes[pos] != '\\r') {
            if (len + 1u >= sizeof(line)) return 0;
            line[len++] = bytes[pos++];
        }
        while (pos < size && (bytes[pos] == '\\n' || bytes[pos] == '\\r')) ++pos;
        line[len] = '\\0';
        start = 0u;
        while (start < len && (line[start] == ' ' || line[start] == '\\t')) ++start;
        if (start == len || line[start] == '#') continue;
        eq = start;
        while (eq < len && line[eq] != '=') ++eq;
        if (eq == len) continue;
        line[eq] = '\\0';
        {
            size_t key_end = eq, value_start = eq + 1u, value_end = len;
            int number;
            while (key_end > start && (line[key_end - 1u] == ' ' || line[key_end - 1u] == '\\t')) line[--key_end] = '\\0';
            while (value_start < value_end && (line[value_start] == ' ' || line[value_start] == '\\t')) ++value_start;
            while (value_end > value_start && (line[value_end - 1u] == ' ' || line[value_end - 1u] == '\\t')) line[--value_end] = '\\0';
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
