#ifndef PORT_PLAT_ZW_RUNTIME_H
#define PORT_PLAT_ZW_RUNTIME_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include "plat_zw_compose.h"
#include "plat_zw_recipe.h"
#include "plat_zw_provider.h"

/* The caller supplies exact PAK bytes for a typed donor identity. The returned
   bytes must remain valid until PortZwRuntime_BuildRecipeModel returns.
   Return exactly 1 on success; 0 for missing resources; other values are errors. */
typedef int (*PortZwRuntimeLoadModel)(void *context,
                                      const PortZwRecipeDonorIdentity *identity,
                                      const void **pak_bytes, size_t *pak_size);

/* Builds a fully validated native model PAK from a Z Warriors recipe. It composes
   the body, twelve part donors, twelve overlays, and four extra layers through the
   existing native mesh/texture/chain pipeline. Outputs and remap are committed only
   after the completed PAK passes native validation. The caller owns out_pak_bytes
   and must free it with free(). */
int PortZwRuntime_BuildRecipeModel(
    const PortZwRecipe *recipe, PortZwRuntimeLoadModel load_model, void *context,
    PortZwTextureRemap *texture_remap,
    void **out_pak_bytes, size_t *out_pak_size);

/* Convenience layers that resolve stock resources through the game's ADXF
   archive and mod resources below BT3_MODS, then release all source buffers
   after composition. stock files are read by the game File_LoadSync path; loose overrides are preferred. */
int PortZwRuntime_BuildRecipeModelFromProvider(
    const PortZwRecipe *recipe, const PortZwProvider *provider,
    const char *currently_building_folder, PortZwTextureRemap *texture_remap,
    void **out_pak_bytes, size_t *out_pak_size);
int PortZwRuntime_BuildRecipeModelFromAndroid(
    const PortZwRecipe *recipe, const char *currently_building_folder,
    PortZwTextureRemap *texture_remap,
    void **out_pak_bytes, size_t *out_pak_size);

/* Offline-validated companion set. Every pointer is malloc-owned by the caller.
   The model is composed from body/part donors; the other fields preserve the
   selected moves/effects/stance/voice source files for the later native slot adapter. */
typedef struct PortZwRuntimeResourceSet {
    int base_character_id;
    int moves_character_id;
    void *portrait_cdbt;
    size_t portrait_size;
    void *model_pak;
    size_t model_size;
    void *moves_animation_pak;
    size_t moves_animation_size;
    void *effects_pak;
    size_t effects_size;
    void *stance_animation_pak;
    size_t stance_animation_size;
    void *voice_model_pak;
    size_t voice_model_size;
    void *style_model_pak;
    size_t style_model_size;
    void *side_data[2];
    size_t side_data_sizes[2];
} PortZwRuntimeResourceSet;

void PortZwRuntime_FreeResourceSet(PortZwRuntimeResourceSet *resources);
int PortZwRuntime_BuildResourceSetFromProvider(
    const PortZwRecipe *recipe, const PortZwProvider *provider,
    const char *currently_building_folder, PortZwTextureRemap *texture_remap,
    PortZwRuntimeResourceSet *out_resources);
int PortZwRuntime_BuildResourceSetFromAndroid(
    const PortZwRecipe *recipe, const char *currently_building_folder,
    PortZwTextureRemap *texture_remap,
    PortZwRuntimeResourceSet *out_resources);

/* Atomically installs a validated custom-character package under BT3_CHARACTERS
   (or BT3_MODS/characters), refreshes the character registry, and returns its
   runtime ID. Voice and per-side data intentionally fall back to base_character_id. */
int PortZwRuntime_InstallRecipePackageFromAndroid(
    const PortZwRecipe *recipe, const char *package_id, const char *display_name,
    const char *currently_building_folder, uint32_t *out_runtime_id);

int PortZwRuntime_InstallRecipePackageFromAndroidEx(
    const PortZwRecipe *recipe, const char *package_id, const char *display_name,
    const char *currently_building_folder, uint32_t *out_runtime_id,
    int *out_moves_character_id);

#ifdef __cplusplus
}
#endif

#endif
