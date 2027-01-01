#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <limits.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../include/sys/file.h"
#include "../../include/sys/heap.h"

#include "plat_pak_inspector.h"
#include "plat_zw_pak.h"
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


static uint32_t runtime_read_le32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

typedef struct PortZwRuntimeProviderLoadContext {
    const PortZwProvider *provider;
    char currently_building_folder[PORT_ZW_PROVIDER_FOLDER_CAPACITY];
    uint32_t count;
    PortZwRecipeDonorIdentity identities[PORT_ZW_RUNTIME_MAX_MODELS];
    uint32_t kinds[PORT_ZW_RUNTIME_MAX_MODELS];
    void *buffers[PORT_ZW_RUNTIME_MAX_MODELS];
    size_t sizes[PORT_ZW_RUNTIME_MAX_MODELS];
} PortZwRuntimeProviderLoadContext;

static int runtime_provider_read_path(const char *path, void **out_buffer,
                                      size_t *out_size) {
    struct stat st;
    FILE *fp;
    void *buffer;
    size_t got;
    if (path == NULL || out_buffer == NULL || out_size == NULL) return 0;
    if (strncmp(path, "@afs:", 5u) == 0) {
        char *end = NULL;
        long file_id;
        unsigned char *raw;
        int padded_size;
        uint32_t entry_count, actual_size;
        uint64_t table_end;
        errno = 0;
        file_id = strtol(path + 5u, &end, 10);
        if (errno != 0 || end == path + 5u || *end != '\0' ||
            file_id <= 0 || file_id > INT_MAX) return 0;
        padded_size = File_GetSize((int)file_id);
        if (padded_size < 16 ||
            (uint64_t)padded_size > PORT_ZW_RUNTIME_MAX_PAK_SIZE + 0x800u)
            return 0;
        raw = (unsigned char *)File_LoadSync((int)file_id, NULL, 0);
        if (raw == NULL) return 0;
        entry_count = runtime_read_le32(raw);
        table_end = 4u + ((uint64_t)entry_count + 1u) * 4u;
        if (entry_count == 0u || entry_count >= 4096u ||
            table_end > (uint64_t)padded_size) {
            Heap_Free(raw);
            return 0;
        }
        actual_size = runtime_read_le32(raw + 4u + (size_t)entry_count * 4u);
        if ((uint64_t)actual_size < table_end ||
            actual_size > (uint32_t)padded_size ||
            actual_size > PORT_ZW_RUNTIME_MAX_PAK_SIZE) {
            Heap_Free(raw);
            return 0;
        }
        buffer = malloc(actual_size);
        if (buffer == NULL) {
            Heap_Free(raw);
            return 0;
        }
        memcpy(buffer, raw, actual_size);
        Heap_Free(raw);
        *out_buffer = buffer;
        *out_size = actual_size;
        return 1;
    }
    {
        int fd = open(path, O_RDONLY | O_NOFOLLOW);
        if (fd < 0) return 0;
        if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
            st.st_size < 16 || (uint64_t)st.st_size > PORT_ZW_RUNTIME_MAX_PAK_SIZE) {
            close(fd);
            return 0;
        }
        fp = fdopen(fd, "rb");
        if (fp == NULL) {
            close(fd);
            return 0;
        }
    }
    buffer = malloc((size_t)st.st_size);
    if (buffer == NULL) {
        fclose(fp);
        return 0;
    }
    got = fread(buffer, 1u, (size_t)st.st_size, fp);
    {
        int failed = ferror(fp);
        if (fclose(fp) != 0) failed = 1;
        if (failed || got != (size_t)st.st_size) {
            free(buffer);
            return 0;
        }
    }
    *out_buffer = buffer;
    *out_size = got;
    return 1;
}

static int runtime_provider_load_kind(void *context,
                                     const PortZwRecipeDonorIdentity *identity,
                                     uint32_t kind,
                                     const void **pak_bytes, size_t *pak_size) {
    PortZwRuntimeProviderLoadContext *loader =
        (PortZwRuntimeProviderLoadContext *)context;
    char path[PORT_ZW_PROVIDER_PATH_CAPACITY];
    void *buffer = NULL;
    size_t size = 0u;
    uint32_t i;
    if (loader == NULL || loader->provider == NULL || identity == NULL ||
        pak_bytes == NULL || pak_size == NULL || kind > 12u) return 0;
    for (i = 0u; i < loader->count; ++i) {
        if (loader->kinds[i] == kind &&
            runtime_identity_equal(&loader->identities[i], identity)) {
            *pak_bytes = loader->buffers[i];
            *pak_size = loader->sizes[i];
            return 1;
        }
    }
    if (loader->count >= PORT_ZW_RUNTIME_MAX_MODELS ||
        !PortZwProvider_ResolveResource(loader->provider, identity,
            loader->currently_building_folder[0] != '\0' ?
                loader->currently_building_folder : NULL,
            kind, path, sizeof(path)) ||
        !runtime_provider_read_path(path, &buffer, &size)) return 0;
    loader->identities[loader->count] = *identity;
    loader->kinds[loader->count] = kind;
    loader->buffers[loader->count] = buffer;
    loader->sizes[loader->count] = size;
    *pak_bytes = buffer;
    *pak_size = size;
    ++loader->count;
    return 1;
}

static int runtime_provider_load_model(void *context,
                                       const PortZwRecipeDonorIdentity *identity,
                                       const void **pak_bytes, size_t *pak_size) {
    return runtime_provider_load_kind(context, identity, 0u, pak_bytes, pak_size);
}

static void runtime_provider_release(PortZwRuntimeProviderLoadContext *loader) {
    uint32_t i;
    if (loader == NULL) return;
    for (i = 0u; i < loader->count; ++i) free(loader->buffers[i]);
    memset(loader, 0, sizeof(*loader));
}

static int runtime_provider_copy_kind(PortZwRuntimeProviderLoadContext *loader,
                                      const char *donor_value, uint32_t kind,
                                      void **out_buffer, size_t *out_size) {
    PortZwRecipeDonorIdentity identity;
    const void *bytes = NULL;
    size_t size = 0u;
    void *copy;
    if (donor_value == NULL || out_buffer == NULL || out_size == NULL ||
        !PortZwRecipe_ParseDonorIdentity(donor_value, &identity) ||
        !runtime_provider_load_kind(loader, &identity, kind, &bytes, &size) ||
        bytes == NULL || size == 0u) return 0;
    copy = malloc(size);
    if (copy == NULL) return 0;
    memcpy(copy, bytes, size);
    *out_buffer = copy;
    *out_size = size;
    return 1;
}

void PortZwRuntime_FreeResourceSet(PortZwRuntimeResourceSet *resources) {
    if (resources == NULL) return;
    free(resources->model_pak);
    free(resources->moves_animation_pak);
    free(resources->effects_pak);
    free(resources->stance_animation_pak);
    free(resources->voice_model_pak);
    memset(resources, 0, sizeof(*resources));
}

int PortZwRuntime_BuildRecipeModelFromProvider(
    const PortZwRecipe *recipe, const PortZwProvider *provider,
    const char *currently_building_folder, PortZwTextureRemap *texture_remap,
    void **out_pak_bytes, size_t *out_pak_size) {
    PortZwRuntimeProviderLoadContext loader;
    size_t n;
    int result;
    if (provider == NULL || out_pak_bytes == NULL || out_pak_size == NULL)
        return 0;
    memset(&loader, 0, sizeof(loader));
    loader.provider = provider;
    if (currently_building_folder != NULL && currently_building_folder[0] != '\0') {
        n = strlen(currently_building_folder);
        if (n >= sizeof(loader.currently_building_folder)) return 0;
        memcpy(loader.currently_building_folder, currently_building_folder, n + 1u);
    }
    result = PortZwRuntime_BuildRecipeModel(recipe, runtime_provider_load_model,
        &loader, texture_remap, out_pak_bytes, out_pak_size);
    runtime_provider_release(&loader);
    return result;
}

int PortZwRuntime_BuildRecipeModelFromAndroid(
    const PortZwRecipe *recipe, const char *currently_building_folder,
    PortZwTextureRemap *texture_remap,
    void **out_pak_bytes, size_t *out_pak_size) {
    PortZwProviderFilesystemModContext provider_context;
    PortZwProvider provider;
    if (!PortZwProvider_InitFilesystemProviderFromEnv(&provider_context,
            &provider)) return 0;
    return PortZwRuntime_BuildRecipeModelFromProvider(recipe, &provider,
        currently_building_folder, texture_remap, out_pak_bytes, out_pak_size);
}

static int runtime_validate_animation(const void *bytes, size_t size) {
    unsigned char scratch[PORT_ZW_ANIM_RAW_MAX_SIZE];
    PortPakInfo info;
    PortZwAnimPakInfo anim_info;
    return PortZwPak_InspectAnimationFile(bytes, size, &info) &&
           PortZwPak_ValidateAnimationPayloads(bytes, size, scratch,
               sizeof(scratch), &anim_info);
}

int PortZwRuntime_BuildResourceSetFromProvider(
    const PortZwRecipe *recipe, const PortZwProvider *provider,
    const char *currently_building_folder, PortZwTextureRemap *texture_remap,
    PortZwRuntimeResourceSet *out_resources) {
    PortZwRuntimeProviderLoadContext loader;
    PortZwRuntimeResourceSet built;
    PortZwRecipeCore core;
    PortZwTextureRemap remap;
    PortPakInfo pak_info;
    PortZwPakInfo model_info;
    PortZwRecipeDonorIdentity voice_identity;
    const void *voice_bytes = NULL;
    size_t voice_size = 0u, n;
    int ok = 0;
    if (recipe == NULL || provider == NULL || out_resources == NULL ||
        !PortZwRecipe_ResolveCore(recipe, &core, NULL)) return 0;
    memset(&loader, 0, sizeof(loader));
    memset(&built, 0, sizeof(built));
    loader.provider = provider;
    if (currently_building_folder != NULL && currently_building_folder[0] != '\0') {
        n = strlen(currently_building_folder);
        if (n >= sizeof(loader.currently_building_folder)) return 0;
        memcpy(loader.currently_building_folder, currently_building_folder, n + 1u);
    }
    if (texture_remap != NULL) remap = *texture_remap;
    else memset(&remap, 0, sizeof(remap));

    if (!PortZwRuntime_BuildRecipeModel(recipe, runtime_provider_load_model,
            &loader, &remap, &built.model_pak, &built.model_size)) goto done;
    if (!runtime_provider_copy_kind(&loader, core.moves, 8u,
            &built.moves_animation_pak, &built.moves_animation_size) ||
        !runtime_validate_animation(built.moves_animation_pak,
                                    built.moves_animation_size)) goto done;
    if (!runtime_provider_copy_kind(&loader, core.effects, 9u,
            &built.effects_pak, &built.effects_size) ||
        !PortZwPak_InspectEffectsFile(built.effects_pak, built.effects_size,
                                      &pak_info)) goto done;
    if (!runtime_provider_copy_kind(&loader, core.stance, 8u,
            &built.stance_animation_pak, &built.stance_animation_size) ||
        !runtime_validate_animation(built.stance_animation_pak,
                                    built.stance_animation_size)) goto done;
    if (!PortZwRecipe_ParseDonorIdentity(core.voice, &voice_identity) ||
        !runtime_provider_load_kind(&loader, &voice_identity, 0u,
            &voice_bytes, &voice_size) ||
        !PortZwPak_InspectModel(voice_bytes, voice_size, &model_info)) goto done;
    built.voice_model_pak = malloc(voice_size);
    if (built.voice_model_pak == NULL) goto done;
    memcpy(built.voice_model_pak, voice_bytes, voice_size);
    built.voice_model_size = voice_size;

    *out_resources = built;
    memset(&built, 0, sizeof(built));
    if (texture_remap != NULL) *texture_remap = remap;
    ok = 1;
done:
    PortZwRuntime_FreeResourceSet(&built);
    runtime_provider_release(&loader);
    return ok;
}

int PortZwRuntime_BuildResourceSetFromAndroid(
    const PortZwRecipe *recipe, const char *currently_building_folder,
    PortZwTextureRemap *texture_remap,
    PortZwRuntimeResourceSet *out_resources) {
    PortZwProviderFilesystemModContext provider_context;
    PortZwProvider provider;
    if (!PortZwProvider_InitFilesystemProviderFromEnv(&provider_context,
            &provider)) return 0;
    return PortZwRuntime_BuildResourceSetFromProvider(recipe, &provider,
        currently_building_folder, texture_remap, out_resources);
}
