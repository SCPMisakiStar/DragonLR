#include "plat_zw_recipe.h"

#include <string.h>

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
    if (out == NULL || !PortZwRecipe_ValidateCore(recipe, missing_key)) return 0;
    resolved.body = PortZwRecipe_Get(recipe, "body");
    resolved.moves = PortZwRecipe_Get(recipe, "moves");
    resolved.effects = PortZwRecipe_Get(recipe, "effects");
    resolved.voice = PortZwRecipe_Get(recipe, "voice");
    resolved.stance = PortZwRecipe_Get(recipe, "stance");
    resolved.style = PortZwRecipe_Get(recipe, "style");
    if (resolved.effects == NULL || resolved.effects[0] == '\\0') resolved.effects = resolved.moves;
    if (resolved.voice == NULL || resolved.voice[0] == '\\0') resolved.voice = resolved.moves;
    if (resolved.stance == NULL || resolved.stance[0] == '\\0') resolved.stance = resolved.body;
    *out = resolved;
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
        if (primary != NULL && primary[0] != '\\0') {
            if (!resolver(primary, &resolved[slot].model, context) ||
                resolved[slot].model == NULL) return 0;
            resolved[slot].selected = 1;
        }
        if (layer != NULL && layer[0] != '\\0') {
            if (!resolver(layer, &resolved[slot].layer_model, context) ||
                resolved[slot].layer_model == NULL) return 0;
            resolved[slot].layer_selected = 1;
        }
    }
    memcpy(out, resolved, sizeof(resolved));
    return 1;
}

int PortZwRecipe_ValidateCore(const PortZwRecipe *recipe, const char **missing_key) {
    static const char *const required[] = { "body", "moves" };
    size_t i;
    if (missing_key != NULL) *missing_key = NULL;
    if (!recipe_valid(recipe)) return 0;
    for (i = 0u; i < sizeof(required) / sizeof(required[0]); ++i) {
        const char *value = PortZwRecipe_Get(recipe, required[i]);
        if (value == NULL || value[0] == '\\0') {
            if (missing_key != NULL) *missing_key = required[i];
            return 0;
        }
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

static const PortZwModelInfo *recipe_find_model(
    const char *name, uint32_t costume,
    const PortZwRecipeModelBinding *catalogue, size_t catalogue_count) {
    const PortZwModelInfo *found = NULL;
    size_t i;
    for (i = 0u; i < catalogue_count; ++i) {
        if (catalogue[i].fighter_name != NULL && catalogue[i].model != NULL &&
            catalogue[i].costume == costume &&
            strcmp(catalogue[i].fighter_name, name) == 0) {
            if (found != NULL) return NULL; /* ambiguous catalogue */
            found = catalogue[i].model;
        }
    }
    return found;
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
    for (i = 0u; i < PORT_ZW_SLOT_COUNT; ++i) {
        const char *primary = PortZwRecipe_Get(recipe, keys[i]);
        const char *overlay;
        uint32_t costume;
        if (primary != NULL && primary[0] != '\0') {
            if (!recipe_parse_fighter(primary, name, sizeof(name), &costume)) return 0;
            donors[i].model = recipe_find_model(name, costume, catalogue, catalogue_count);
            if (donors[i].model == NULL) return 0;
            donors[i].selected = 1;
        }
        {
            char layer_key[PORT_ZW_RECIPE_KEY_CAPACITY];
            size_t key_size = strlen(keys[i]);
            if (key_size + 2u > sizeof(layer_key)) return 0;
            layer_key[0] = '+';
            memcpy(layer_key + 1u, keys[i], key_size + 1u);
            overlay = PortZwRecipe_Get(recipe, layer_key);
        }
        if (overlay != NULL && overlay[0] != '\0') {
            if (!recipe_parse_fighter(overlay, name, sizeof(name), &costume)) return 0;
            donors[i].layer_model = recipe_find_model(name, costume, catalogue, catalogue_count);
            if (donors[i].layer_model == NULL) return 0;
            donors[i].layer_selected = 1;
        }
    }

    *out_body = body;
    *out_body_costume = body_costume;
    memcpy(out_donors, donors, sizeof(donors));
    return 1;
}


int PortZwRecipe_BuildExtraLayers(
    const PortZwRecipe *recipe,
    const PortZwRecipeModelBinding *catalogue, size_t catalogue_count,
    PortZwComposeExtraLayer out_layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT]) {
    static const char *const keys[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT] = {
        "extra1", "extra2", "extra3", "extra4"
    };
    static const char *const slots[] = {
        "hair", "head", "face", "chest", "waist", "upperarms", "forearms",
        "hands", "hips", "shins", "feet", "accessories", "tail"
    };
    PortZwComposeExtraLayer layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT];
    uint32_t i;
    if (!recipe_valid(recipe) || catalogue == NULL || catalogue_count == 0u ||
        out_layers == NULL) return 0;
    memset(layers, 0, sizeof(layers));
    for (i = 0u; i < PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT; ++i) {
        const char *value = PortZwRecipe_Get(recipe, keys[i]);
        const char *separator;
        char slot_name[24], fighter[PORT_ZW_RECIPE_VALUE_CAPACITY];
        size_t slot_size;
        uint32_t costume, slot;
        if (value == NULL || value[0] == '\0') continue;
        separator = strchr(value, ':');
        if (separator == NULL) separator = strchr(value, ','); /* legacy Studio form */
        if (separator == NULL) return 0;
        slot_size = (size_t)(separator - value);
        if (slot_size == 0u || slot_size >= sizeof(slot_name)) return 0;
        memcpy(slot_name, value, slot_size);
        slot_name[slot_size] = '\0';
        for (slot = 0u; slot < sizeof(slots) / sizeof(slots[0]); ++slot) {
            if (strcmp(slot_name, slots[slot]) == 0) break;
        }
        if (slot >= sizeof(slots) / sizeof(slots[0]) ||
            !recipe_parse_fighter(separator + 1, fighter, sizeof(fighter), &costume)) return 0;
        layers[i].model = recipe_find_model(fighter, costume, catalogue, catalogue_count);
        if (layers[i].model == NULL) return 0;
        layers[i].selected = 1;
        layers[i].slot = slot == 12u ? PORT_ZW_SLOT_EXTRAS : (int)slot;
        layers[i].tail = slot == 12u;
    }
    memcpy(out_layers, layers, sizeof(layers));
    return 1;
}
