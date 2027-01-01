#ifndef PORT_PLAT_ZW_RUNTIME_H
#define PORT_PLAT_ZW_RUNTIME_H

#include <stddef.h>
#include "plat_zw_compose.h"
#include "plat_zw_recipe.h"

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

#endif
