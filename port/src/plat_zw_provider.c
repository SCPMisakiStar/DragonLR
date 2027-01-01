#include <string.h>
#include "plat_zw_provider.h"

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

        status = provider->mod_file(provider->context, donor->name,
                                    resolved_kind, path, sizeof(path));
        if (status != 0 && status != 1) return 0; /* malformed/unreadable override is not "missing" */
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
