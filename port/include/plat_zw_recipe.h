#ifndef PLAT_ZW_RECIPE_H
#define PLAT_ZW_RECIPE_H

#include <stddef.h>
#include <stdint.h>
#include "plat_zw_compose.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_ZW_RECIPE_MAX_ENTRIES 256u
#define PORT_ZW_RECIPE_KEY_CAPACITY 64u
#define PORT_ZW_RECIPE_VALUE_CAPACITY 192u

typedef struct PortZwRecipeEntry {
    char key[PORT_ZW_RECIPE_KEY_CAPACITY];
    char value[PORT_ZW_RECIPE_VALUE_CAPACITY];
} PortZwRecipeEntry;

typedef struct PortZwRecipe {
    uint32_t entry_count;
    PortZwRecipeEntry entries[PORT_ZW_RECIPE_MAX_ENTRIES];
} PortZwRecipe;

/* Resolved resource catalogue entry. costume 0 is the default costume; 1..4 are explicit. */
typedef struct PortZwRecipeModelBinding {
    const char *fighter_name;
    uint32_t costume;
    const PortZwModelInfo *model;
} PortZwRecipeModelBinding;

/* Resolve warrior.txt extra1..extra4 entries into four extended-layer sources. */
int PortZwRecipe_BuildExtraLayers(const PortZwRecipe *recipe, const PortZwRecipeModelBinding *catalogue, size_t catalogue_count, PortZwComposeExtraLayer out_layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT]);


/* Parse key=value recipe text transactionally. Unknown keys and their order are retained. */
int PortZwRecipe_Parse(const void *text, size_t size, PortZwRecipe *out);

/* Returns the last value for key, or NULL when it is not present. */
const char *PortZwRecipe_Get(const PortZwRecipe *recipe, const char *key);

/* Validate the minimum native Z Warriors recipe contract: a non-empty body=. Moves default to body. */
int PortZwRecipe_ValidateCore(const PortZwRecipe *recipe, const char **missing_key);

typedef struct PortZwRecipeCore {
    char body[PORT_ZW_RECIPE_VALUE_CAPACITY];
    char moves[PORT_ZW_RECIPE_VALUE_CAPACITY];
    const char *effects; /* defaults to moves */
    const char *voice;   /* defaults to moves */
    const char *stance;  /* defaults to body */
    const char *style;   /* optional roster identity */
} PortZwRecipeCore;
int PortZwRecipe_ResolveCore(const PortZwRecipe *recipe, PortZwRecipeCore *out,
                             const char **missing_key);


typedef enum PortZwRecipeDonorKind {
    PORT_ZW_RECIPE_DONOR_ROSTER = 0,
    PORT_ZW_RECIPE_DONOR_MOD_FOLDER = 1
} PortZwRecipeDonorKind;

typedef struct PortZwRecipeDonorIdentity {
    PortZwRecipeDonorKind kind;
    char name[PORT_ZW_RECIPE_VALUE_CAPACITY]; /* roster fighter name or exact Mod Manager folder */
    uint32_t costume; /* 0 = default; 1..4 = explicit */
} PortZwRecipeDonorIdentity;

/* Parse a roster name or mod/<folder> reference without resolving/loading resources.
   Mod folder names are preserved exactly; path separators and traversal names are rejected. */
int PortZwRecipe_ParseDonorIdentity(const char *value, PortZwRecipeDonorIdentity *out);

/* Resolve one of the twelve creator slots from hair= .. accessories= or +hair= .. +accessories=. */
const char *PortZwRecipe_GetPartDonor(const PortZwRecipe *recipe, uint32_t slot, int layer);

/* Resolve recipe donor names to already-inspected model sources, then build the native composer selection atomically. */
typedef int (*PortZwRecipeModelResolver)(const char *donor, const PortZwModelInfo **model, void *context);
typedef int (*PortZwRecipeTypedModelResolver)(const PortZwRecipeDonorIdentity *donor, const PortZwModelInfo **model, void *context);
int PortZwRecipe_ResolveDonorsTyped(const PortZwRecipe *recipe, PortZwRecipeTypedModelResolver resolver,
                                    void *context, PortZwComposeDonor out[PORT_ZW_SLOT_COUNT]);
int PortZwRecipe_BuildExtraLayersTyped(const PortZwRecipe *recipe, PortZwRecipeTypedModelResolver resolver,
                                       void *context, PortZwComposeExtraLayer out_layers[PORT_ZW_COMPOSE_EXTRA_LAYER_COUNT]);
int PortZwRecipe_ResolveDonors(const PortZwRecipe *recipe, PortZwRecipeModelResolver resolver,
                               void *context, PortZwComposeDonor out[PORT_ZW_SLOT_COUNT]);

/* Set or append a key. Existing duplicate keys are retained; the last value is updated. */
int PortZwRecipe_Set(PortZwRecipe *recipe, const char *key, const char *value);

/* Remove every occurrence of key. */
int PortZwRecipe_Remove(PortZwRecipe *recipe, const char *key);

/* Serialize in stable order. out_size excludes the trailing NUL. */
int PortZwRecipe_Write(const PortZwRecipe *recipe, char *out, size_t capacity, size_t *out_size);

/* Resolve body, primary and overlay donors from warrior.txt against an inspected catalogue.
   Supports individual slot keys, grouped torso/arms/legs keys (including + overlays),
   and the none sentinel for deliberately empty slots. Individual keys override groups.
   Output is transactional; unresolved or ambiguous names are rejected. */
int PortZwRecipe_BuildDonors(
    const PortZwRecipe *recipe,
    const PortZwRecipeModelBinding *catalogue, size_t catalogue_count,
    const PortZwModelInfo **out_body, uint32_t *out_body_costume,
    PortZwComposeDonor *out_donors);

#ifdef __cplusplus
}
#endif

#endif
