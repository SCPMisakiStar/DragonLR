#include <stdio.h>
#include <string.h>
#include "plat_zw_recipe.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static PortZwModelInfo gModels[2];

static int resolve_model(const char *donor, const PortZwModelInfo **model, void *context) {
    (void)context;
    if (strcmp(donor, "Trunks:2") == 0) {
        *model = &gModels[0];
        return 1;
    }
    if (strcmp(donor, "Future Trunks") == 0) {
        *model = &gModels[1];
        return 1;
    }
    return 0;
}

int main(void) {
    static const PortZwModelInfo body_model = {0};
    static const PortZwModelInfo hair_model = {0};
    static const PortZwModelInfo overlay_model = {0};
    static const PortZwRecipeModelBinding catalogue[] = {
        {"Goku", 2u, &body_model},
        {"Vegeta", 0u, &hair_model},
        {"Raditz", 1u, &overlay_model}
    };
    const PortZwModelInfo *resolved_body = NULL;
    uint32_t resolved_costume = 0u;
    PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT];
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
    {
        const char *missing = NULL;
        CHECK(PortZwRecipe_ValidateCore(&recipe, &missing));
        CHECK(missing == NULL);
        {
            PortZwRecipeCore core;
            CHECK(PortZwRecipe_ResolveCore(&recipe, &core, &missing));
            CHECK(strcmp(core.body, "Goku") == 0);
            CHECK(strcmp(core.moves, "Goku") == 0);
            CHECK(core.effects == core.moves);
            CHECK(core.voice == core.moves);
            CHECK(core.stance == core.body);
            CHECK(core.style == NULL);
            CHECK(PortZwRecipe_Set(&recipe, "effects", "Piccolo"));
            CHECK(PortZwRecipe_Set(&recipe, "voice", "Gohan"));
            CHECK(PortZwRecipe_Set(&recipe, "stance", "Vegeta"));
            CHECK(PortZwRecipe_ResolveCore(&recipe, &core, &missing));
            CHECK(strcmp(core.effects, "Piccolo") == 0);
            CHECK(strcmp(core.voice, "Gohan") == 0);
            CHECK(strcmp(core.stance, "Vegeta") == 0);
        }
        CHECK(PortZwRecipe_Remove(&recipe, "body"));
        CHECK(!PortZwRecipe_ValidateCore(&recipe, &missing));
        CHECK(missing != NULL && strcmp(missing, "body") == 0);
        CHECK(PortZwRecipe_Set(&recipe, "body", "Goku"));
        CHECK(PortZwRecipe_Set(&recipe, "hair", "Trunks:2"));
        CHECK(PortZwRecipe_Set(&recipe, "+hair", "Future Trunks"));
        CHECK(strcmp(PortZwRecipe_GetPartDonor(&recipe, 0u, 0), "Trunks:2") == 0);
        CHECK(strcmp(PortZwRecipe_GetPartDonor(&recipe, 0u, 1), "Future Trunks") == 0);
        CHECK(PortZwRecipe_GetPartDonor(&recipe, 12u, 0) == NULL);
        {
            PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT];
            CHECK(PortZwRecipe_ResolveDonors(&recipe, resolve_model, NULL, donors));
            CHECK(donors[PORT_ZW_SLOT_HAIR].selected == 1);
            CHECK(donors[PORT_ZW_SLOT_HAIR].model == &gModels[0]);
            CHECK(donors[PORT_ZW_SLOT_HAIR].layer_selected == 1);
            CHECK(donors[PORT_ZW_SLOT_HAIR].layer_model == &gModels[1]);
            CHECK(donors[PORT_ZW_SLOT_HEAD].selected == 0);
            memset(donors, 0x5a, sizeof(donors));
            CHECK(PortZwRecipe_Set(&recipe, "head", "missing donor"));
            CHECK(!PortZwRecipe_ResolveDonors(&recipe, resolve_model, NULL, donors));
            CHECK(((const unsigned char *)donors)[0] == 0x5a);
            CHECK(PortZwRecipe_Remove(&recipe, "head"));
        }
    }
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
    CHECK(PortZwRecipe_Set(&reparsed, "body", "Goku, costume 2"));
    CHECK(PortZwRecipe_Set(&reparsed, "hair", "Vegeta"));
    CHECK(PortZwRecipe_Set(&reparsed, "+hair", "Raditz, costume 1"));
    CHECK(PortZwRecipe_BuildDonors(&reparsed, catalogue,
                                   sizeof(catalogue) / sizeof(catalogue[0]),
                                   &resolved_body, &resolved_costume, donors));
    CHECK(resolved_body == &body_model && resolved_costume == 2u);
    CHECK(donors[PORT_ZW_SLOT_HAIR].selected == 1);
    CHECK(donors[PORT_ZW_SLOT_HAIR].model == &hair_model);
    CHECK(donors[PORT_ZW_SLOT_HAIR].layer_selected == 1);
    CHECK(donors[PORT_ZW_SLOT_HAIR].layer_model == &overlay_model);
    CHECK(donors[PORT_ZW_SLOT_HEAD].selected == 0);
    CHECK(donors[PORT_ZW_SLOT_HEAD].layer_selected == 0);
    CHECK(PortZwRecipe_Set(&reparsed, "body", "Missing fighter"));
    CHECK(!PortZwRecipe_BuildDonors(&reparsed, catalogue,
                                    sizeof(catalogue) / sizeof(catalogue[0]),
                                    &resolved_body, &resolved_costume, donors));
    CHECK(resolved_body == &body_model && resolved_costume == 2u);
    CHECK(donors[PORT_ZW_SLOT_HAIR].model == &hair_model);
    CHECK(!PortZwRecipe_Set(&reparsed, "bad=key", "x"));
    CHECK(!PortZwRecipe_Set(&reparsed, "valid", "line\nbreak"));
    CHECK(!PortZwRecipe_Write(&reparsed, output, 1u, &output_size));
    puts("Z Warriors recipe tests passed.");
    return 0;
}
