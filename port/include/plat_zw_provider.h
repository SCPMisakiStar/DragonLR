#ifndef PORT_PLAT_ZW_PROVIDER_H
#define PORT_PLAT_ZW_PROVIDER_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stddef.h>
#include <stdint.h>
#include "plat_zw_recipe.h"

#define PORT_ZW_PROVIDER_FOLDER_CAPACITY 64u
#define PORT_ZW_PROVIDER_PATH_CAPACITY 512u
#define PORT_ZW_PROVIDER_MODEL_FILE 0x590u
#define PORT_ZW_PROVIDER_FACE_FILE 0x2f9u
#define PORT_ZW_PROVIDER_DATA_FILE 8u
#define PORT_ZW_PROVIDER_ROSTER_COUNT 161u

typedef struct PortZwProviderModInfo {
    char folder[PORT_ZW_PROVIDER_FOLDER_CAPACITY];
    int is_new;
    int target;
    int template_fighter;
    int chara;
} PortZwProviderModInfo;

/* Parse the compatibility-relevant subset of a Dragon Rage mod.txt file.
   folder is the exact Mod Manager directory name; absent fields retain -1 defaults. */
int PortZwProvider_ParseModMetadata(const char *folder, const void *text, size_t size,
                                    PortZwProviderModInfo *out);

/* mod_file checks only the exact requested kind: 1 for a valid override, 0 when
   absent, and -1 when present but unreadable/invalid. The provider applies the
   original kind-4..7 and kind-1..3 fallback order around this exact lookup. */
#define PORT_ZW_PROVIDER_MAX_MODS 256u
#define PORT_ZW_PROVIDER_METADATA_CAPACITY 65536u
#define PORT_ZW_PROVIDER_SCAN_BUDGET 3000u
#define PORT_ZW_PROVIDER_SCAN_MAX_FIGHTERS 8u
#define PORT_ZW_PROVIDER_SCAN_KIND_COUNT 11u

typedef struct PortZwProviderRegistry {
    uint32_t count;
    PortZwProviderModInfo mods[PORT_ZW_PROVIDER_MAX_MODS];
} PortZwProviderRegistry;

/* Folder callbacks enumerate immediate children of the mods root in stable order.
   list_folder: 1 directory/name, 0 end, -1 error.
   read_metadata: 1 file read, 0 absent, -1 unreadable. */
typedef struct PortZwProviderFolderOps {
    void *context;
    int (*list_folder)(void *context, uint32_t index, char *folder, size_t capacity);
    int (*read_metadata)(void *context, const char *folder, void *buffer,
                         size_t capacity, size_t *size);
} PortZwProviderFolderOps;

int PortZwProvider_BuildRegistry(const PortZwProviderFolderOps *ops,
                                 PortZwProviderRegistry *out);

/* Map a zero-based archive entry index using caller-supplied game-table constants.
   Returns 1 for model, face, or character-table entries; kinds 10..12 identify
   face/gauge data and must not be collected as model PAKs by the mod scanner. */
int PortZwProvider_MapArchiveIndexWithLayout(uint32_t archive_index, uint32_t model_file,
                                   uint32_t face_file, uint32_t data_file,
                                   uint32_t fighter_count, int *fighter_id,
                                   uint32_t *kind);
const PortZwProviderModInfo *PortZwProvider_FindMod(
    const PortZwProviderRegistry *registry, const char *folder);

/* Classify a PAK using Dragon Rage's original header/count rules: 0 model, 8 animation, 9 effects, -1 invalid/other. Native model validation remains a later, stricter step. */
int PortZwProvider_InspectPakFile(const char *path, uint64_t size_bytes);

/* Classify a Mod Manager file using its name and inspected content.
   content_kind: 0=model PAK, positive=recognized kind, negative=unknown.
   occupied_mask marks already claimed clean costume slots (bits 0..3). */
int PortZwProvider_ClassifyResource(const char *filename, int content_kind,
                                    uint32_t occupied_mask, int *kind_out);

/* Resolve an unpacked archive index (the number in Name(n).pak/unk).
   Returns 1 for a recognized fighter resource, 0 for unrelated/invalid data.
   kind_out is 0..9 for model resources, 10 for face portrait, or -1 for
   character table data; fighter_out is the zero-based roster fighter ID. */
int PortZwProvider_MapArchiveIndex(int archive_index, int content_kind,
                                   int *fighter_out, int *kind_out);


typedef struct PortZwProviderScannedFighter {
    int fighter_id;
    char files[PORT_ZW_PROVIDER_SCAN_KIND_COUNT][PORT_ZW_PROVIDER_PATH_CAPACITY];
    uint64_t sizes[PORT_ZW_PROVIDER_SCAN_KIND_COUNT];
} PortZwProviderScannedFighter;

typedef struct PortZwProviderScanResult {
    uint32_t fighter_count;
    uint32_t entries_seen;
    PortZwProviderScannedFighter fighters[PORT_ZW_PROVIDER_SCAN_MAX_FIGHTERS];
} PortZwProviderScanResult;

/* list_entry enumerates one directory in stable order: 1 entry, 0 end, -1 error.
   is_directory/is_symlink are explicit so the portable scanner never follows links.
   inspect_content returns 0 for model PAK, 8 for animation PAK, 9 for effects,
   10 for a validated portrait, and -1 for unrelated/invalid content.
   resolve_fighter returns 1 with an ID, 0 when no fighter can be inferred, -1 on error.
   archive_index is -1 for ordinary names; otherwise it is the number in "(n)".
   The scanner is transactional: any callback/path/budget failure leaves out unchanged. */
/* POSIX/Android filesystem adapter. The caller owns this context for as long as
   the scan ops are used. root is normally the BT3_MODS directory. */
typedef struct PortZwProviderFilesystem {
    char root[PORT_ZW_PROVIDER_PATH_CAPACITY];
    uint32_t model_file;
    uint32_t face_file;
    uint32_t data_file;
    uint32_t fighter_count;
    int (*resolve_fighter)(void *context, const char *filename, int archive_index,
                           int *fighter_id);
    void *fighter_context;
} PortZwProviderFilesystem;

/* POSIX adapters for enumerating immediate mod folders and reading mod.txt. */
int PortZwProvider_InitFilesystemFolderOps(PortZwProviderFilesystem *filesystem,
                                           const char *mods_root,
                                           PortZwProviderFolderOps *out_ops);
int PortZwProvider_InitFilesystemFolderOpsFromEnv(PortZwProviderFilesystem *filesystem,
                                                  PortZwProviderFolderOps *out_ops);
/* Convenience entry point used by the Android game thread: reads BT3_MODS and
   builds the complete bounded folder registry without touching private Extras. */
int PortZwProvider_InitSharedRegistry(PortZwProviderFilesystem *filesystem,
                                      PortZwProviderRegistry *out_registry);

typedef struct PortZwProviderScanOps {
    void *context;
    int (*list_entry)(void *context, const char *relative_directory, uint32_t index,
                      char *name, size_t name_capacity, int *is_directory,
                      int *is_symlink, uint64_t *size_bytes);
    int (*inspect_content)(void *context, const char *relative_path,
                           const char *filename, uint64_t size_bytes);
    int (*resolve_fighter)(void *context, const char *filename, int archive_index,
                           int *fighter_id);
    uint32_t model_file;
    uint32_t face_file;
    uint32_t data_file;
    uint32_t fighter_count;
} PortZwProviderScanOps;

int PortZwProvider_ScanMod(const PortZwProviderScanOps *ops,
                           PortZwProviderScanResult *out);
/* Resolve the original 161-fighter roster from Dragon Rage filename prefixes.
   Compatible with the callback signature accepted by InitFilesystemScan. */
int PortZwProvider_ResolveRosterFilename(void *context, const char *filename,
                                         int archive_index, int *fighter_id);
/* Resolve recipe donor names exactly as the original Mod Manager did: display
   name, internal filename prefix, or numeric roster ID. */
int PortZwProvider_ResolveRosterName(void *context, const char *fighter_name,
                                     int *fighter_id);
/* Initialize callbacks that enumerate a real filesystem tree in stable lexical
   order, reject symlinks, inspect model/animation/effects PAKs, and validate
   legacy CDBT portrait headers. Returns 0 for an invalid root/layout. */
int PortZwProvider_InitFilesystemModScan(PortZwProviderFilesystem *filesystem,
                                         const char *mods_root, const char *folder,
                                         PortZwProviderScanOps *out_ops);

int PortZwProvider_InitFilesystemScan(PortZwProviderFilesystem *filesystem,
                                      const char *root, uint32_t model_file,
                                      uint32_t face_file, uint32_t data_file,
                                      uint32_t fighter_count,
                                      int (*resolve_fighter)(void *context, const char *filename,
                                                             int archive_index, int *fighter_id),
                                      void *fighter_context,
                                      PortZwProviderScanOps *out_ops);

typedef struct PortZwProviderStockArchive {
    uint32_t model_file;
    uint32_t face_file;
    uint32_t data_file;
    uint32_t fighter_count;
} PortZwProviderStockArchive;

/* stock_file callback: loose override path if present, otherwise @afs:<global id>. */
int PortZwProvider_StockFileFromArchive(void *context, int fighter_id,
                                        uint32_t kind, char *path,
                                        size_t path_capacity);

typedef struct PortZwProviderFilesystemModContext {
    PortZwProviderFilesystem filesystem;
    PortZwProviderRegistry registry;
    PortZwProviderScanResult scan;
    PortZwProviderStockArchive stock_archive;
    char mods_root[PORT_ZW_PROVIDER_PATH_CAPACITY];
    char cached_folder[PORT_ZW_PROVIDER_FOLDER_CAPACITY];
    int registry_ready;
    int scan_ready;
} PortZwProviderFilesystemModContext;

typedef struct PortZwProvider {
    void *context;
    int (*resolve_roster)(void *context, const char *fighter_name, int *fighter_id);
    int (*inspect_mod)(void *context, const char *folder,
                       const char *currently_building_folder, PortZwProviderModInfo *out);
    int (*mod_file)(void *context, const char *folder, uint32_t kind,
                    char *path, size_t path_capacity);
    int (*stock_file)(void *context, int fighter_id, uint32_t kind,
                      char *path, size_t path_capacity);
} PortZwProvider;

int PortZwProvider_InitFilesystemProvider(
    PortZwProviderFilesystemModContext *context, const char *mods_root,
    PortZwProvider *out_provider);
int PortZwProvider_InitFilesystemProviderFromEnv(
    PortZwProviderFilesystemModContext *context,
    PortZwProvider *out_provider);
int PortZwProvider_FilesystemInspectMod(void *context, const char *folder,
                                        const char *currently_building_folder,
                                        PortZwProviderModInfo *out);
int PortZwProvider_FilesystemModFile(void *context, const char *folder,
                                     uint32_t kind, char *path,
                                     size_t path_capacity);
int PortZwProvider_FilesystemStockFile(void *context, int fighter_id,
                                       uint32_t kind, char *path,
                                       size_t path_capacity);


/* Resolve one original Dragon Rage resource kind:
   0..9 model PAK (four costumes + four damaged + animation/effects),
   10 face, 11..12 gauge face. The output path is committed only on success. */
int PortZwProvider_ResolveResource(const PortZwProvider *provider,
                                   const PortZwRecipeDonorIdentity *donor,
                                   const char *currently_building_folder,
                                   uint32_t kind, char *out_path,
                                   size_t out_path_capacity);

#ifdef __cplusplus
}
#endif

#endif
