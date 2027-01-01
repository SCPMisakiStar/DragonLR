#ifndef PORT_PLAT_CHARACTERS_H
#define PORT_PLAT_CHARACTERS_H

#include <stdint.h>

#define PORT_CHARACTER_MAX 32
#define PORT_CHARACTER_MAX_ASSETS 128
#define PORT_CHARACTER_ID_CUSTOM 0x80000000u

typedef struct PortCharacterInfo {
    uint32_t runtime_id; /* stable package identity; never pass directly to stock game tables */
    int base_character_id; /* stock gameplay identity 0x00..0xA0 */
    char package_id[65];
    char name[96];
    char version[32];
    char directory[512];
} PortCharacterInfo;

typedef enum PortCharacterResource {
    PORT_CHAR_RESOURCE_PORTRAIT = 0,
    PORT_CHAR_RESOURCE_MODEL,
    PORT_CHAR_RESOURCE_ANIMATION_A,
    PORT_CHAR_RESOURCE_ANIMATION_B,
    PORT_CHAR_RESOURCE_VOICE,
    PORT_CHAR_RESOURCE_SIDE_DATA,
    PORT_CHAR_RESOURCE_COUNT
} PortCharacterResource;

typedef struct PortCharacterAssetInfo {
    char relative_path[512];
    uint64_t size_bytes;
} PortCharacterAssetInfo;

/* Metadata registry and validated package resource descriptors. Installed packages are exposed in the port's character-select overlay; battle entry remains gated until runtime validation is complete. */
void PortCharacters_Init(void);
/* Rescan installed packages after a native creator has atomically installed one. */
void PortCharacters_Refresh(void);
int PortCharacters_Count(void);
/* Read-only package asset enumeration. The count is the startup registry snapshot;
   GetAsset revalidates the manifest and file before returning metadata. */
int PortCharacters_AssetCount(uint32_t runtime_id);
int PortCharacters_GetAsset(uint32_t runtime_id, int index, PortCharacterAssetInfo *out);
/* Stateless, silent read-only scan for the Android launcher process. */
int PortCharacters_EnumerateDirectory(const char *directory, PortCharacterInfo *out, int capacity);
int PortCharacters_GetPackageAssetCount(const PortCharacterInfo *info);
int PortCharacters_GetPackageAsset(const PortCharacterInfo *info, int index, PortCharacterAssetInfo *out);
/* Reads and validates the manifest once, returning all declared assets atomically. */
int PortCharacters_GetPackageAssets(const PortCharacterInfo *info,
                                    PortCharacterAssetInfo *out, int capacity);
const PortCharacterInfo *PortCharacters_Get(int index);
const PortCharacterInfo *PortCharacters_Find(uint32_t runtime_id);
/* Resolve the package's independent runtime identity to its base gameplay-table identity.
   This does not replace or mutate runtime_id and must not be used as a resource ID. */
int PortCharacters_GetBaseCharacterId(uint32_t runtime_id, int *base_character_id);
int PortCharacters_IsCustomRuntimeId(uint32_t runtime_id);
/* Resolves a typed role from resources{} only if it is also listed in assets[] and revalidated. */
int PortCharacters_ResolveResource(uint32_t runtime_id, PortCharacterResource role,
                                   char *out, unsigned capacity);
/* Maximum sector-rounded destination size used by the isolated package loaders. */
unsigned PortCharacters_ResourceCapacity(PortCharacterResource role);
/* Returns a full path only for an asset declared by the package manifest and revalidated on access. */
int PortCharacters_ResolveAsset(uint32_t runtime_id, const char *relative, char *out, unsigned capacity);

#endif
