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

static int resolve_typed_model(const PortZwRecipeDonorIdentity *donor,
                                 const PortZwModelInfo **model, void *context) {
    (void)context;
    if (donor == NULL || model == NULL) return 0;
    if (donor->kind == PORT_ZW_RECIPE_DONOR_MOD_FOLDER &&
        strcmp(donor->name, "My Custom Fighter") == 0 && donor->costume == 2u) {
        *model = &gModels[0];
        return 1;
    }
    if (donor->kind == PORT_ZW_RECIPE_DONOR_ROSTER &&
        strcmp(donor->name, "Goku") == 0 && donor->costume == 3u) {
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
        {"Raditz", 1u, &overlay_model},
        {"Goku", 0u, &body_model}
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
            CHECK(core.body[0] != 0);
            /* Resolved names live in the output structure, not temporary parser buffers. */
            CHECK(strcmp(core.moves, "Goku") == 0); /* moves defaults to body */
            CHECK(core.effects == core.moves && core.voice == core.moves);
            CHECK(core.stance == core.body);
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
    
    {
        PortZwRecipeDonorIdentity identity;
        CHECK(PortZwRecipe_ParseDonorIdentity("Goku, costume 3", &identity));
        CHECK(identity.kind == PORT_ZW_RECIPE_DONOR_ROSTER);
        CHECK(strcmp(identity.name, "Goku") == 0 && identity.costume == 3u);
        CHECK(PortZwRecipe_ParseDonorIdentity("mod/My Custom Fighter, costume 2", &identity));
        CHECK(identity.kind == PORT_ZW_RECIPE_DONOR_MOD_FOLDER);
        CHECK(strcmp(identity.name, "My Custom Fighter") == 0 && identity.costume == 2u);
        CHECK(PortZwRecipe_ParseDonorIdentity("MOD/CasePreserved", &identity));
        CHECK(identity.kind == PORT_ZW_RECIPE_DONOR_MOD_FOLDER);
        CHECK(strcmp(identity.name, "CasePreserved") == 0 && identity.costume == 0u);
        CHECK(!PortZwRecipe_ParseDonorIdentity("mod/../escape", &identity));
        CHECK(!PortZwRecipe_ParseDonorIdentity("mod/a\\\\b", &identity));
        CHECK(!PortZwRecipe_ParseDonorIdentity("mod/", &identity));
    }

    CHECK(PortZwRecipe_Set(&recipe, "body", "Goku"));
        CHECK(PortZwRecipe_Set(&recipe, "hair", "Trunks:2"));
        CHECK(PortZwRecipe_Set(&recipe, "+hair", "Future Trunks"));
        CHECK(strcmp(PortZwRecipe_GetPartDonor(&recipe, 0u, 0), "Trunks:2") == 0);
        CHECK(strcmp(PortZwRecipe_GetPartDonor(&recipe, 0u, 1), "Future Trunks") == 0);
        CHECK(PortZwRecipe_GetPartDonor(&recipe, 12u, 0) == NULL);
        CHECK(PortZwRecipe_Set(&recipe, "head", "mod/My Custom Fighter, costume 2"));
        CHECK(PortZwRecipe_Set(&recipe, "+head", "Goku, costume 3"));
        {
            PortZwComposeDonor typed[PORT_ZW_SLOT_COUNT];
            CHECK(PortZwRecipe_ResolveDonorsTyped(&recipe, resolve_typed_model, NULL, typed));
            CHECK(typed[PORT_ZW_SLOT_HEAD].selected == 1);
            CHECK(typed[PORT_ZW_SLOT_HEAD].model == &gModels[0]);
            CHECK(typed[PORT_ZW_SLOT_HEAD].layer_selected == 1);
            CHECK(typed[PORT_ZW_SLOT_HEAD].layer_model == &gModels[1]);
            CHECK(PortZwRecipe_Set(&recipe, "head", "none"));
            CHECK(PortZwRecipe_ResolveDonorsTyped(&recipe, resolve_typed_model, NULL, typed));
            CHECK(typed[PORT_ZW_SLOT_HEAD].empty == 1 &&
                  typed[PORT_ZW_SLOT_HEAD].selected == 0);
            CHECK(PortZwRecipe_Set(&recipe, "head", "mod/unknown"));
            memset(typed, 0x5a, sizeof(typed));
            CHECK(!PortZwRecipe_ResolveDonorsTyped(&recipe, resolve_typed_model, NULL, typed));
            CHECK(((const unsigned char *)typed)[0] == 0x5a);
            CHECK(PortZwRecipe_Remove(&recipe, "head"));
        }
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
    CHECK(PortZwRecipe_Set(&reparsed, "hair", "vegeta"));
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
    /* Legacy torso/arms/legs keys expand to their original multi-slot groups; none removes a slot. */
    CHECK(PortZwRecipe_Set(&reparsed, "torso", "Vegeta"));
    CHECK(PortZwRecipe_Set(&reparsed, "arms", "Raditz, costume 1"));
    CHECK(PortZwRecipe_Set(&reparsed, "+legs", "NONE"));
    CHECK(PortZwRecipe_Set(&reparsed, "hands", "none"));
    CHECK(PortZwRecipe_BuildDonors(&reparsed, catalogue,
                                   sizeof(catalogue) / sizeof(catalogue[0]),
                                   &resolved_body, &resolved_costume, donors));
    CHECK(donors[PORT_ZW_SLOT_CHEST].selected == 1 &&
          donors[PORT_ZW_SLOT_CHEST].model == &hair_model);
    CHECK(donors[PORT_ZW_SLOT_WAIST].selected == 1 &&
          donors[PORT_ZW_SLOT_WAIST].model == &hair_model);
    CHECK(donors[PORT_ZW_SLOT_UPPER_ARMS].selected == 1 &&
          donors[PORT_ZW_SLOT_UPPER_ARMS].model == &overlay_model);
    CHECK(donors[PORT_ZW_SLOT_FOREARMS].selected == 1 &&
          donors[PORT_ZW_SLOT_FOREARMS].model == &overlay_model);
    CHECK(donors[PORT_ZW_SLOT_HANDS].empty == 1 &&
          donors[PORT_ZW_SLOT_HANDS].selected == 0);
    CHECK(donors[PORT_ZW_SLOT_HIPS].layer_empty == 1 &&
          donors[PORT_ZW_SLOT_HIPS].layer_selected == 0);
    CHECK(donors[PORT_ZW_SLOT_SHINS].layer_empty == 1 &&
          donors[PORT_ZW_SLOT_FEET].layer_empty == 1);
    {
        PortZwComposeExtraLayer extra[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT];
        CHECK(PortZwRecipe_Set(&reparsed, "extra1", " Hair :Raditz, costume 1"));
        CHECK(PortZwRecipe_Set(&reparsed, "extra2", "tail:Goku"));
        CHECK(PortZwRecipe_Set(&reparsed, "extra4", " ACCESSORIES , Vegeta"));
        CHECK(PortZwRecipe_BuildExtraLayers(&reparsed, catalogue,
                                            sizeof(catalogue) / sizeof(catalogue[0]), extra));
        CHECK(extra[0].selected == 1 && extra[0].model == &overlay_model);
        CHECK(extra[0].slot == PORT_ZW_SLOT_HAIR && extra[0].tail == 0);
        CHECK(extra[1].selected == 1 && extra[1].model == &body_model);
        CHECK(extra[1].slot == PORT_ZW_SLOT_EXTRAS && extra[1].tail == 1);
        CHECK(extra[2].selected == 0);
        CHECK(extra[3].selected == 1 && extra[3].model == &hair_model);
        CHECK(extra[3].slot == PORT_ZW_SLOT_EXTRAS && extra[3].tail == 0);
        memset(extra, 0x5a, sizeof(extra));
        CHECK(PortZwRecipe_Set(&reparsed, "extra3", "unknown:Goku"));
        CHECK(!PortZwRecipe_BuildExtraLayers(&reparsed, catalogue,
                                             sizeof(catalogue) / sizeof(catalogue[0]), extra));
        CHECK(((const unsigned char *)extra)[0] == 0x5a);
        CHECK(PortZwRecipe_Remove(&reparsed, "extra3"));
        CHECK(PortZwRecipe_Set(&reparsed, "extra3", "tail:mod/My Custom Fighter, costume 2"));
        CHECK(PortZwRecipe_BuildExtraLayersTyped(&reparsed, resolve_typed_model, NULL, extra));
        CHECK(extra[2].selected == 1 && extra[2].model == &gModels[0]);
        CHECK(extra[2].slot == PORT_ZW_SLOT_EXTRAS && extra[2].tail == 1);
        memset(extra, 0x5a, sizeof(extra));
        CHECK(PortZwRecipe_Set(&reparsed, "extra3", "tail:mod/missing"));
        CHECK(!PortZwRecipe_BuildExtraLayersTyped(&reparsed, resolve_typed_model, NULL, extra));
        CHECK(((const unsigned char *)extra)[0] == 0x5a);
        CHECK(PortZwRecipe_Remove(&reparsed, "extra3"));
    }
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
