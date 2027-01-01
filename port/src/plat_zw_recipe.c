#include "plat_zw_recipe.h"

#include <string.h>

static int recipe_parse_fighter(const char *value, char *name, size_t capacity,
                                uint32_t *costume);

static int recipe_key_valid(const char *key) {
    size_t n;
    if (key == NULL || key[0] == '\0') return 0;
    n = strlen(key);
    if (n >= PORT_ZW_RECIPE_KEY_CAPACITY) return 0;
    return strchr(key, '=') == NULL && strchr(key, '\n') == NULL && strchr(key, '\r') == NULL;
}

static int recipe_value_valid(const char *value) {
    size_t n;
    if (value == NULL) return 0;
    n = strlen(value);
    if (n >= PORT_ZW_RECIPE_VALUE_CAPACITY) return 0;
    return strchr(value, '\n') == NULL && strchr(value, '\r') == NULL;
}

static int recipe_space(char c) {
    return c == ' ' || c == '\t';
}

static int recipe_valid(const PortZwRecipe *recipe) {
    uint32_t i;
    if (recipe == NULL || recipe->entry_count > PORT_ZW_RECIPE_MAX_ENTRIES) return 0;
    for (i = 0u; i < recipe->entry_count; ++i) {
        const PortZwRecipeEntry *entry = &recipe->entries[i];
        if (memchr(entry->key, '\0', sizeof(entry->key)) == NULL ||
            memchr(entry->value, '\0', sizeof(entry->value)) == NULL ||
            !recipe_key_valid(entry->key) || !recipe_value_valid(entry->value)) return 0;
    }
    return 1;
}

int PortZwRecipe_Parse(const void *text, size_t size, PortZwRecipe *out) {
    const char *bytes = (const char *)text;
    PortZwRecipe parsed;
    size_t at = 0u;

    if (out == NULL || (size != 0u && bytes == NULL)) return 0;
    memset(&parsed, 0, sizeof(parsed));

    while (at < size) {
        size_t end = at, split, key_start, key_end, value_start, value_end;
        PortZwRecipeEntry *entry;

        while (end < size && bytes[end] != '\n') {
            if (bytes[end] == '\0') return 0;
            ++end;
        }
        split = at;
        while (split < end && recipe_space(bytes[split])) ++split;
        if (split == end || bytes[split] == '#') {
            at = end < size ? end + 1u : end;
            continue;
        }
        {
            size_t i;
            for (i = split; i < end && bytes[i] != '='; ++i) {
            }
            if (i == end) {
                at = end < size ? end + 1u : end;
                continue;
            }
            key_start = split;
            key_end = i;
            while (key_end > key_start && recipe_space(bytes[key_end - 1u])) --key_end;
            value_start = i + 1u;
            while (value_start < end && recipe_space(bytes[value_start])) ++value_start;
            value_end = end;
            while (value_end > value_start &&
                   (recipe_space(bytes[value_end - 1u]) || bytes[value_end - 1u] == '\r')) --value_end;
        }
        if (key_end == key_start ||
            key_end - key_start >= PORT_ZW_RECIPE_KEY_CAPACITY ||
            value_end - value_start >= PORT_ZW_RECIPE_VALUE_CAPACITY ||
            parsed.entry_count >= PORT_ZW_RECIPE_MAX_ENTRIES) return 0;

        entry = &parsed.entries[parsed.entry_count++];
        memcpy(entry->key, bytes + key_start, key_end - key_start);
        entry->key[key_end - key_start] = '\0';
        memcpy(entry->value, bytes + value_start, value_end - value_start);
        entry->value[value_end - value_start] = '\0';
        if (!recipe_key_valid(entry->key) || !recipe_value_valid(entry->value)) return 0;
        at = end < size ? end + 1u : end;
    }

    *out = parsed;
    return 1;
}

const char *PortZwRecipe_Get(const PortZwRecipe *recipe, const char *key) {
    uint32_t i;
    if (!recipe_valid(recipe) || !recipe_key_valid(key)) return NULL;
    for (i = recipe->entry_count; i > 0u; --i) {
        if (strcmp(recipe->entries[i - 1u].key, key) == 0) {
            return recipe->entries[i - 1u].value;
        }
    }
    return NULL;
}

int PortZwRecipe_ResolveCore(const PortZwRecipe *recipe, PortZwRecipeCore *out,
                             const char **missing_key) {
    PortZwRecipeCore resolved;
    const char *body_value, *moves_value;
    uint32_t ignored_costume;
    if (out == NULL || !PortZwRecipe_ValidateCore(recipe, missing_key)) return 0;
    memset(&resolved, 0, sizeof(resolved));
    body_value = PortZwRecipe_Get(recipe, "body");
    moves_value = PortZwRecipe_Get(recipe, "moves");
    if (!recipe_parse_fighter(body_value, resolved.body, sizeof(resolved.body),
                              &ignored_costume)) return 0;
    if (moves_value == NULL || moves_value[0] == '\0') {
        memcpy(resolved.moves, resolved.body, strlen(resolved.body) + 1u);
    } else {
        size_t moves_size = strlen(moves_value);
        if (moves_size >= sizeof(resolved.moves)) return 0;
        memcpy(resolved.moves, moves_value, moves_size + 1u);
    }
    resolved.effects = PortZwRecipe_Get(recipe, "effects");
    resolved.voice = PortZwRecipe_Get(recipe, "voice");
    resolved.stance = PortZwRecipe_Get(recipe, "stance");
    resolved.style = PortZwRecipe_Get(recipe, "style");
    if (resolved.effects == NULL || resolved.effects[0] == '\0') resolved.effects = NULL;
    if (resolved.voice == NULL || resolved.voice[0] == '\0') resolved.voice = NULL;
    if (resolved.stance == NULL || resolved.stance[0] == '\0') resolved.stance = NULL;
    *out = resolved;
    if (out->effects == NULL) out->effects = out->moves;
    if (out->voice == NULL) out->voice = out->moves;
    if (out->stance == NULL) out->stance = out->body;
    return 1;
}

const char *PortZwRecipe_GetPartDonor(const PortZwRecipe *recipe, uint32_t slot, int layer) {
    static const char *const keys[12] = {
        "hair", "head", "face", "chest", "waist", "upperarms",
        "forearms", "hands", "hips", "shins", "feet", "accessories"
    };
    char key[PORT_ZW_RECIPE_KEY_CAPACITY];
    size_t n;
    if (!recipe_valid(recipe) || slot >= 12u || (layer != 0 && layer != 1)) return NULL;
    n = strlen(keys[slot]);
    if (n + (layer ? 1u : 0u) >= sizeof(key)) return NULL;
    if (layer) key[0] = '+';
    memcpy(key + (layer ? 1u : 0u), keys[slot], n + 1u);
    return PortZwRecipe_Get(recipe, key);
}

int PortZwRecipe_ResolveDonors(const PortZwRecipe *recipe, PortZwRecipeModelResolver resolver,
                               void *context, PortZwComposeDonor out[PORT_ZW_SLOT_COUNT]) {
    PortZwComposeDonor resolved[PORT_ZW_SLOT_COUNT];
    uint32_t slot;
    if (!recipe_valid(recipe) || resolver == NULL || out == NULL) return 0;
    memset(resolved, 0, sizeof(resolved));
    for (slot = 0u; slot < PORT_ZW_SLOT_COUNT; ++slot) {
        const char *primary = PortZwRecipe_GetPartDonor(recipe, slot, 0);
        const char *layer = PortZwRecipe_GetPartDonor(recipe, slot, 1);
        if (primary != NULL && primary[0] != '\0') {
            if (!resolver(primary, &resolved[slot].model, context) ||
                resolved[slot].model == NULL) return 0;
            resolved[slot].selected = 1;
        }
        if (layer != NULL && layer[0] != '\0') {
            if (!resolver(layer, &resolved[slot].layer_model, context) ||
                resolved[slot].layer_model == NULL) return 0;
            resolved[slot].layer_selected = 1;
        }
    }
    memcpy(out, resolved, sizeof(resolved));
    return 1;
}

int PortZwRecipe_ValidateCore(const PortZwRecipe *recipe, const char **missing_key) {
    const char *value;
    if (missing_key != NULL) *missing_key = NULL;
    if (!recipe_valid(recipe)) return 0;
    value = PortZwRecipe_Get(recipe, "body");
    if (value == NULL || value[0] == '\0') {
        if (missing_key != NULL) *missing_key = "body";
        return 0;
    }
    return 1;
}

int PortZwRecipe_Set(PortZwRecipe *recipe, const char *key, const char *value) {
    uint32_t i;
    PortZwRecipeEntry *entry = NULL;
    if (!recipe_valid(recipe) || !recipe_key_valid(key) || !recipe_value_valid(value)) return 0;
    for (i = recipe->entry_count; i > 0u; --i) {
        if (strcmp(recipe->entries[i - 1u].key, key) == 0) {
            entry = &recipe->entries[i - 1u];
            break;
        }
    }
    if (entry == NULL) {
        if (recipe->entry_count >= PORT_ZW_RECIPE_MAX_ENTRIES) return 0;
        entry = &recipe->entries[recipe->entry_count++];
        memmove(entry->key, key, strlen(key) + 1u);
    }
    memmove(entry->value, value, strlen(value) + 1u);
    return 1;
}

int PortZwRecipe_Remove(PortZwRecipe *recipe, const char *key) {
    uint32_t read, write = 0u;
    if (!recipe_valid(recipe) || !recipe_key_valid(key)) return 0;
    for (read = 0u; read < recipe->entry_count; ++read) {
        if (strcmp(recipe->entries[read].key, key) != 0) {
            if (write != read) recipe->entries[write] = recipe->entries[read];
            ++write;
        }
    }
    if (write < recipe->entry_count) {
        memset(&recipe->entries[write], 0,
               (recipe->entry_count - write) * sizeof(recipe->entries[0]));
    }
    recipe->entry_count = write;
    return 1;
}

int PortZwRecipe_Write(const PortZwRecipe *recipe, char *out, size_t capacity, size_t *out_size) {
    size_t needed = 0u, at = 0u;
    uint32_t i;
    if (out_size == NULL) return 0;
    *out_size = 0u;
    if (!recipe_valid(recipe) || out == NULL || capacity == 0u) return 0;
    for (i = 0u; i < recipe->entry_count; ++i) {
        const PortZwRecipeEntry *entry = &recipe->entries[i];
        size_t key_size = strlen(entry->key), value_size = strlen(entry->value);
        if (!recipe_key_valid(entry->key) || !recipe_value_valid(entry->value) ||
            needed > (size_t)-1 - key_size - value_size - 2u) return 0;
        needed += key_size + value_size + 2u;
    }
    if (needed >= capacity) return 0;
    for (i = 0u; i < recipe->entry_count; ++i) {
        const PortZwRecipeEntry *entry = &recipe->entries[i];
        size_t key_size = strlen(entry->key), value_size = strlen(entry->value);
        memcpy(out + at, entry->key, key_size);
        at += key_size;
        out[at++] = '=';
        memcpy(out + at, entry->value, value_size);
        at += value_size;
        out[at++] = '\n';
    }
    out[at] = '\0';
    *out_size = at;
    return 1;
}

static int recipe_parse_fighter(const char *value, char *name, size_t capacity,
                                uint32_t *costume) {
    const char *comma;
    size_t n;
    uint32_t selected = 0u;
    if (value == NULL || name == NULL || capacity == 0u || costume == NULL) return 0;
    comma = strrchr(value, ',');
    n = comma != NULL ? (size_t)(comma - value) : strlen(value);
    while (n > 0u && (value[n - 1u] == ' ' || value[n - 1u] == '\t')) --n;
    while (n > 0u && (*value == ' ' || *value == '\t')) { ++value; --n; }
    if (n == 0u || n >= capacity) return 0;
    if (comma != NULL) {
        const char *p = comma + 1;
        while (*p == ' ' || *p == '\t') ++p;
        if (strncmp(p, "costume", 7u) == 0) {
            unsigned long parsed;
            p += 7;
            while (*p == ' ' || *p == '\t') ++p;
            if (*p < '1' || *p > '4') return 0;
            parsed = (unsigned long)(*p++ - '0');
            while (*p == ' ' || *p == '\t') ++p;
            if (*p != '\0') return 0;
            selected = (uint32_t)parsed;
        } else if (*p != '\0') {
            return 0;
        }
    }
    memcpy(name, value, n);
    name[n] = '\0';
    *costume = selected;
    return 1;
}


static int recipe_ascii_equal_prefix(const char *value, const char *prefix) {
    while (*prefix != '\0') {
        unsigned char a, b;
        if (*value == '\0') return 0;
        a = (unsigned char)*value++;
        b = (unsigned char)*prefix++;
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (unsigned char)(b - 'A' + 'a');
        if (a != b) return 0;
    }
    return 1;
}

int PortZwRecipe_ParseDonorIdentity(const char *value, PortZwRecipeDonorIdentity *out) {
    PortZwRecipeDonorIdentity parsed;
    char name[PORT_ZW_RECIPE_VALUE_CAPACITY];
    uint32_t costume;
    size_t i, n;
    if (value == NULL || out == NULL ||
        !recipe_parse_fighter(value, name, sizeof(name), &costume)) return 0;
    memset(&parsed, 0, sizeof(parsed));
    parsed.costume = costume;
    if (recipe_ascii_equal_prefix(name, "mod/")) {
        const char *folder = name + 4;
        n = strlen(folder);
        if (n == 0u || n >= sizeof(parsed.name) ||
            (n == 1u && folder[0] == '.') ||
            (n == 2u && folder[0] == '.' && folder[1] == '.')) return 0;
        for (i = 0u; i < n; ++i) {
            unsigned char ch = (unsigned char)folder[i];
            if (ch == '/' || ch == '\\' || ch == ':' || ch < 0x20u || ch == 0x7fu)
                return 0;
        }
        memcpy(parsed.name, folder, n + 1u);
        parsed.kind = PORT_ZW_RECIPE_DONOR_MOD_FOLDER;
    } else {
        n = strlen(name);
        if (n == 0u || n >= sizeof(parsed.name)) return 0;
        memcpy(parsed.name, name, n + 1u);
        parsed.kind = PORT_ZW_RECIPE_DONOR_ROSTER;
    }
    *out = parsed;
    return 1;
}

int PortZwRecipe_ResolveDonorsTyped(
    const PortZwRecipe *recipe, PortZwRecipeTypedModelResolver resolver,
    void *context, PortZwComposeDonor out[PORT_ZW_SLOT_COUNT]) {
    PortZwComposeDonor resolved[PORT_ZW_SLOT_COUNT];
    uint32_t slot;
    if (!recipe_valid(recipe) || resolver == NULL || out == NULL) return 0;
    memset(resolved, 0, sizeof(resolved));
    for (slot = 0u; slot < PORT_ZW_SLOT_COUNT; ++slot) {
        const char *values[2];
        uint32_t layer;
        values[0] = PortZwRecipe_GetPartDonor(recipe, slot, 0);
        values[1] = PortZwRecipe_GetPartDonor(recipe, slot, 1);
        for (layer = 0u; layer < 2u; ++layer) {
            const char *value = values[layer];
            PortZwRecipeDonorIdentity identity;
            const PortZwModelInfo *model = NULL;
            const char *p;
            if (value == NULL || value[0] == '\\0') continue;
            p = value;
            while (*p == ' ' || *p == '\\t') ++p;
            if ((p[0] == 'n' || p[0] == 'N') &&
                (p[1] == 'o' || p[1] == 'O') &&
                (p[2] == 'n' || p[2] == 'N') &&
                (p[3] == 'e' || p[3] == 'E') &&
                (p[4] == '\\0' || p[4] == ' ' || p[4] == '\\t')) {
                if (layer) resolved[slot].layer_empty = 1;
                else resolved[slot].empty = 1;
                continue;
            }
            if (!PortZwRecipe_ParseDonorIdentity(value, &identity) ||
                !resolver(&identity, &model, context) || model == NULL) return 0;
            if (layer) {
                resolved[slot].layer_model = model;
                resolved[slot].layer_selected = 1;
            } else {
                resolved[slot].model = model;
                resolved[slot].selected = 1;
            }
        }
    }
    memcpy(out, resolved, sizeof(resolved));
    return 1;
}

static int recipe_name_equal(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return *a == '\0' && *b == '\0';
}

static int recipe_name_equal_n(const char *a, size_t a_size, const char *b) {
    size_t i;
    if (strlen(b) != a_size) return 0;
    for (i = 0u; i < a_size; ++i) {
        unsigned char ca = (unsigned char)a[i];
        unsigned char cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return 1;
}

static const PortZwModelInfo *recipe_find_model(
    const char *name, uint32_t costume,
    const PortZwRecipeModelBinding *catalogue, size_t catalogue_count) {
    const PortZwModelInfo *found = NULL;
    size_t i;
    for (i = 0u; i < catalogue_count; ++i) {
        if (catalogue[i].fighter_name != NULL && catalogue[i].model != NULL &&
            catalogue[i].costume == costume &&
            recipe_name_equal(catalogue[i].fighter_name, name)) {
            if (found != NULL) return NULL; /* ambiguous catalogue */
            found = catalogue[i].model;
        }
    }
    return found;
}

static int recipe_resolve_part_value(
    const char *value, const PortZwRecipeModelBinding *catalogue, size_t catalogue_count,
    const PortZwModelInfo **out_model, int *out_empty) {
    char name[PORT_ZW_RECIPE_VALUE_CAPACITY];
    uint32_t costume;
    if (out_model == NULL || out_empty == NULL) return 0;
    *out_model = NULL;
    *out_empty = 0;
    if (value == NULL || value[0] == '\0') return 1;
    while (*value == ' ' || *value == '\t') ++value;
    if ((value[0] == 'n' || value[0] == 'N') &&
        (value[1] == 'o' || value[1] == 'O') &&
        (value[2] == 'n' || value[2] == 'N') &&
        (value[3] == 'e' || value[3] == 'E') &&
        (value[4] == '\0' || value[4] == ' ' || value[4] == '\t')) {
        *out_empty = 1;
        return 1;
    }
    if (!recipe_parse_fighter(value, name, sizeof(name), &costume)) return 0;
    *out_model = recipe_find_model(name, costume, catalogue, catalogue_count);
    return *out_model != NULL;
}

int PortZwRecipe_BuildDonors(
    const PortZwRecipe *recipe,
    const PortZwRecipeModelBinding *catalogue, size_t catalogue_count,
    const PortZwModelInfo **out_body, uint32_t *out_body_costume,
    PortZwComposeDonor *out_donors) {
    static const char *const keys[PORT_ZW_SLOT_COUNT] = {
        "hair", "head", "face", "chest", "waist", "upperarms",
        "forearms", "hands", "hips", "shins", "feet", "accessories"
    };
    static const char *const group_keys[] = { "torso", "arms", "legs" };
    static const uint32_t group_starts[] = { 3u, 5u, 8u };
    static const uint32_t group_widths[] = { 2u, 3u, 3u };
    PortZwComposeDonor donors[PORT_ZW_SLOT_COUNT];
    const PortZwModelInfo *body;
    char name[PORT_ZW_RECIPE_VALUE_CAPACITY];
    uint32_t body_costume;
    size_t i;
    const char *value;

    if (!recipe_valid(recipe) || catalogue == NULL || catalogue_count == 0u ||
        out_body == NULL || out_body_costume == NULL || out_donors == NULL) return 0;
    value = PortZwRecipe_Get(recipe, "body");
    if (!recipe_parse_fighter(value, name, sizeof(name), &body_costume)) return 0;
    body = recipe_find_model(name, body_costume, catalogue, catalogue_count);
    if (body == NULL) return 0;

    memset(donors, 0, sizeof(donors));
    /* Original grouped keys cover multiple slots; explicit slot keys override them. */
    for (i = 0u; i < sizeof(group_keys) / sizeof(group_keys[0]); ++i) {
        uint32_t layer, j;
        for (layer = 0u; layer < 2u; ++layer) {
            char group_key[16];
            const char *group_value;
            const PortZwModelInfo *model;
            int empty;
            size_t n = strlen(group_keys[i]);
            if (layer) {
                group_key[0] = '+';
                memcpy(group_key + 1u, group_keys[i], n + 1u);
            } else {
                memcpy(group_key, group_keys[i], n + 1u);
            }
            group_value = PortZwRecipe_Get(recipe, group_key);
            if (group_value == NULL || group_value[0] == '\0') continue;
            if (!recipe_resolve_part_value(group_value, catalogue, catalogue_count,
                                           &model, &empty)) return 0;
            for (j = 0u; j < group_widths[i]; ++j) {
                PortZwComposeDonor *dst = &donors[group_starts[i] + j];
                if (layer) {
                    dst->layer_model = model;
                    dst->layer_selected = !empty;
                    dst->layer_empty = empty;
                } else {
                    dst->model = model;
                    dst->selected = !empty;
                    dst->empty = empty;
                }
            }
        }
    }
    for (i = 0u; i < PORT_ZW_SLOT_COUNT; ++i) {
        const char *primary = PortZwRecipe_Get(recipe, keys[i]);
        char layer_key[PORT_ZW_RECIPE_KEY_CAPACITY];
        const char *overlay;
        size_t n = strlen(keys[i]);
        if (n + 2u > sizeof(layer_key)) return 0;
        layer_key[0] = '+';
        memcpy(layer_key + 1u, keys[i], n + 1u);
        overlay = PortZwRecipe_Get(recipe, layer_key);
        if (primary != NULL && primary[0] != '\0') {
            int empty;
            if (!recipe_resolve_part_value(primary, catalogue, catalogue_count,
                                           &donors[i].model, &empty)) return 0;
            donors[i].selected = !empty;
            donors[i].empty = empty;
        }
        if (overlay != NULL && overlay[0] != '\0') {
            int empty;
            if (!recipe_resolve_part_value(overlay, catalogue, catalogue_count,
                                           &donors[i].layer_model, &empty)) return 0;
            donors[i].layer_selected = !empty;
            donors[i].layer_empty = empty;
        }
    }

    *out_body = body;
    *out_body_costume = body_costume;
    memcpy(out_donors, donors, sizeof(donors));
    return 1;
}

int PortZwRecipe_BuildExtraLayersTyped(
    const PortZwRecipe *recipe, PortZwRecipeTypedModelResolver resolver,
    void *context, PortZwComposeExtraLayer out_layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT]) {
    static const char *const keys[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT] = {
        "extra1", "extra2", "extra3", "extra4"
    };
    static const char *const slots[] = {
        "hair", "head", "face", "chest", "waist", "upperarms", "forearms",
        "hands", "hips", "shins", "feet", "accessories", "tail"
    };
    PortZwComposeExtraLayer layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT];
    uint32_t i;
    if (!recipe_valid(recipe) || resolver == NULL || out_layers == NULL) return 0;
    memset(layers, 0, sizeof(layers));
    for (i = 0u; i < PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT; ++i) {
        const char *value = PortZwRecipe_Get(recipe, keys[i]);
        const char *separator;
        char slot_name[24];
        size_t slot_size;
        uint32_t slot;
        PortZwRecipeDonorIdentity identity;
        const PortZwModelInfo *model = NULL;
        if (value == NULL || value[0] == '\\0') continue;
        separator = strchr(value, ':');
        if (separator == NULL) separator = strchr(value, ','); /* legacy Studio form */
        if (separator == NULL) return 0;
        {
            const char *slot_start = value;
            while (slot_start < separator && recipe_space(*slot_start)) ++slot_start;
            slot_size = (size_t)(separator - slot_start);
            while (slot_size > 0u && recipe_space(slot_start[slot_size - 1u])) --slot_size;
            if (slot_size == 0u || slot_size >= sizeof(slot_name)) return 0;
            memcpy(slot_name, slot_start, slot_size);
            slot_name[slot_size] = '\\0';
        }
        for (slot = 0u; slot < sizeof(slots) / sizeof(slots[0]); ++slot) {
            if (recipe_name_equal_n(slot_name, slot_size, slots[slot])) break;
        }
        if (slot >= sizeof(slots) / sizeof(slots[0]) ||
            !PortZwRecipe_ParseDonorIdentity(separator + 1, &identity) ||
            !resolver(&identity, &model, context) || model == NULL) return 0;
        layers[i].model = model;
        layers[i].selected = 1;
        layers[i].slot = slot == 12u ? PORT_ZW_SLOT_EXTRAS : (int)slot;
        layers[i].tail = slot == 12u;
    }
    memcpy(out_layers, layers, sizeof(layers));
    return 1;
}

typedef struct PortZwRecipeCatalogueContext {
    const PortZwRecipeModelBinding *catalogue;
    size_t count;
} PortZwRecipeCatalogueContext;

static int recipe_resolve_catalogue_identity(
    const PortZwRecipeDonorIdentity *identity,
    const PortZwModelInfo **model, void *context) {
    PortZwRecipeCatalogueContext *catalogue = (PortZwRecipeCatalogueContext *)context;
    if (identity == NULL || model == NULL || catalogue == NULL ||
        catalogue->catalogue == NULL) return 0;
    *model = recipe_find_model(identity->name, identity->costume,
                               catalogue->catalogue, catalogue->count);
    return *model != NULL;
}

int PortZwRecipe_BuildExtraLayers(
    const PortZwRecipe *recipe,
    const PortZwRecipeModelBinding *catalogue, size_t catalogue_count,
    PortZwComposeExtraLayer out_layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT]) {
    PortZwRecipeCatalogueContext context;
    if (catalogue == NULL || catalogue_count == 0u) return 0;
    context.catalogue = catalogue;
    context.count = catalogue_count;
    return PortZwRecipe_BuildExtraLayersTyped(recipe, recipe_resolve_catalogue_identity,
                                               &context, out_layers);
}
