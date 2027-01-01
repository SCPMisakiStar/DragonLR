#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "plat_zw_runtime.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int gFileGetSizeCalls;
static int gFileLoadSyncCalls;
static int gHeapFreeCalls;

int Port_FilePath(int partition_id, int file_id, const char *filename,
                  char *out, int out_capacity) {
    (void)partition_id; (void)file_id; (void)filename; (void)out; (void)out_capacity;
    return 0;
}
int File_GetSize(int file_id) {
    (void)file_id;
    ++gFileGetSizeCalls;
    return 2048;
}
void *File_LoadSync(int file_id, void *buffer, int unused) {
    (void)file_id; (void)buffer; (void)unused;
    ++gFileLoadSyncCalls;
    return calloc(1u, 2048u);
}
void Heap_Free(void *buffer) {
    ++gHeapFreeCalls;
    free(buffer);
}

typedef struct ProviderFixture { int unused; } ProviderFixture;
static int fixture_resolve_roster(void *context, const char *name, int *fighter_id) {
    (void)context;
    if (name == NULL || fighter_id == NULL || strcmp(name, "Goku") != 0) return 0;
    *fighter_id = 0;
    return 1;
}
static int fixture_stock_file(void *context, int fighter_id, uint32_t kind,
                              char *path, size_t capacity) {
    int n;
    (void)context;
    if (fighter_id != 0 || kind != 1u || path == NULL) return 0;
    n = snprintf(path, capacity, "@afs:1502");
    return n > 0 && (size_t)n < capacity ? 1 : 0;
}

static int expect_reject_mod_role(const char *text) {
    PortZwRecipe recipe;
    PortZwProvider provider;
    PortZwRuntimeResourceSet resources;
    PortZwTextureRemap remap;
    memset(&recipe, 0, sizeof(recipe));
    memset(&provider, 0, sizeof(provider));
    memset(&resources, 0, sizeof(resources));
    memset(&remap, 0, sizeof(remap));
    resources.model_pak = (void *)(uintptr_t)0x3333u;
    resources.model_size = 0x4444u;
    provider.resolve_roster = fixture_resolve_roster;
    provider.stock_file = fixture_stock_file;
    CHECK(PortZwRecipe_Parse(text, strlen(text), &recipe));
    CHECK(!PortZwRuntime_BuildResourceSetFromProvider(&recipe, &provider,
          NULL, &remap, &resources));
    CHECK(resources.model_pak == (void *)(uintptr_t)0x3333u);
    CHECK(resources.model_size == 0x4444u);
    return 0;
}

typedef struct LoaderFixture {
    int status;
    int calls;
} LoaderFixture;

static int fixture_load(void *context, const PortZwRecipeDonorIdentity *identity,
                        const void **pak_bytes, size_t *pak_size) {
    LoaderFixture *fixture = (LoaderFixture *)context;
    ++fixture->calls;
    if (identity == NULL || pak_bytes == NULL || pak_size == NULL) return -1;
    *pak_bytes = NULL;
    *pak_size = 0u;
    return fixture->status;
}

int main(void) {
    static const char recipe_text[] = "name=Runtime test\nbody=Goku, costume 2\n";
    PortZwRecipe recipe;
    PortZwTextureRemap remap, remap_before;
    LoaderFixture fixture;
    void *output = (void *)(uintptr_t)0x1234u;
    size_t output_size = 0x5678u;
    memset(&recipe, 0, sizeof(recipe));
    CHECK(PortZwRecipe_Parse(recipe_text, sizeof(recipe_text) - 1u, &recipe));
    memset(&remap, 0x5a, sizeof(remap));
    remap_before = remap;
    fixture.status = 0;
    fixture.calls = 0;
    CHECK(!PortZwRuntime_BuildRecipeModel(&recipe, fixture_load, &fixture,
                                           &remap, &output, &output_size));
    CHECK(fixture.calls == 1);
    CHECK(output == (void *)(uintptr_t)0x1234u && output_size == 0x5678u);
    CHECK(memcmp(&remap, &remap_before, sizeof(remap)) == 0);

    fixture.status = 2; /* only exact callback status 1 is success */
    fixture.calls = 0;
    CHECK(!PortZwRuntime_BuildRecipeModel(&recipe, fixture_load, &fixture,
                                           &remap, &output, &output_size));
    CHECK(fixture.calls == 1);
    CHECK(output == (void *)(uintptr_t)0x1234u && output_size == 0x5678u);
    CHECK(memcmp(&remap, &remap_before, sizeof(remap)) == 0);
    CHECK(!PortZwRuntime_BuildRecipeModel(&recipe, NULL, NULL,
                                           &remap, &output, &output_size));
    {
        uint32_t runtime_id = 0xabcdef01u;
        int moves_id = 0x12345678;
        CHECK(!PortZwRuntime_InstallRecipePackageFromAndroid(&recipe,
              "../invalid-package", "Invalid", NULL, &runtime_id));
        CHECK(runtime_id == 0xabcdef01u);
        CHECK(!PortZwRuntime_InstallRecipePackageFromAndroidEx(&recipe,
              "../invalid-package", "Invalid", NULL, &runtime_id, &moves_id));
        CHECK(runtime_id == 0xabcdef01u && moves_id == 0x12345678);
    }
    {
        PortZwProvider provider;
        memset(&provider, 0, sizeof(provider));
        provider.resolve_roster = fixture_resolve_roster;
        provider.stock_file = fixture_stock_file;
        gFileGetSizeCalls = 0;
        gFileLoadSyncCalls = 0;
        gHeapFreeCalls = 0;
        CHECK(!PortZwRuntime_BuildRecipeModelFromProvider(&recipe, &provider,
              NULL, &remap, &output, &output_size));
        CHECK(gFileGetSizeCalls == 1 && gFileLoadSyncCalls == 1 &&
              gHeapFreeCalls == 1);
        CHECK(output == (void *)(uintptr_t)0x1234u && output_size == 0x5678u);
        CHECK(memcmp(&remap, &remap_before, sizeof(remap)) == 0);
    }
    CHECK(expect_reject_mod_role("name=bad moves\nbody=Goku\nmoves=mod/Other\n") == 0);
    CHECK(expect_reject_mod_role("name=bad voice\nbody=Goku\nvoice=mod/Other\n") == 0);
    CHECK(expect_reject_mod_role("name=bad style\nbody=Goku\nstyle=mod/Other\n") == 0);
    {
        PortZwRuntimeResourceSet resources;
        PortZwProvider provider;
        memset(&resources, 0, sizeof(resources));
        resources.model_pak = (void *)(uintptr_t)0x1111u;
        resources.model_size = 0x2222u;
        memset(&provider, 0, sizeof(provider));
        provider.resolve_roster = fixture_resolve_roster;
        provider.stock_file = fixture_stock_file;
        CHECK(!PortZwRuntime_BuildResourceSetFromProvider(&recipe, &provider,
              NULL, &remap, &resources));
        CHECK(resources.model_pak == (void *)(uintptr_t)0x1111u);
        CHECK(resources.model_size == 0x2222u);
        memset(&resources, 0, sizeof(resources));
        resources.model_pak = malloc(8u);
        resources.moves_animation_pak = malloc(8u);
        resources.effects_pak = malloc(8u);
        resources.stance_animation_pak = malloc(8u);
        resources.voice_model_pak = malloc(8u);
        resources.style_model_pak = malloc(8u);
        resources.portrait_cdbt = malloc(8u);
        resources.side_data[0] = malloc(8u);
        resources.side_data[1] = malloc(8u);
        CHECK(resources.model_pak != NULL && resources.moves_animation_pak != NULL &&
              resources.effects_pak != NULL && resources.stance_animation_pak != NULL &&
              resources.voice_model_pak != NULL && resources.style_model_pak != NULL &&
              resources.portrait_cdbt != NULL && resources.side_data[0] != NULL &&
              resources.side_data[1] != NULL);
        PortZwRuntime_FreeResourceSet(&resources);
        CHECK(resources.model_pak == NULL && resources.moves_animation_pak == NULL &&
              resources.effects_pak == NULL && resources.stance_animation_pak == NULL &&
              resources.voice_model_pak == NULL && resources.style_model_pak == NULL &&
              resources.portrait_cdbt == NULL && resources.side_data[0] == NULL &&
              resources.side_data[1] == NULL && resources.model_size == 0u);
    }
    puts("Z Warriors runtime composition transaction tests passed.");
    return 0;
}
