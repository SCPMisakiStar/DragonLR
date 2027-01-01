#include <stdio.h>
#include <string.h>

#include "plat_zw_runtime.h"

/* The provider's stock-archive adapter calls the engine file resolver. Runtime
   host tests deliberately have no game archive, so this stub reports missing. */
int Port_FilePath(int partition_id, int file_id, const char *filename,
                  char *out, int out_capacity) {
    (void)partition_id; (void)file_id; (void)filename; (void)out; (void)out_capacity;
    return 0;
}

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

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
    puts("Z Warriors runtime composition transaction tests passed.");
    return 0;
}
