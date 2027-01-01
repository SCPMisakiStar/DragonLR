#ifndef PORT_PLAT_ZW_PROVIDER_H
#define PORT_PLAT_ZW_PROVIDER_H

#include <stddef.h>
#include <stdint.h>
#include "plat_zw_recipe.h"

#define PORT_ZW_PROVIDER_FOLDER_CAPACITY 64u
#define PORT_ZW_PROVIDER_PATH_CAPACITY 512u

typedef struct PortZwProviderModInfo {
    char folder[PORT_ZW_PROVIDER_FOLDER_CAPACITY];
    int is_new;
    int target;
    int template_fighter;
    int chara;
} PortZwProviderModInfo;

/* Parse the compatibility-relevant subset of a Dragon Rage mod.txt file.
   folder is the exact Mod Manager directory name; absent fields retain -1 defaults. */
int PortZwProvider_ParseModMetadata(const char *folder, const void *text, size_t size,
                                    PortZwProviderModInfo *out);

/* mod_file checks only the exact requested kind: 1 for a valid override, 0 when
   absent, and -1 when present but unreadable/invalid. The provider applies the
   original kind-4..7 and kind-1..3 fallback order around this exact lookup. */
typedef struct PortZwProvider {
    void *context;
    int (*resolve_roster)(void *context, const char *fighter_name, int *fighter_id);
    int (*inspect_mod)(void *context, const char *folder,
                       const char *currently_building_folder, PortZwProviderModInfo *out);
    int (*mod_file)(void *context, const char *folder, uint32_t kind,
                    char *path, size_t path_capacity);
    int (*stock_file)(void *context, int fighter_id, uint32_t kind,
                      char *path, size_t path_capacity);
} PortZwProvider;

/* Resolve one original Dragon Rage resource kind:
   0..9 model PAK (four costumes + four damaged + animation/effects),
   10 face, 11..12 gauge face. The output path is committed only on success. */
int PortZwProvider_ResolveResource(const PortZwProvider *provider,
                                   const PortZwRecipeDonorIdentity *donor,
                                   const char *currently_building_folder,
                                   uint32_t kind, char *out_path,
                                   size_t out_path_capacity);

#endif
