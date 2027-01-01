#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <dirent.h>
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
#include "plat_characters.h"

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

static int runtime_provider_read_path(const char *path, uint32_t kind, void **out_buffer,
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
            (kind <= 9u && (uint64_t)padded_size > PORT_ZW_RUNTIME_MAX_PAK_SIZE + 0x800u) ||
            (kind == 10u && padded_size > 0x17000) ||
            (kind >= 11u && padded_size > 0x1000)) return 0;
        raw = (unsigned char *)File_LoadSync((int)file_id, NULL, 0);
        if (raw == NULL) return 0;
        if (kind <= 9u) {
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
        } else if (kind == 10u) {
            uint32_t width = runtime_read_le32(raw);
            uint32_t payload = runtime_read_le32(raw + 4u);
            if (width < 0x100u || width > 0x20800u || payload == 0u ||
                (uint64_t)payload + 8u > (uint64_t)padded_size) {
                Heap_Free(raw);
                return 0;
            }
            actual_size = payload + 8u;
        } else {
            actual_size = (uint32_t)padded_size;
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
        uint64_t max_size = kind <= 9u ? PORT_ZW_RUNTIME_MAX_PAK_SIZE :
            (kind == 10u ? 0x16800u : 0x1000u);
        if (fd < 0) return 0;
        if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
            st.st_size < 8 || (uint64_t)st.st_size > max_size) {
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
        !runtime_provider_read_path(path, kind, &buffer, &size)) return 0;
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

void PortZwRuntime_FreeResourceSet(PortZwRuntimeResourceSet *resources) {
    if (resources == NULL) return;
    free(resources->portrait_cdbt);
    free(resources->model_pak);
    free(resources->moves_animation_pak);
    free(resources->effects_pak);
    free(resources->stance_animation_pak);
    free(resources->voice_model_pak);
    free(resources->style_model_pak);
    free(resources->side_data[0]);
    free(resources->side_data[1]);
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

static int runtime_validate_portrait(const void *bytes, size_t size) {
    const unsigned char *data = (const unsigned char *)bytes;
    uint32_t width, payload;
    if (data == NULL || size < 8u || size > 0x16800u) return 0;
    width = runtime_read_le32(data);
    payload = runtime_read_le32(data + 4u);
    return width >= 0x100u && width <= 0x20800u && payload != 0u &&
           (uint64_t)payload + 8u <= size;
}

static int runtime_validate_animation(const void *bytes, size_t size) {
    unsigned char scratch[PORT_ZW_ANIM_RAW_MAX_SIZE];
    PortPakInfo info;
    PortZwAnimPakInfo anim_info;
    return PortZwPak_InspectAnimationFile(bytes, size, &info) &&
           PortZwPak_ValidateAnimationPayloads(bytes, size, scratch,
               sizeof(scratch), &anim_info);
}

static int runtime_parse_roster_identity(const char *value,
                                          PortZwRecipeDonorIdentity *out) {
    /* Recipes may select either stock roster donors or another installed mod. */
    return PortZwRecipe_ParseDonorIdentity(value, out);
}

static int runtime_load_recipe_donor(PortZwRuntimeProviderLoadContext *loader,
                                     const char *value, uint32_t kind,
                                     uint16_t default_slot, uint16_t max_slot,
                                     int allow_slot_suffix,
                                     const void **out_bytes, size_t *out_size,
                                     uint16_t *out_slot) {
    char donor_text[PORT_ZW_RECIPE_VALUE_CAPACITY];
    PortZwRecipeDonorIdentity identity;
    size_t n;
    uint16_t slot = default_slot;
    if (value == NULL || value[0] == '\0' || out_bytes == NULL ||
        out_size == NULL) return 0;
    n = strlen(value);
    if (n >= sizeof(donor_text)) return 0;
    memcpy(donor_text, value, n + 1u);
    if (allow_slot_suffix) {
        char *colon = strrchr(donor_text, ':');
        if (colon != NULL) {
            const char *p = colon + 1;
            unsigned long parsed = 0u;
            if (*p == '\0') return 0;
            for (; *p != '\0'; ++p) {
                unsigned long digit;
                if (*p < '0' || *p > '9') return 0;
                digit = (unsigned long)(*p - '0');
                if (digit > max_slot || parsed > ((unsigned long)max_slot - digit) / 10u) return 0;
                parsed = parsed * 10u + digit;
            }
            if (parsed == 0u || parsed > max_slot) return 0;
            slot = (uint16_t)(parsed - 1u);
            *colon = '\0';
        }
    }
    if (!PortZwRecipe_ParseDonorIdentity(donor_text, &identity) ||
        !runtime_provider_load_kind(loader, &identity, kind,
                                    out_bytes, out_size)) return 0;
    if (out_slot != NULL) *out_slot = slot;
    return 1;
}

static int runtime_recipe_load_optional(PortZwRuntimeProviderLoadContext *loader,
                                        const PortZwRecipe *recipe,
                                        const char *key, uint32_t kind,
                                        uint16_t default_slot, uint16_t max_slot,
                                        int allow_slot_suffix,
                                        const void **out_bytes, size_t *out_size,
                                        uint16_t *out_slot) {
    const char *value = PortZwRecipe_Get(recipe, key);
    if (value == NULL || value[0] == '\0') return 1;
    return runtime_load_recipe_donor(loader, value, kind, default_slot,
        max_slot, allow_slot_suffix, out_bytes, out_size, out_slot);
}

static int runtime_resolve_base_character_id(
        const PortZwProvider *provider,
        const PortZwRecipeDonorIdentity *body,
        const char *currently_building_folder, int *base_character_id) {
    int fighter_id = -1;
    if (provider == NULL || body == NULL || base_character_id == NULL) return 0;
    if (body->kind == PORT_ZW_RECIPE_DONOR_ROSTER) {
        if (provider->resolve_roster == NULL ||
            provider->resolve_roster(provider->context, body->name, &fighter_id) != 1)
            return 0;
    } else if (body->kind == PORT_ZW_RECIPE_DONOR_MOD_FOLDER) {
        PortZwProviderModInfo mod;
        if (provider->inspect_mod == NULL ||
            provider->inspect_mod(provider->context, body->name,
                currently_building_folder, &mod) != 1 ||
            strcmp(mod.folder, body->name) != 0) return 0;
        if (mod.is_new)
            fighter_id = mod.template_fighter >= 0 ? mod.template_fighter : mod.chara;
        else
            fighter_id = mod.target >= 0 ? mod.target : mod.chara;
    } else {
        return 0;
    }
    if (fighter_id < 0 || (uint32_t)fighter_id >= PORT_ZW_PROVIDER_ROSTER_COUNT) return 0;
    *base_character_id = fighter_id;
    return 1;
}

int PortZwRuntime_BuildResourceSetFromProvider(
    const PortZwRecipe *recipe, const PortZwProvider *provider,
    const char *currently_building_folder, PortZwTextureRemap *texture_remap,
    PortZwRuntimeResourceSet *out_resources) {
    static const char *const animation_keys[PORT_ZW_ANIM_CATEGORY_COUNT] = {
        "anim_move", "anim_charge", "anim_melee", "anim_ki", "anim_grab",
        "anim_guard", "anim_intro", "anim_victory", "anim_taunt"
    };
    static const char *const skill_keys[2] = {"blast1_1", "blast1_2"};
    static const char *const skill_fx_keys[2] = {"blast1_1fx", "blast1_2fx"};
    static const char *const technique_keys[3] = {"blast2_1", "blast2_2", "ultimate"};
    static const char *const technique_fx_keys[3] = {
        "blast2_1fx", "blast2_2fx", "ultimatefx"
    };
    static const char *const camera_keys[3] = {
        "cam_blast2_1", "cam_blast2_2", "cam_ultimate_in"
    };
    PortZwRuntimeProviderLoadContext loader;
    PortZwRuntimeResourceSet built;
    PortZwRecipeCore core;
    PortZwRecipeDonorIdentity body_identity, moves_identity, voice_identity, style_identity;
    PortZwTextureRemap remap;
    PortZwAnimWarriorSpec anim_spec;
    PortZwEffectsWarriorSpec effects_spec;
    PortPakInfo pak_info;
    PortZwPakInfo model_info;
    PortZwAnimPakInfo anim_info;
    const void *bytes = NULL;
    size_t size = 0u, n;
    unsigned char animation_scratch[PORT_ZW_ANIM_RAW_MAX_SIZE];
    uint32_t i;
    int base_character_id = -1;
    int ok = 0;
    if (recipe == NULL || provider == NULL || out_resources == NULL ||
        !PortZwRecipe_ResolveCore(recipe, &core, NULL) ||
        !runtime_parse_roster_identity(core.body, &body_identity) ||
        !runtime_parse_roster_identity(core.moves, &moves_identity) ||
        !runtime_parse_roster_identity(core.voice, &voice_identity) ||
        !runtime_parse_roster_identity(core.style != NULL && core.style[0] != '\0' ?
                                        core.style : core.moves, &style_identity) ||
        !PortZwProvider_ResolveRosterName(NULL, moves_identity.name,
                                           &base_character_id)) return 0;
    memset(&loader, 0, sizeof(loader));
    memset(&built, 0, sizeof(built));
    built.base_character_id = base_character_id;
    memset(&anim_spec, 0, sizeof(anim_spec));
    memset(&effects_spec, 0, sizeof(effects_spec));
    loader.provider = provider;
    if (currently_building_folder != NULL && currently_building_folder[0] != '\0') {
        n = strlen(currently_building_folder);
        if (n >= sizeof(loader.currently_building_folder)) return 0;
        memcpy(loader.currently_building_folder, currently_building_folder, n + 1u);
    }
    if (texture_remap != NULL) remap = *texture_remap;
    else memset(&remap, 0, sizeof(remap));

    /* First build the native model from the body's base and the twelve part slots. */
    if (!runtime_resolve_base_character_id(provider, &body_identity,
            currently_building_folder, &built.base_character_id) ||
        !PortZwRuntime_BuildRecipeModel(recipe, runtime_provider_load_model,
            &loader, &remap, &built.model_pak, &built.model_size)) goto done;
    /* The moves bank is the base for all animation categories; the effects bank is
       the base for skills, techniques and camera data. */
    if (!runtime_load_recipe_donor(&loader, core.moves, 8u, 0u, 0u, 0,
            &bytes, &size, NULL) ||
        !runtime_validate_animation(bytes, size)) goto done;
    {
        const void *base_moves = bytes;
        size_t base_moves_size = size;
        if (!runtime_load_recipe_donor(&loader, core.effects, 9u, 0u, 0u, 0,
                &bytes, &size, NULL) ||
            !PortZwPak_InspectEffectsFile(bytes, size, &pak_info)) goto done;
        {
            const void *base_effects = bytes;
            size_t base_effects_size = size;

            if (!runtime_load_recipe_donor(&loader, core.stance, 8u, 0u, 0u, 0,
                    &bytes, &size, NULL) ||
                !runtime_validate_animation(bytes, size)) goto done;
            built.stance_animation_pak = malloc(size);
            if (built.stance_animation_pak == NULL) goto done;
            memcpy(built.stance_animation_pak, bytes, size);
            built.stance_animation_size = size;

            if (!runtime_provider_load_kind(&loader, &voice_identity, 0u,
                    &bytes, &size) ||
                !PortZwPak_InspectModel(bytes, size, &model_info)) goto done;
            built.voice_model_pak = malloc(size);
            if (built.voice_model_pak == NULL) goto done;
            memcpy(built.voice_model_pak, bytes, size);
            built.voice_model_size = size;
            if (!runtime_provider_load_kind(&loader, &style_identity, 0u,
                    &bytes, &size) ||
                !PortZwPak_InspectModel(bytes, size, &model_info)) goto done;
            built.style_model_pak = malloc(size);
            if (built.style_model_pak == NULL) goto done;
            memcpy(built.style_model_pak, bytes, size);
            built.style_model_size = size;

            if (!runtime_provider_load_kind(&loader, &body_identity, 10u,
                    &bytes, &size) || !runtime_validate_portrait(bytes, size)) goto done;
            built.portrait_cdbt = malloc(size);
            if (built.portrait_cdbt == NULL) goto done;
            memcpy(built.portrait_cdbt, bytes, size);
            built.portrait_size = size;
            for (i = 0u; i < 2u; ++i) {
                if (!runtime_provider_load_kind(&loader, &body_identity, 11u + i,
                        &bytes, &size) || size == 0u || size > 0x1000u) goto done;
                built.side_data[i] = malloc(size);
                if (built.side_data[i] == NULL) goto done;
                memcpy(built.side_data[i], bytes, size);
                built.side_data_sizes[i] = size;
            }

            /* Category overrides. Unspecified categories inherit the moves bank.
               The native builder always keeps melee/rush motions from the moves donor. */
            for (i = 0u; i < PORT_ZW_ANIM_CATEGORY_COUNT; ++i) {
                if (i == PORT_ZW_ANIM_MELEE) continue;
                if (!runtime_recipe_load_optional(&loader, recipe,
                        animation_keys[i], 8u, 0u, 0u, 0,
                        &anim_spec.category_paks[i],
                        &anim_spec.category_sizes[i], NULL)) goto done;
            }
            if (!runtime_recipe_load_optional(&loader, recipe, "finishers",
                    8u, 0u, 0u, 0, &anim_spec.finisher_pak,
                    &anim_spec.finisher_size, NULL)) goto done;
            anim_spec.stance_pak = built.stance_animation_pak;
            anim_spec.stance_size = built.stance_animation_size;

            for (i = 0u; i < 2u; ++i) {
                anim_spec.skill_from[i] = (uint16_t)i;
                effects_spec.skill_from[i] = (uint16_t)i;
                effects_spec.skill_fx_from[i] = (uint16_t)i;
                if (!runtime_recipe_load_optional(&loader, recipe, skill_keys[i],
                        8u, (uint16_t)i, 2u, 1,
                        &anim_spec.skill_paks[i], &anim_spec.skill_sizes[i],
                        &anim_spec.skill_from[i]) ||
                    !runtime_recipe_load_optional(&loader, recipe, skill_fx_keys[i],
                        9u, (uint16_t)i, 2u, 1,
                        &effects_spec.skill_fx_paks[i], &effects_spec.skill_fx_sizes[i],
                        &effects_spec.skill_fx_from[i])) goto done;
                anim_spec.skill_from[i] = anim_spec.skill_from[i] <= 1u
                    ? anim_spec.skill_from[i] : (uint16_t)i;
                effects_spec.skill_fx_from[i] = effects_spec.skill_fx_from[i] <= 1u
                    ? effects_spec.skill_fx_from[i] : (uint16_t)i;
                if (!runtime_recipe_load_optional(&loader, recipe, skill_keys[i],
                        9u, (uint16_t)i, 2u, 1,
                        &effects_spec.skill_paks[i], &effects_spec.skill_sizes[i],
                        &effects_spec.skill_from[i])) goto done;
            }
            for (i = 0u; i < 3u; ++i) {
                anim_spec.technique_from[i] = (uint16_t)i;
                effects_spec.technique_from[i] = (uint16_t)i;
                effects_spec.technique_fx_from[i] = (uint16_t)i;
                effects_spec.technique_camera_from[i] = (uint16_t)i;
                if (!runtime_recipe_load_optional(&loader, recipe, technique_keys[i],
                        8u, (uint16_t)i, 3u, 1,
                        &anim_spec.technique_paks[i], &anim_spec.technique_sizes[i],
                        &anim_spec.technique_from[i]) ||
                    !runtime_recipe_load_optional(&loader, recipe, technique_keys[i],
                        9u, (uint16_t)i, 3u, 1,
                        &effects_spec.technique_paks[i], &effects_spec.technique_sizes[i],
                        &effects_spec.technique_from[i]) ||
                    !runtime_recipe_load_optional(&loader, recipe, technique_fx_keys[i],
                        9u, (uint16_t)i, 3u, 1,
                        &effects_spec.technique_fx_paks[i],
                        &effects_spec.technique_fx_sizes[i],
                        &effects_spec.technique_fx_from[i]) ||
                    !runtime_recipe_load_optional(&loader, recipe, camera_keys[i],
                        9u, (uint16_t)i, 3u, 1,
                        &effects_spec.technique_camera_paks[i],
                        &effects_spec.technique_camera_sizes[i],
                        &effects_spec.technique_camera_from[i])) goto done;
            }
            effects_spec.ultimate_loop_camera_from = 2u;
            if (!runtime_recipe_load_optional(&loader, recipe, "cam_ultimate_loop",
                    9u, 2u, 3u, 1, &effects_spec.ultimate_loop_camera_pak,
                    &effects_spec.ultimate_loop_camera_size,
                    &effects_spec.ultimate_loop_camera_from)) goto done;

            if (!PortZwAnim_BuildWarriorPak(base_moves, base_moves_size,
                    &anim_spec, animation_scratch, sizeof(animation_scratch),
                    &built.moves_animation_pak, &built.moves_animation_size,
                    &anim_info) ||
                !runtime_validate_animation(built.moves_animation_pak,
                    built.moves_animation_size)) goto done;
            if (!PortZwEffects_BuildWarriorPak(base_effects, base_effects_size,
                    &effects_spec, &built.effects_pak, &built.effects_size,
                    &pak_info) ||
                !PortZwPak_InspectEffectsFile(built.effects_pak,
                    built.effects_size, &pak_info)) goto done;
        }
    }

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


static int runtime_valid_package_id(const char *value) {
    size_t n, i;
    if (value == NULL) return 0;
    n = strlen(value);
    if (n < 2u || n >= 65u ||
        !((value[0] >= 'a' && value[0] <= 'z') ||
          (value[0] >= 'A' && value[0] <= 'Z') ||
          (value[0] >= '0' && value[0] <= '9'))) return 0;
    for (i = 0u; i < n; ++i) {
        unsigned char ch = (unsigned char)value[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '_' || ch == '-' || ch == '.'))
            return 0;
        if (ch == '.' && i + 1u < n && value[i + 1u] == '.') return 0;
    }
    return 1;
}

static int runtime_json_escape(const char *value, char *out, size_t capacity) {
    size_t i, n = 0u;
    if (value == NULL || out == NULL || capacity == 0u) return 0;
    for (i = 0u; value[i] != '\0'; ++i) {
        unsigned char ch = (unsigned char)value[i];
        if (ch < 0x20u) return 0;
        if (ch == '"' || ch == '\\') {
            if (n + 2u >= capacity) return 0;
            out[n++] = '\\';
            out[n++] = (char)ch;
        } else {
            if (n + 1u >= capacity) return 0;
            out[n++] = (char)ch;
        }
    }
    out[n] = '\0';
    return 1;
}

static int runtime_resource_fits(size_t size, size_t capacity) {
    size_t transfer;
    if (size == 0u || size > (size_t)-1 - 2047u) return 0;
    transfer = (size + 2047u) & ~(size_t)2047u;
    return transfer <= capacity;
}

static int runtime_write_file(const char *directory, const char *name,
                              const void *bytes, size_t size) {
    char path[PORT_ZW_PROVIDER_PATH_CAPACITY * 2u];
    FILE *fp;
    int n, failed = 0;
    if (directory == NULL || name == NULL || bytes == NULL || size == 0u) return 0;
    n = snprintf(path, sizeof(path), "%s/%s", directory, name);
    if (n < 0 || (size_t)n >= sizeof(path)) return 0;
    fp = fopen(path, "wb");
    if (fp == NULL) return 0;
    if (fwrite(bytes, 1u, size, fp) != size || fflush(fp) != 0 ||
        fsync(fileno(fp)) != 0) failed = 1;
    if (fclose(fp) != 0) failed = 1;
    return !failed;
}

static void runtime_remove_package_directory(const char *directory) {
    static const char *const files[] = {
        "character.json", "portrait.cdbt", "model.pak", "animation_a.pak",
        "animation_b.pak", "stance.pak", "voice_model.pak", "style_model.pak",
        "side_data_p1.bin", "side_data_p2.bin"
    };
    char path[PORT_ZW_PROVIDER_PATH_CAPACITY * 2u];
    size_t i;
    if (directory == NULL || directory[0] == '\0') return;
    for (i = 0u; i < sizeof(files) / sizeof(files[0]); ++i) {
        int n = snprintf(path, sizeof(path), "%s/%s", directory, files[i]);
        if (n > 0 && (size_t)n < sizeof(path)) unlink(path);
    }
    rmdir(directory);
}

static int runtime_package_manifest(const PortZwRuntimeResourceSet *resources,
                                    const char *package_id, const char *display_name,
                                    char *out, size_t capacity) {
    char escaped_name[512];
    int n;
    if (resources == NULL || !runtime_json_escape(display_name, escaped_name,
                                                   sizeof(escaped_name))) return 0;
    n = snprintf(out, capacity,
        "{\"schema\":2,\"creator\":\"z_warriors\",\"package_type\":\"fighter\",\"id\":\"%s\","
        "\"name\":\"%s\",\"version\":\"1\",\"base_character_id\":%d,"
        "\"assets\":[\"portrait.cdbt\",\"model.pak\",\"animation_a.pak\","
        "\"animation_b.pak\",\"stance.pak\",\"voice_model.pak\",\"style_model.pak\",\"side_data_p1.bin\",\"side_data_p2.bin\"],"
        "\"resources\":{\"portrait\":\"portrait.cdbt\",\"model\":\"model.pak\","
        "\"animation_a\":\"animation_a.pak\",\"animation_b\":\"animation_b.pak\","
        "\"voice\":\"\",\"side_data\":\"\"}}",
        package_id, escaped_name, resources->base_character_id);
    return n >= 0 && (size_t)n < capacity;
}


static int runtime_package_is_generated(const char *directory,
                                         const char *package_id) {
    char path[PORT_ZW_PROVIDER_PATH_CAPACITY * 2u];
    char expected_id[128];
    char contents[4096];
    FILE *fp;
    struct stat st;
    size_t got;
    int n, failed;
    n = snprintf(path, sizeof(path), "%s/character.json", directory);
    if (n < 0 || (size_t)n >= sizeof(path)) return 0;
    n = snprintf(expected_id, sizeof(expected_id), "\"id\":\"%s\"", package_id);
    if (n < 0 || (size_t)n >= sizeof(expected_id)) return 0;
    if (lstat(path, &st) != 0 || S_ISLNK(st.st_mode) || !S_ISREG(st.st_mode))
        return 0;
    fp = fopen(path, "rb");
    if (fp == NULL) return 0;
    got = fread(contents, 1u, sizeof(contents) - 1u, fp);
    failed = ferror(fp);
    if (fclose(fp) != 0) failed = 1;
    if (failed) return 0;
    contents[got] = '\0';
    return strstr(contents, "\"creator\":\"z_warriors\"") != NULL &&
           strstr(contents, expected_id) != NULL;
}


static int runtime_install_recipe_package_from_android(
    const PortZwRecipe *recipe, const char *package_id, const char *display_name,
    const char *currently_building_folder, uint32_t *out_runtime_id,
    int refresh_registry) {
    PortZwProviderFilesystemModContext provider_context;
    PortZwProvider provider;
    PortZwRuntimeResourceSet resources;
    PortZwTextureRemap remap;
    char characters_root[PORT_ZW_PROVIDER_PATH_CAPACITY];
    char target_dir[PORT_ZW_PROVIDER_PATH_CAPACITY];
    char temp_template[PORT_ZW_PROVIDER_PATH_CAPACITY];
    char temp_dir[PORT_ZW_PROVIDER_PATH_CAPACITY];
    char backup_template[PORT_ZW_PROVIDER_PATH_CAPACITY];
    char backup_dir[PORT_ZW_PROVIDER_PATH_CAPACITY];
    char manifest[4096];
    const char *configured_root;
    struct stat st;
    uint32_t i, runtime_id = 0u;
    int n, installed = 0, target_exists = 0, backup_active = 0;
    if (recipe == NULL || !runtime_valid_package_id(package_id) ||
        display_name == NULL || display_name[0] == '\0' ||
        strlen(display_name) >= 256u || (refresh_registry && out_runtime_id == NULL)) return 0;
    memset(&resources, 0, sizeof(resources));
    memset(&remap, 0, sizeof(remap));
    if (!PortZwProvider_InitFilesystemProviderFromEnv(&provider_context, &provider) ||
        !PortZwRuntime_BuildResourceSetFromProvider(recipe, &provider,
            currently_building_folder, &remap, &resources)) goto done;
    if (!runtime_resource_fits(resources.portrait_size, 0x16800u) ||
        !runtime_resource_fits(resources.model_size, 0xCE000u) ||
        !runtime_resource_fits(resources.moves_animation_size, 0x160800u) ||
        !runtime_resource_fits(resources.effects_size, 0xCE800u) ||
        !runtime_resource_fits(resources.side_data_sizes[0], 0x1000u) ||
        !runtime_resource_fits(resources.side_data_sizes[1], 0x1000u)) goto done;
    configured_root = getenv("BT3_CHARACTERS");
    if (configured_root != NULL && configured_root[0] != '\0') {
        n = snprintf(characters_root, sizeof(characters_root), "%s", configured_root);
    } else {
        n = snprintf(characters_root, sizeof(characters_root), "%s/characters",
                     provider_context.mods_root);
    }
    if (n < 0 || (size_t)n >= sizeof(characters_root)) goto done;
    if (lstat(characters_root, &st) != 0) {
        if (errno != ENOENT || mkdir(characters_root, 0700) != 0) goto done;
        if (lstat(characters_root, &st) != 0) goto done;
    }
    if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode)) goto done;
    n = snprintf(target_dir, sizeof(target_dir), "%s/%s", characters_root, package_id);
    if (n < 0 || (size_t)n >= sizeof(target_dir)) goto done;
    if (lstat(target_dir, &st) == 0) {
        if (!S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode) ||
            !runtime_package_is_generated(target_dir, package_id)) goto done;
        target_exists = 1;
    } else if (errno != ENOENT) {
        goto done;
    }
    if (refresh_registry) {
        PortCharacters_Refresh();
        for (i = 0u; i < PortCharacters_Count(); ++i) {
            const PortCharacterInfo *info = PortCharacters_Get(i);
            if (info != NULL && strcmp(info->package_id, package_id) == 0 &&
                !target_exists) goto done;
        }
    }
    n = snprintf(temp_template, sizeof(temp_template), "%s/.zwtmpXXXXXX", characters_root);
    if (n < 0 || (size_t)n >= sizeof(temp_template) ||
        mkdtemp(temp_template) == NULL) goto done;
    memcpy(temp_dir, temp_template, strlen(temp_template) + 1u);
    if (!runtime_write_file(temp_dir, "portrait.cdbt",
            resources.portrait_cdbt, resources.portrait_size) ||
        !runtime_write_file(temp_dir, "model.pak",
            resources.model_pak, resources.model_size) ||
        !runtime_write_file(temp_dir, "animation_a.pak",
            resources.moves_animation_pak, resources.moves_animation_size) ||
        !runtime_write_file(temp_dir, "animation_b.pak",
            resources.effects_pak, resources.effects_size) ||
        !runtime_write_file(temp_dir, "stance.pak",
            resources.stance_animation_pak, resources.stance_animation_size) ||
        !runtime_write_file(temp_dir, "voice_model.pak",
            resources.voice_model_pak, resources.voice_model_size) ||
        !runtime_write_file(temp_dir, "style_model.pak",
            resources.style_model_pak, resources.style_model_size) ||
        !runtime_write_file(temp_dir, "side_data_p1.bin",
            resources.side_data[0], resources.side_data_sizes[0]) ||
        !runtime_write_file(temp_dir, "side_data_p2.bin",
            resources.side_data[1], resources.side_data_sizes[1]) ||
        !runtime_package_manifest(&resources, package_id, display_name,
                                  manifest, sizeof(manifest)) ||
        !runtime_write_file(temp_dir, "character.json", manifest, strlen(manifest)))
        goto cleanup_temp;
    if (target_exists) {
        n = snprintf(backup_template, sizeof(backup_template),
                     "%s/.zwoldXXXXXX", characters_root);
        if (n < 0 || (size_t)n >= sizeof(backup_template) ||
            mkdtemp(backup_template) == NULL) goto cleanup_temp;
        memcpy(backup_dir, backup_template, strlen(backup_template) + 1u);
        if (rmdir(backup_dir) != 0 || rename(target_dir, backup_dir) != 0) {
            rmdir(backup_dir);
            goto cleanup_temp;
        }
        backup_active = 1;
    }
    if (rename(temp_dir, target_dir) != 0) {
        if (backup_active && rename(backup_dir, target_dir) == 0)
            backup_active = 0;
        goto cleanup_temp;
    }
    installed = 1;
    if (refresh_registry) {
        PortCharacters_Refresh();
        for (i = 0u; i < PortCharacters_Count(); ++i) {
            const PortCharacterInfo *info = PortCharacters_Get(i);
            if (info != NULL && strcmp(info->package_id, package_id) == 0) {
                runtime_id = info->runtime_id;
                break;
            }
        }
        if (runtime_id == 0u) {
            runtime_remove_package_directory(target_dir);
            if (backup_active && rename(backup_dir, target_dir) == 0)
                backup_active = 0;
            PortCharacters_Refresh();
            installed = 0;
            goto done;
        }
        *out_runtime_id = runtime_id;
    }
    if (backup_active) {
        runtime_remove_package_directory(backup_dir);
        backup_active = 0;
    }
    installed = 1;
    goto done;
cleanup_temp:
    runtime_remove_package_directory(temp_dir);
done:
    PortZwRuntime_FreeResourceSet(&resources);
    return installed;
}

int PortZwRuntime_InstallRecipePackageFromAndroid(
    const PortZwRecipe *recipe, const char *package_id, const char *display_name,
    const char *currently_building_folder, uint32_t *out_runtime_id) {
    return runtime_install_recipe_package_from_android(recipe, package_id,
        display_name, currently_building_folder, out_runtime_id, 1);
}


int PortZwRuntime_ProcessPendingRecipes(void) {
    const char *mods_root = getenv("BT3_MODS");
    char recipe_root[PORT_ZW_PROVIDER_PATH_CAPACITY];
    struct stat root_stat;
    struct dirent **entries = NULL;
    int count, i, processed = 0;
    if (mods_root == NULL || mods_root[0] == '\0') return 0;
    {
        int n = snprintf(recipe_root, sizeof(recipe_root), "%s/warrior-recipes", mods_root);
        if (n < 0 || (size_t)n >= sizeof(recipe_root)) return 0;
    }
    if (lstat(recipe_root, &root_stat) != 0 || !S_ISDIR(root_stat.st_mode) ||
        S_ISLNK(root_stat.st_mode)) return 0;
    count = scandir(recipe_root, &entries, NULL, alphasort);
    if (count < 0) return 0;
    for (i = 0; i < count; ++i) {
        const char *entry = entries[i]->d_name;
        size_t entry_len = strlen(entry);
        char marker_path[PORT_ZW_PROVIDER_PATH_CAPACITY * 2u];
        char recipe_path[PORT_ZW_PROVIDER_PATH_CAPACITY * 2u];
        char recipe_name[128], status_name[160], package_id[65];
        char display_fallback[128];
        struct stat marker_stat, recipe_stat;
        FILE *fp = NULL;
        char *recipe_text = NULL;
        PortZwRecipe *recipe = NULL;
        size_t got;
        int n, success = 0;
        if (entry_len <= 11u || entry_len >= sizeof(recipe_name) ||
            strcmp(entry, ".") == 0 || strcmp(entry, "..") == 0 ||
            strcmp(entry + entry_len - 12u, ".txt.pending") != 0) continue;
        n = snprintf(marker_path, sizeof(marker_path), "%s/%s", recipe_root, entry);
        if (n < 0 || (size_t)n >= sizeof(marker_path) ||
            lstat(marker_path, &marker_stat) != 0 || S_ISLNK(marker_stat.st_mode) ||
            !S_ISREG(marker_stat.st_mode) || marker_stat.st_size <= 0 ||
            marker_stat.st_size >= (off_t)sizeof(package_id)) continue;
        fp = fopen(marker_path, "rb");
        if (fp == NULL) continue;
        got = fread(package_id, 1u, sizeof(package_id) - 1u, fp);
        {
            int failed = ferror(fp);
            if (fclose(fp) != 0) failed = 1;
            fp = NULL;
            if (failed || got == 0u) continue;
        }
        package_id[got] = '\0';
        while (got > 0u && (package_id[got - 1u] == '\n' ||
               package_id[got - 1u] == '\r' || package_id[got - 1u] == ' ' ||
               package_id[got - 1u] == '\t')) package_id[--got] = '\0';
        if (!runtime_valid_package_id(package_id) ||
            strncmp(package_id, "zw-", 3u) != 0) {
            unlink(marker_path);
            continue;
        }
        memcpy(recipe_name, entry, entry_len - 8u);
        recipe_name[entry_len - 8u] = '\0';
        n = snprintf(recipe_path, sizeof(recipe_path), "%s/%s", recipe_root, recipe_name);
        if (n < 0 || (size_t)n >= sizeof(recipe_path) ||
            lstat(recipe_path, &recipe_stat) != 0 || S_ISLNK(recipe_stat.st_mode) ||
            !S_ISREG(recipe_stat.st_mode) || recipe_stat.st_size <= 0 ||
            (uint64_t)recipe_stat.st_size > PORT_ZW_PROVIDER_METADATA_CAPACITY) {
            unlink(marker_path);
            continue;
        }
        recipe_text = (char *)malloc((size_t)recipe_stat.st_size);
        recipe = (PortZwRecipe *)malloc(sizeof(*recipe));
        if (recipe_text == NULL || recipe == NULL) goto pending_done;
        fp = fopen(recipe_path, "rb");
        if (fp == NULL) goto pending_done;
        got = fread(recipe_text, 1u, (size_t)recipe_stat.st_size, fp);
        {
            int failed = ferror(fp);
            if (fclose(fp) != 0) failed = 1;
            fp = NULL;
            if (failed || got != (size_t)recipe_stat.st_size) goto pending_done;
        }
        if (!PortZwRecipe_Parse(recipe_text, got, recipe)) goto pending_done;
        {
            const char *name = PortZwRecipe_Get(recipe, "name");
            if (name == NULL || name[0] == '\0') {
                size_t base_len = strlen(recipe_name);
                if (base_len >= sizeof(display_fallback)) base_len = sizeof(display_fallback) - 1u;
                memcpy(display_fallback, recipe_name, base_len);
                display_fallback[base_len] = '\0';
                name = display_fallback;
            }
            success = runtime_install_recipe_package_from_android(recipe,
                package_id, name, NULL, NULL, 0);
        }
pending_done:
        if (fp != NULL) fclose(fp);
        free(recipe_text);
        free(recipe);
        {
            size_t base_len = strlen(recipe_name);
            if (base_len + 10u < sizeof(status_name)) {
                memcpy(status_name, recipe_name, base_len);
                if (success) {
                    memcpy(status_name + base_len, ".installed", 11u);
                    (void)runtime_write_file(recipe_root, status_name,
                                             package_id, strlen(package_id));
                    status_name[base_len] = '\0';
                    (void)snprintf(status_name, sizeof(status_name), "%s.failed", recipe_name);
                    (void)snprintf(recipe_path, sizeof(recipe_path), "%s/%s",
                                   recipe_root, status_name);
                    unlink(recipe_path);
                } else {
                    memcpy(status_name + base_len, ".failed", 8u);
                    (void)runtime_write_file(recipe_root, status_name, "failed", 6u);
                    (void)snprintf(status_name, sizeof(status_name), "%s.installed",
                                   recipe_name);
                    (void)snprintf(recipe_path, sizeof(recipe_path), "%s/%s",
                                   recipe_root, status_name);
                    unlink(recipe_path);
                }
            }
        }
        unlink(marker_path);
        processed = success ? 1 : -1;
        break; /* one potentially expensive native build per character-select entry */
    }
    for (i = 0; i < count; ++i) free(entries[i]);
    free(entries);
    return processed;
}
