#ifndef PORT_DLC_CORE_H
#define PORT_DLC_CORE_H

#include <stddef.h>

#define DLC_PACKAGE_ID_MAX 64
#define DLC_PACKAGE_NAME_MAX 96
#define DLC_PACKAGE_VERSION_MAX 32
#define DLC_PACKAGE_PATH_MAX 512
#define DLC_PACKAGE_MAX 64
#define DLC_DEPENDENCY_MAX 16

typedef enum DlcPackageState {
    DLC_PACKAGE_DISCOVERED = 0,
    DLC_PACKAGE_ENABLED,
    DLC_PACKAGE_INVALID
} DlcPackageState;

typedef struct DlcPackageInfo {
    char id[DLC_PACKAGE_ID_MAX + 1];
    char name[DLC_PACKAGE_NAME_MAX];
    char version[DLC_PACKAGE_VERSION_MAX];
    char directory[DLC_PACKAGE_PATH_MAX];
    DlcPackageState state;
    unsigned dependency_count;
} DlcPackageInfo;

/* Packages are read from BT3_DLC, or <BT3_MODS>/dlc, or gamedata/mods/dlc. */
int DlcCore_Init(void);
int DlcCore_Refresh(void);
int DlcCore_Count(void);
const DlcPackageInfo *DlcCore_Get(int index);
const DlcPackageInfo *DlcCore_Find(const char *package_id);

/* Enabling resolves and enables dependencies first. Cycles and missing dependencies fail closed. */
int DlcCore_Enable(const char *package_id);
int DlcCore_Disable(const char *package_id);

/* Resolves only regular files inside the package directory; absolute paths, traversal and symlinks fail. */
int DlcCore_ResolveAsset(const char *package_id, const char *relative_path,
                         char *out, size_t capacity);

const char *DlcCore_Root(void);
const char *DlcCore_LastError(void);

#endif
