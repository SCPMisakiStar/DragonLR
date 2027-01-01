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
