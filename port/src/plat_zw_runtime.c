#include <stdlib.h>
#include <string.h>

#include "plat_pak_inspector.h"
#include "plat_zw_runtime.h"

#define PORT_ZW_RUNTIME_MAX_MODELS 29u
#define PORT_ZW_RUNTIME_MAX_PAK_SIZE 0x900000u

typedef struct PortZwRuntimeLoadedModel {
    PortZwRecipeDonorIdentity identity;
    const void *pak_bytes;
    size_t pak_size;
    PortZwModelInfo model;
    PortZwTextureInfo textures;
    PortZwChainInfo chains;
    const unsigned char *mesh_bytes;
    size_t mesh_size;
    const unsigned char *texture_bytes;
    size_t texture_size;
    const unsigned char *chain_bytes;
    size_t chain_size;
    uint32_t picture_count;
    uint32_t ramp_count;
} PortZwRuntimeLoadedModel;

typedef struct PortZwRuntimeResolver {
    PortZwRuntimeLoadModel load_model;
    void *context;
    uint32_t count;
    PortZwRuntimeLoadedModel *models;
} PortZwRuntimeResolver;

static int runtime_identity_equal(const PortZwRecipeDonorIdentity *a,
                                  const PortZwRecipeDonorIdentity *b) {
    return a->kind == b->kind && a->costume == b->costume &&
           strcmp(a->name, b->name) == 0;
}

static uint32_t runtime_read_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int runtime_load_identity(PortZwRuntimeResolver *resolver,
                                 const PortZwRecipeDonorIdentity *identity,
                                 PortZwRuntimeLoadedModel **out) {
    PortZwRuntimeLoadedModel *loaded;
    PortPakInfo pak_info;
    PortPakEntryInfo mesh_entry, texture_entry, chain_entry;
    const unsigned char *pak;
    const void *pak_bytes = NULL;
    size_t pak_size = 0u;
    uint32_t i;
    int status;
    if (resolver == NULL || identity == NULL || out == NULL ||
        identity->name[0] == '\0' ||
        memchr(identity->name, '\0', sizeof(identity->name)) == NULL) return 0;
    for (i = 0u; i < resolver->count; ++i) {
        if (runtime_identity_equal(&resolver->models[i].identity, identity)) {
            *out = &resolver->models[i];
            return 1;
        }
    }
    if (resolver->count >= PORT_ZW_RUNTIME_MAX_MODELS) return 0;
    status = resolver->load_model(resolver->context, identity, &pak_bytes, &pak_size);
    if (status != 1 || pak_bytes == NULL || pak_size < 16u ||
        pak_size > PORT_ZW_RUNTIME_MAX_PAK_SIZE) return 0;
    if (!PortPak_InspectMemory(pak_bytes, pak_size, &pak_info) ||
        !PortZwPak_ValidateNativeModel(pak_bytes, pak_size,
            &resolver->models[resolver->count].model,
            &resolver->models[resolver->count].textures,
            &resolver->models[resolver->count].chains)) return 0;
    if (!PortPak_GetEntry(pak_bytes, pak_size, &pak_info,
                          PORT_ZW_MODEL_MESH_PART, &mesh_entry) ||
        !PortPak_GetEntry(pak_bytes, pak_size, &pak_info,
                          PORT_ZW_MODEL_TEXTURE_PART, &texture_entry) ||
        !PortPak_GetEntry(pak_bytes, pak_size, &pak_info,
                          PORT_ZW_MODEL_CHAIN_PART, &chain_entry)) return 0;
    if (mesh_entry.size < PORT_ZW_MODEL_HEADER_MIN_SIZE ||
        mesh_entry.offset > pak_size || mesh_entry.size > pak_size - mesh_entry.offset ||
        texture_entry.offset > pak_size || texture_entry.size > pak_size - texture_entry.offset ||
        chain_entry.offset > pak_size || chain_entry.size > pak_size - chain_entry.offset) return 0;
    pak = (const unsigned char *)pak_bytes;
    loaded = &resolver->models[resolver->count];
    loaded->identity = *identity;
    loaded->pak_bytes = pak_bytes;
    loaded->pak_size = pak_size;
    loaded->mesh_bytes = pak + mesh_entry.offset;
    loaded->mesh_size = mesh_entry.size;
    loaded->texture_bytes = pak + texture_entry.offset;
    loaded->texture_size = texture_entry.size;
    loaded->chain_bytes = pak + chain_entry.offset;
    loaded->chain_size = chain_entry.size;
    loaded->picture_count = loaded->mesh_bytes[0x50u];
    loaded->ramp_count = loaded->mesh_bytes[0x51u];
    if (loaded->picture_count > loaded->textures.entry_count ||
        loaded->ramp_count > loaded->textures.entry_count - loaded->picture_count)
        return 0;
    ++resolver->count;
    *out = loaded;
    return 1;
}

static int runtime_resolve_model(const PortZwRecipeDonorIdentity *identity,
                                 const PortZwModelInfo **model, void *context) {
    PortZwRuntimeResolver *resolver = (PortZwRuntimeResolver *)context;
    PortZwRuntimeLoadedModel *loaded;
    if (model == NULL || !runtime_load_identity(resolver, identity, &loaded)) return 0;
    *model = &loaded->model;
    return 1;
}

static PortZwRuntimeLoadedModel *runtime_find_model(PortZwRuntimeResolver *resolver,
                                                     const PortZwModelInfo *model) {
    uint32_t i;
    if (resolver == NULL || model == NULL) return NULL;
    for (i = 0u; i < resolver->count; ++i)
        if (&resolver->models[i].model == model) return &resolver->models[i];
    return NULL;
}

static int runtime_bind_origin(PortZwRuntimeResolver *resolver,
                               const PortZwModelInfo *model, uint32_t origin,
                               PortZwComposeModelSource model_sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
                               PortZwTextureSource texture_sources[PORT_ZW_TEXTURE_MAX_ORIGINS],
                               PortZwChainSource chain_sources[PORT_ZW_TEXTURE_MAX_ORIGINS]) {
    PortZwRuntimeLoadedModel *loaded;
    if (model == NULL || origin >= PORT_ZW_TEXTURE_MAX_ORIGINS) return 0;
    loaded = runtime_find_model(resolver, model);
    if (loaded == NULL) return 0;
    model_sources[origin].bytes = loaded->mesh_bytes;
    model_sources[origin].size = loaded->mesh_size;
    model_sources[origin].model = &loaded->model;
    texture_sources[origin].bytes = loaded->texture_bytes;
    texture_sources[origin].size = loaded->texture_size;
    texture_sources[origin].picture_count = loaded->picture_count;
    texture_sources[origin].ramp_count = loaded->ramp_count;
    chain_sources[origin].bytes = loaded->chain_bytes;
    chain_sources[origin].size = loaded->chain_size;
    return 1;
}

int PortZwRuntime_BuildRecipeModel(
    const PortZwRecipe *recipe, PortZwRuntimeLoadModel load_model, void *context,
    PortZwTextureRemap *texture_remap,
    void **out_pak_bytes, size_t *out_pak_size) {
    PortZwRuntimeResolver resolver;
    PortZwRecipeDonorIdentity body_identity;
    PortZwRuntimeLoadedModel *body_loaded;
    PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT];
    PortZwComposeExtraLayer extra_layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT];
    PortZwComposeRecordPlan *plan = NULL;
    PortZwComposeModelSource model_sources[PORT_ZW_TEXTURE_MAX_ORIGINS];
    PortZwTextureSource texture_sources[PORT_ZW_TEXTURE_MAX_ORIGINS];
    PortZwChainSource chain_sources[PORT_ZW_TEXTURE_MAX_ORIGINS];
    PortZwTextureRemap remap;
    const char *body_value;
    void *built = NULL;
    size_t built_size = 0u;
    uint32_t i;
    int ok = 0;
    if (recipe == NULL || load_model == NULL || out_pak_bytes == NULL ||
        out_pak_size == NULL) return 0;
    memset(&resolver, 0, sizeof(resolver));
    resolver.load_model = load_model;
    resolver.context = context;
    resolver.models = (PortZwRuntimeLoadedModel *)calloc(
        PORT_ZW_RUNTIME_MAX_MODELS, sizeof(*resolver.models));
    plan = (PortZwComposeRecordPlan *)calloc(1u, sizeof(*plan));
    if (resolver.models == NULL || plan == NULL) goto done;
    body_value = PortZwRecipe_Get(recipe, "body");
    if (body_value == NULL ||
        !PortZwRecipe_ParseDonorIdentity(body_value, &body_identity) ||
        !runtime_load_identity(&resolver, &body_identity, &body_loaded)) goto done;
    if (!PortZwRecipe_ResolveDonorsTyped(recipe, runtime_resolve_model,
                                         &resolver, donors) ||
        !PortZwRecipe_BuildExtraLayersTyped(recipe, runtime_resolve_model,
                                            &resolver, extra_layers)) goto done;
    memset(model_sources, 0, sizeof(model_sources));
    memset(texture_sources, 0, sizeof(texture_sources));
    memset(chain_sources, 0, sizeof(chain_sources));
    if (!runtime_bind_origin(&resolver, &body_loaded->model,
            PORT_ZW_COMPOSE_BODY_ORIGIN, model_sources, texture_sources, chain_sources) ||
        !runtime_bind_origin(&resolver, &body_loaded->model,
            PORT_ZW_COMPOSE_SHADE_ORIGIN, model_sources, texture_sources, chain_sources))
        goto done;
    for (i = 0u; i < PORT_ZW_SLOT_COUNT; ++i) {
        if (donors[i].selected && !donors[i].empty &&
            !runtime_bind_origin(&resolver, donors[i].model, i,
                                 model_sources, texture_sources, chain_sources)) goto done;
        if (donors[i].layer_selected && !donors[i].layer_empty &&
            !runtime_bind_origin(&resolver, donors[i].layer_model,
                PORT_ZW_COMPOSE_LAYER_ORIGIN_BASE + i,
                model_sources, texture_sources, chain_sources)) goto done;
    }
    for (i = 0u; i < PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT; ++i) {
        if (extra_layers[i].selected &&
            !runtime_bind_origin(&resolver, extra_layers[i].model,
                PORT_ZW_COMPOSE_EXTRA_LAYER_ORIGIN_BASE + i,
                model_sources, texture_sources, chain_sources)) goto done;
    }
    if (!PortZwCompose_BuildRecordPlanEx(&body_loaded->model, donors,
                                         extra_layers, plan)) goto done;
    if (texture_remap != NULL) remap = *texture_remap;
    else memset(&remap, 0, sizeof(remap));
    if (!PortZwCompose_BuildNativeModel(body_loaded->pak_bytes, body_loaded->pak_size,
            model_sources, texture_sources, chain_sources,
            PORT_ZW_COMPOSE_ORIGIN_COUNT, PORT_ZW_COMPOSE_BODY_ORIGIN,
            plan, &remap, &built, &built_size)) goto done;
    *out_pak_bytes = built;
    *out_pak_size = built_size;
    built = NULL;
    if (texture_remap != NULL) *texture_remap = remap;
    ok = 1;
done:
    free(built);
    free(plan);
    free(resolver.models);
    return ok;
}
