#include <stdio.h>
#include <string.h>
#include "plat_zw_recipe.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

int main(void) {
    static const char input[] =
        "# Z Warriors recipe\r\n"
        "name=Old name\n"
        "body=Goku, costume 2\n"
        "future_option=keep this value\n"
        "name=New name\n"
        "ignored line without equals\n";
    PortZwRecipe recipe, reparsed;
    char output[4096];
    size_t output_size = 0u;

    memset(&recipe, 0, sizeof(recipe));
    CHECK(PortZwRecipe_Parse(input, sizeof(input) - 1u, &recipe));
    CHECK(strcmp(PortZwRecipe_Get(&recipe, "name"), "New name") == 0);
    CHECK(strcmp(PortZwRecipe_Get(&recipe, "body"), "Goku, costume 2") == 0);
    CHECK(strcmp(PortZwRecipe_Get(&recipe, "future_option"), "keep this value") == 0);
    CHECK(PortZwRecipe_Set(&recipe, "body", "Vegeta, costume 1"));
    CHECK(PortZwRecipe_Set(&recipe, "new_option", "1,2,3"));
    CHECK(PortZwRecipe_Remove(&recipe, "name"));
    CHECK(PortZwRecipe_Get(&recipe, "name") == NULL);
    CHECK(PortZwRecipe_Write(&recipe, output, sizeof(output), &output_size));
    CHECK(output_size == strlen(output));
    CHECK(PortZwRecipe_Parse(output, output_size, &reparsed));
    CHECK(strcmp(PortZwRecipe_Get(&reparsed, "body"), "Vegeta, costume 1") == 0);
    CHECK(strcmp(PortZwRecipe_Get(&reparsed, "future_option"), "keep this value") == 0);
    CHECK(strcmp(PortZwRecipe_Get(&reparsed, "new_option"), "1,2,3") == 0);
    CHECK(PortZwRecipe_Get(&reparsed, "name") == NULL);
    CHECK(!PortZwRecipe_Set(&reparsed, "bad=key", "x"));
    CHECK(!PortZwRecipe_Set(&reparsed, "valid", "line\nbreak"));
    CHECK(!PortZwRecipe_Write(&reparsed, output, 1u, &output_size));
    puts("Z Warriors recipe tests passed.");
    return 0;
}
