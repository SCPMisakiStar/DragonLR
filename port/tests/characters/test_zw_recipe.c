#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/stat.h>
#include "plat_zw_recipe.h"
#include "plat_zw_provider.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)

static int filesystem_test_resolver(void *context, const char *filename,
                                      int archive_index, int *fighter_id) {
    (void)context; (void)filename; (void)archive_index;
    if (fighter_id == NULL) return -1;
    *fighter_id = 0;
    return 1;
}

static int test_filesystem_scan(void) {
    char root[] = "/tmp/zw-provider-XXXXXX";
    char image_path[512], link_path[512], outside_path[512];
    unsigned char portrait[24] = {0x00, 0x01, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00};
    PortZwProviderFilesystem filesystem;
    PortZwProviderScanOps ops;
    PortZwProviderScanResult result;
    FILE *fp;
    int ok = 0;
    if (mkdtemp(root) == NULL) return 0;
    snprintf(image_path, sizeof(image_path), "%s/Goku_0_1p.pak", root);
    snprintf(link_path, sizeof(link_path), "%s/linked_img.unk", root);
    snprintf(outside_path, sizeof(outside_path), "%s/outside", root);
    fp = fopen(image_path, "wb");
    if (fp == NULL) goto done;
    if (fwrite(portrait, 1u, sizeof(portrait), fp) != sizeof(portrait) || fclose(fp) != 0) {
        unlink(image_path);
        goto done;
    }
    fp = fopen(outside_path, "wb");
    if (fp == NULL) goto done;
    if (fwrite(portrait, 1u, sizeof(portrait), fp) != sizeof(portrait) || fclose(fp) != 0) {
        unlink(outside_path);
        goto done;
    }
    if (symlink(outside_path, link_path) != 0) goto done;
    if (!PortZwProvider_InitFilesystemScan(&filesystem, root, PORT_ZW_PROVIDER_MODEL_FILE,
            PORT_ZW_PROVIDER_FACE_FILE, PORT_ZW_PROVIDER_DATA_FILE,
            PORT_ZW_PROVIDER_ROSTER_COUNT, NULL, NULL, &ops)) goto done;
    if (!PortZwProvider_ScanMod(&ops, &result)) goto done;
    if (result.fighter_count != 1u ||
        strcmp(result.fighters[0].files[10], "Goku_0_1p.pak") != 0 ||
        result.fighters[0].sizes[10] != sizeof(portrait)) goto done;
    ok = 1;
done:
    unlink(link_path);
    unlink(image_path);
    unlink(outside_path);
    rmdir(root);
    return ok;
}

static void test_write_le32(unsigned char *bytes, uint32_t value) {
    bytes[0] = (unsigned char)value;
    bytes[1] = (unsigned char)(value >> 8);
    bytes[2] = (unsigned char)(value >> 16);
    bytes[3] = (unsigned char)(value >> 24);
}

static int test_provider_pak_classification(void) {
    char root[] = "/tmp/zw-pak-XXXXXX";
    char path[512];
    unsigned char bytes[4096];
    FILE *fp;
    int ok = 0;
    if (mkdtemp(root) == NULL) return 0;
    snprintf(path, sizeof(path), "%s/resource.pak", root);
    memset(bytes, 0, sizeof(bytes));
    test_write_le32(bytes, 200u);
    test_write_le32(bytes + 4u, 900u);
    fp = fopen(path, "wb");
    if (fp == NULL) goto done;
    if (fwrite(bytes, 1u, 1024u, fp) != 1024u || fclose(fp) != 0) goto done;
    if (PortZwProvider_InspectPakFile(path, 1024u) != 0) goto done;

    test_write_le32(bytes, 320u);
    test_write_le32(bytes + 4u, 1400u);
    fp = fopen(path, "wb");
    if (fp == NULL) goto done;
    if (fwrite(bytes, 1u, 2048u, fp) != 2048u || fclose(fp) != 0) goto done;
    if (PortZwProvider_InspectPakFile(path, 2048u) != 8) goto done;

    test_write_le32(bytes, 32u);
    test_write_le32(bytes + 4u, 256u);
    fp = fopen(path, "wb");
    if (fp == NULL) goto done;
    if (fwrite(bytes, 1u, 512u, fp) != 512u || fclose(fp) != 0) goto done;
    if (PortZwProvider_InspectPakFile(path, 512u) != 9) goto done;
    if (PortZwProvider_InspectPakFile(path, 15u) != -1) goto done;
    ok = 1;
done:
    unlink(path);
    rmdir(root);
    return ok;
}

static int test_filesystem_registry(void) {
    char root[] = "/tmp/zw-registry-XXXXXX";
    char folder_a[512], folder_b[512], link_path[512], root_link[512], root_link_slash[520];
    char characters_dir[512], recipes_dir[512], metadata_path[1024];
    PortZwProviderFilesystem filesystem;
    PortZwProviderFolderOps folder_ops;
    PortZwProviderRegistry registry;
    PortZwProviderScanOps scan_ops;
    const PortZwProviderModInfo *mod;
    FILE *fp;
    int ok = 0;
    if (mkdtemp(root) == NULL) return 0;
    snprintf(folder_a, sizeof(folder_a), "%s/A_Fighter", root);
    snprintf(folder_b, sizeof(folder_b), "%s/B_Fighter", root);
    snprintf(link_path, sizeof(link_path), "%s/Linked_Fighter", root);
    snprintf(root_link, sizeof(root_link), "%s_link", root);
    snprintf(characters_dir, sizeof(characters_dir), "%s/characters", root);
    snprintf(recipes_dir, sizeof(recipes_dir), "%s/warrior-recipes", root);
    snprintf(metadata_path, sizeof(metadata_path), "%s/mod.txt", folder_a);
    if (mkdir(folder_a, 0700) != 0 || mkdir(folder_b, 0700) != 0 ||
        mkdir(characters_dir, 0700) != 0 || mkdir(recipes_dir, 0700) != 0) goto done;
    fp = fopen(metadata_path, "wb");
    if (fp == NULL) goto done;
    if (fputs("mode=new\ntemplate=7\n", fp) < 0 || fclose(fp) != 0) {
        unlink(metadata_path);
        goto done;
    }
    if (symlink(folder_a, link_path) != 0) goto done;
    if (!PortZwProvider_InitFilesystemFolderOps(&filesystem, root, &folder_ops) ||
        !PortZwProvider_BuildRegistry(&folder_ops, &registry)) goto done;
    if (registry.count != 2u) goto done;
    /* Android supplies this exact shared root before the game thread starts.
       The environment adapter must not fall back to BT3_MODS_PRIVATE. */
    if (setenv("BT3_MODS", root, 1) != 0 ||
        !PortZwProvider_InitFilesystemFolderOpsFromEnv(&filesystem, &folder_ops) ||
        !PortZwProvider_BuildRegistry(&folder_ops, &registry) ||
        registry.count != 2u ||
        !PortZwProvider_InitSharedRegistry(&filesystem, &registry) ||
        registry.count != 2u) goto done;
    unsetenv("BT3_MODS");
    mod = PortZwProvider_FindMod(&registry, "A_Fighter");
    if (mod == NULL || mod->is_new != 1 || mod->template_fighter != 7) goto done;
    mod = PortZwProvider_FindMod(&registry, "B_Fighter");
    if (mod == NULL || mod->is_new != 0 || mod->target != -1) goto done;
    if (!PortZwProvider_InitFilesystemModScan(&filesystem, root, "A_Fighter", &scan_ops) ||
        scan_ops.resolve_fighter == NULL) goto done;
    if (symlink(root, root_link) != 0) goto done;
    if (PortZwProvider_InitFilesystemModScan(&filesystem, root_link, "A_Fighter", &scan_ops))
        goto done;
    snprintf(root_link_slash, sizeof(root_link_slash), "%s/", root_link);
    if (PortZwProvider_InitFilesystemFolderOps(&filesystem, root_link_slash, &folder_ops) ||
        PortZwProvider_InitFilesystemScan(&filesystem, root_link_slash,
            PORT_ZW_PROVIDER_MODEL_FILE, PORT_ZW_PROVIDER_FACE_FILE,
            PORT_ZW_PROVIDER_DATA_FILE, PORT_ZW_PROVIDER_ROSTER_COUNT,
            NULL, NULL, &scan_ops)) goto done;
    ok = 1;
done:
    unlink(root_link);
    unlink(metadata_path);
    rmdir(folder_a);
    rmdir(folder_b);
    rmdir(characters_dir);
    rmdir(recipes_dir);
    unlink(link_path);
    rmdir(root);
    return ok;
}

static int gStockPartition = -1;
static int gStockFileId = -1;
static int gStockStatus = 1;
int Port_FilePath(int partition_id, int file_id, const char *filename,
                  char *out, int out_capacity) {
    int n;
    (void)filename;
    gStockPartition = partition_id;
    gStockFileId = file_id;
    if (gStockStatus != 1 || out == NULL || out_capacity <= 0) return 0;
    n = snprintf(out, (size_t)out_capacity, "/disc/pzs3us1/%05d.bin", file_id);
    return n > 0 && n < out_capacity ? 1 : 0;
}

static PortZwModelInfo gModels[2];

static int resolve_model(const char *donor, const PortZwModelInfo **model, void *context) {
    (void)context;
    if ((strcmp(donor, "Trunks:2") == 0 || strcmp(donor, "Trunks, costume 2") == 0)) {
        *model = &gModels[0];
        return 1;
    }
    if (strcmp(donor, "Future Trunks") == 0) {
        *model = &gModels[1];
        return 1;
    }
    if (strcmp(donor, "Goku, costume 3") == 0) {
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
        strcmp(donor->name, "Goku") == 0 &&
        (donor->costume == 0u || donor->costume == 3u)) {
        *model = &gModels[1];
        return 1;
    }
    if (donor->kind == PORT_ZW_RECIPE_DONOR_ROSTER &&
        strcmp(donor->name, "Trunks") == 0 && donor->costume == 2u) {
        *model = &gModels[0];
        return 1;
    }
    if (donor->kind == PORT_ZW_RECIPE_DONOR_ROSTER &&
        strcmp(donor->name, "Future Trunks") == 0 && donor->costume == 0u) {
        *model = &gModels[1];
        return 1;
    }
    if (donor->kind == PORT_ZW_RECIPE_DONOR_ROSTER &&
        strcmp(donor->name, "Raditz") == 0 && donor->costume == 1u) {
        *model = &gModels[1];
        return 1;
    }
    if (donor->kind == PORT_ZW_RECIPE_DONOR_ROSTER &&
        strcmp(donor->name, "Vegeta") == 0 && donor->costume == 0u) {
        *model = &gModels[1];
        return 1;
    }
    return 0;
}


typedef struct ProviderScanEntry {
    const char *name;
    int directory;
    int symlink;
    uint64_t size;
} ProviderScanEntry;
static int gScanInvalidEntryFlag = 0;
static int provider_scan_list(void *context, const char *directory, uint32_t index,
                              char *name, size_t capacity, int *is_directory,
                              int *is_symlink, uint64_t *size_bytes) {
    static const ProviderScanEntry root[] = {
        {"Goku_1p.pak",0,0,100u}, {"sub",1,0,0u},
        {"linked",1,1,0u}, {"Goku_2p.pak",0,0,100u},
        {"Face(760).unk",0,0,100u}, {"Goku_img.unk",0,0,100u}
    };
    static const ProviderScanEntry sub[] = {
        {"Goku_anm.pak",0,0,200u}, {"Vegeta_1p.pak",0,0,100u}
    };
    const ProviderScanEntry *entry;
    (void)context;
    if (strcmp(directory, "sub") == 0) {
        if (index >= sizeof(sub)/sizeof(sub[0])) return 0;
        entry = &sub[index];
    } else if (directory[0] == '\0') {
        if (index >= sizeof(root)/sizeof(root[0])) return 0;
        entry = &root[index];
    } else return -1;
    if (strlen(entry->name) >= capacity) return -1;
    strcpy(name, entry->name);
    *is_directory=entry->directory; *is_symlink=entry->symlink;
    if (gScanInvalidEntryFlag && index == 0u && directory[0] == '\0') *is_directory = 2;
    *size_bytes=entry->size;
    return 1;
}
static int provider_scan_inspect(void *context, const char *path,
                                 const char *filename, uint64_t size_bytes) {
    (void)context; (void)path; (void)size_bytes;
    if (strstr(filename, "anm") != NULL) return 8;
    if (strstr(filename, "Face") != NULL) return 10;
    if (strstr(filename, "_img") != NULL) return -1;
    return 0;
}
static int gScanResolveStatus = 1;
static int provider_scan_fighter_id(void *context, const char *filename,
                                    int archive_index, int *fighter_id) {
    (void)context; (void)archive_index;
    if (strstr(filename, "Goku") != NULL) *fighter_id=7;
    else if (strstr(filename, "Vegeta") != NULL) *fighter_id=8;
    else return 0;
    return gScanResolveStatus;
}

static int gModFileStatus;
static int gLastStockFighter;
static uint32_t gLastStockKind;
static uint32_t gModFileKind;
static uint32_t gModCalls[4];
static uint32_t gModCallCount;

typedef struct ProviderFolderFixture {
    const char *names[4];
    const char *metadata[4];
} ProviderFolderFixture;

static int provider_list_folder(void *context, uint32_t index, char *folder, size_t capacity) {
    ProviderFolderFixture *fixture = (ProviderFolderFixture *)context;
    int n;
    if (index >= 4u || fixture->names[index] == NULL) return 0;
    n = snprintf(folder, capacity, "%s", fixture->names[index]);
    return n > 0 && (size_t)n < capacity ? 1 : -1;
}

static int provider_read_metadata(void *context, const char *folder,
                                  void *buffer, size_t capacity, size_t *size) {
    ProviderFolderFixture *fixture = (ProviderFolderFixture *)context;
    uint32_t i;
    for (i = 0u; i < 4u && fixture->names[i] != NULL; ++i) {
        if (strcmp(fixture->names[i], folder) == 0) {
            if (fixture->metadata[i] == NULL) return 0;
            *size = strlen(fixture->metadata[i]);
            if (*size > capacity) return -1;
            memcpy(buffer, fixture->metadata[i], *size);
            return 1;
        }
    }
    return -1;
}

static int provider_roster(void *context, const char *name, int *fighter_id) {
    (void)context;
    if (strcmp(name, "Goku") != 0 || fighter_id == NULL) return 0;
    *fighter_id = 7;
    return 1;
}
static int provider_inspect_mod(void *context, const char *folder,
                                const char *building, PortZwProviderModInfo *out) {
    (void)context;
    if (folder == NULL || out == NULL || strcmp(folder, "Test Fighter") != 0 ||
        (building != NULL && strcmp(folder, building) == 0)) return 0;
    strcpy(out->folder, folder);
    out->is_new = 1;
    out->template_fighter = 12;
    out->chara = 5;
    return 1;
}
static int provider_mod_file(void *context, const char *folder, uint32_t kind,
                             char *path, size_t capacity) {
    (void)context;
    if (strcmp(folder, "Test Fighter") != 0) return -1;
    if (gModCallCount < 4u) gModCalls[gModCallCount++] = kind;
    if (kind != gModFileKind) return 0;
    if (gModFileStatus == 1) {
        if (capacity < 18u) return -1;
        strcpy(path, "mods/custom.pak");
    }
    return gModFileStatus;
}
static int provider_stock_file(void *context, int fighter_id, uint32_t kind,
                               char *path, size_t capacity) {
    int n;
    (void)context;
    gLastStockFighter = fighter_id;
    gLastStockKind = kind;
    n = snprintf(path, capacity, "stock/%d/%u.bin", fighter_id, kind);
    return n > 0 && (size_t)n < capacity;
}

static int write_test_model_pak(const char *path) {
    unsigned char bytes[1024];
    FILE *fp;
    memset(bytes, 0, sizeof(bytes));
    test_write_le32(bytes, 200u);
    test_write_le32(bytes + 4u, 900u);
    fp = fopen(path, "wb");
    if (fp == NULL) return 0;
    if (fwrite(bytes, 1u, sizeof(bytes), fp) != sizeof(bytes)) {
        fclose(fp);
        return 0;
    }
    return fclose(fp) == 0;
}

static int test_filesystem_provider(void) {
    char root[] = "/tmp/zw-provider-XXXXXX";
    char goku_dir[512] = {0}, batch_dir[512] = {0};
    char file_path[1024] = {0}, metadata_path[1024] = {0};
    char resolved_path[512];
    PortZwProviderFilesystemModContext context;
    PortZwProvider provider;
    PortZwRecipeDonorIdentity donor;
    PortZwProviderModInfo info;
    int fighter_id = -1;
    int ok = 0;
    if (mkdtemp(root) == NULL) return 0;
    snprintf(goku_dir, sizeof(goku_dir), "%s/GokuMod", root);
    snprintf(batch_dir, sizeof(batch_dir), "%s/BatchMod", root);
    if (mkdir(goku_dir, 0700) != 0 || mkdir(batch_dir, 0700) != 0) goto done;
    snprintf(file_path, sizeof(file_path), "%s/Goku_0_1p.pak", goku_dir);
    if (!write_test_model_pak(file_path)) goto done;
    snprintf(metadata_path, sizeof(metadata_path), "%s/mod.txt", goku_dir);
    {
        FILE *fp = fopen(metadata_path, "wb");
        if (fp == NULL) goto done;
        if (fputs("mode=new\ntemplate=0\n", fp) < 0 || fclose(fp) != 0) goto done;
    }
    snprintf(file_path, sizeof(file_path), "%s/Goku_0_1p.pak", batch_dir);
    if (!write_test_model_pak(file_path)) goto done;
    snprintf(file_path, sizeof(file_path), "%s/Vegeta_0_1p.pak", batch_dir);
    if (!write_test_model_pak(file_path)) goto done;
    if (!PortZwProvider_InitFilesystemProvider(&context, root, &provider)) goto done;
    if (provider.context != &context || provider.resolve_roster == NULL ||
        provider.inspect_mod == NULL || provider.mod_file == NULL ||
        provider.stock_file == NULL) goto done;
    if (provider.resolve_roster(provider.context, "Goku (Early)", &fighter_id) != 1 ||
        fighter_id != 0) goto done;
    if (!PortZwProvider_FilesystemInspectMod(&context, "GokuMod", NULL, &info) ||
        info.is_new != 1 || info.template_fighter != 0 || info.chara != 0) goto done;
    if (PortZwProvider_FilesystemInspectMod(&context, "GokuMod", "GokuMod", &info))
        goto done;
    if (!PortZwRecipe_ParseDonorIdentity("mod/GokuMod", &donor) ||
        !PortZwProvider_ResolveResource(&provider, &donor, NULL, 0u,
                                        resolved_path, sizeof(resolved_path)) ||
        strstr(resolved_path, "GokuMod/Goku_0_1p.pak") == NULL) goto done;
    if (PortZwProvider_FilesystemInspectMod(&context, "BatchMod", NULL, &info))
        goto done;
    ok = 1;
done:
    if (metadata_path[0] != '\0') unlink(metadata_path);
    if (file_path[0] != '\0') unlink(file_path);
    if (goku_dir[0] != '\0') {
        snprintf(file_path, sizeof(file_path), "%s/Goku_0_1p.pak", goku_dir);
        unlink(file_path);
        rmdir(goku_dir);
    }
    if (batch_dir[0] != '\0') {
        snprintf(file_path, sizeof(file_path), "%s/Goku_0_1p.pak", batch_dir);
        unlink(file_path);
        snprintf(file_path, sizeof(file_path), "%s/Vegeta_0_1p.pak", batch_dir);
        unlink(file_path);
        rmdir(batch_dir);
    }
    rmdir(root);
    return ok;
}

int main(void) {
    {
        PortZwProviderStockArchive archive;
        char path[512] = "preserve";
        memset(&archive, 0, sizeof(archive));
        archive.model_file = PORT_ZW_PROVIDER_MODEL_FILE;
        archive.face_file = PORT_ZW_PROVIDER_FACE_FILE;
        archive.data_file = PORT_ZW_PROVIDER_DATA_FILE;
        archive.fighter_count = PORT_ZW_PROVIDER_ROSTER_COUNT;
        gStockStatus = 1;
        CHECK(PortZwProvider_StockFileFromArchive(&archive, 7, 8u, path, sizeof(path)));
        CHECK(gStockPartition == 1);
        CHECK(gStockFileId == (int)(PORT_ZW_PROVIDER_MODEL_FILE + 7u * 10u + 8u - 1u));
        CHECK(strstr(path, "pzs3us1") != NULL);
        CHECK(PortZwProvider_StockFileFromArchive(&archive, 7, 10u, path, sizeof(path)));
        CHECK(gStockFileId == (int)(PORT_ZW_PROVIDER_FACE_FILE + 7u - 1u));
        CHECK(PortZwProvider_StockFileFromArchive(&archive, 7, 11u, path, sizeof(path)));
        CHECK(gStockFileId == (int)(PORT_ZW_PROVIDER_DATA_FILE + 7u * 2u - 1u));
        CHECK(PortZwProvider_StockFileFromArchive(&archive, 7, 12u, path, sizeof(path)));
        CHECK(gStockFileId == (int)(PORT_ZW_PROVIDER_DATA_FILE + 7u * 2u + 1u - 1u));
        strcpy(path, "preserve");
        CHECK(!PortZwProvider_StockFileFromArchive(&archive, 7, 13u, path, sizeof(path)));
        CHECK(strcmp(path, "preserve") == 0);
        CHECK(!PortZwProvider_StockFileFromArchive(&archive,
              (int)PORT_ZW_PROVIDER_ROSTER_COUNT, 0u, path, sizeof(path)));
        CHECK(strcmp(path, "preserve") == 0);
        gStockStatus = 0;
        CHECK(PortZwProvider_StockFileFromArchive(&archive, 7, 8u, path, sizeof(path)));
        CHECK(strcmp(path, "@afs:1502") == 0);
        gStockStatus = 1;

        /* The global AFS ID space crosses from pzs3us1 to pzs3us2. */
        archive.model_file = 0xD48u;
        archive.fighter_count = 1u;
        strcpy(path, "preserve");
        CHECK(PortZwProvider_StockFileFromArchive(&archive, 0, 0u, path, sizeof(path)));
        CHECK(gStockPartition == 2);
        CHECK(gStockFileId == 0);
        gStockStatus = 0;
        CHECK(PortZwProvider_StockFileFromArchive(&archive, 0, 0u, path, sizeof(path)));
        CHECK(strcmp(path, "@afs:3400") == 0);
        gStockStatus = 1;
    }
    {
        int fighter_id = -99;
        CHECK(PortZwProvider_ResolveRosterFilename(NULL, "Goku_0_1p.pak", -1, &fighter_id) == 1);
        CHECK(fighter_id == 0);
        fighter_id = -99;
        CHECK(PortZwProvider_ResolveRosterName(NULL, "Goku (Early)", &fighter_id) == 1);
        CHECK(fighter_id == 0);
        fighter_id = -99;
        CHECK(PortZwProvider_ResolveRosterName(NULL, "goku_0", &fighter_id) == 1);
        CHECK(fighter_id == 0);
        fighter_id = -99;
        CHECK(PortZwProvider_ResolveRosterName(NULL, "0", &fighter_id) == 1);
        CHECK(fighter_id == 0);
        fighter_id = -99;
        CHECK(PortZwProvider_ResolveRosterName(NULL, "161", &fighter_id) == 0);
        CHECK(fighter_id == -99);
        CHECK(PortZwProvider_ResolveRosterName(NULL,
              "999999999999999999999999999999999999999999999999999999999999999999999999999999999999999999999999",
              &fighter_id) == 0);
        CHECK(fighter_id == -99);
        CHECK(PortZwProvider_ResolveRosterName(NULL, "Unknown Fighter", &fighter_id) == 0);
        CHECK(fighter_id == -99);
    }
    CHECK(test_filesystem_scan());
    CHECK(test_filesystem_registry());
    CHECK(test_filesystem_provider());
    CHECK(test_provider_pak_classification());
    {
        int fighter_id = -99;
        CHECK(PortZwProvider_ResolveRosterFilename(NULL, "goku_0_1p.pak", -1,
                                                    &fighter_id) == 1);
        CHECK(fighter_id == 0);
        fighter_id = -99;
        CHECK(PortZwProvider_ResolveRosterFilename(NULL, "GT_Goku_0_1p.unk", -1,
                                                    &fighter_id) == 1);
        CHECK(fighter_id >= 0 && fighter_id < (int)PORT_ZW_PROVIDER_ROSTER_COUNT);
        fighter_id = -99;
        CHECK(PortZwProvider_ResolveRosterFilename(NULL, "not_a_roster_fighter.pak", -1,
                                                    &fighter_id) == 0);
        CHECK(fighter_id == -99);
    }
    {
        PortZwProviderFilesystem filesystem;
        PortZwProviderScanOps scan_ops;
        CHECK(PortZwProvider_InitFilesystemScan(&filesystem, ".", PORT_ZW_PROVIDER_MODEL_FILE,
              PORT_ZW_PROVIDER_FACE_FILE, PORT_ZW_PROVIDER_DATA_FILE,
              PORT_ZW_PROVIDER_ROSTER_COUNT, filesystem_test_resolver, NULL, &scan_ops));
        CHECK(scan_ops.context == &filesystem);
        CHECK(scan_ops.list_entry != NULL);
        CHECK(scan_ops.inspect_content != NULL);
        CHECK(scan_ops.resolve_fighter != NULL);
        CHECK(!PortZwProvider_InitFilesystemScan(&filesystem,
              "this-z-warriors-root-must-not-exist", PORT_ZW_PROVIDER_MODEL_FILE,
              PORT_ZW_PROVIDER_FACE_FILE, PORT_ZW_PROVIDER_DATA_FILE,
              PORT_ZW_PROVIDER_ROSTER_COUNT, filesystem_test_resolver, NULL, &scan_ops));
        CHECK(PortZwProvider_InitFilesystemScan(&filesystem, ".",
              PORT_ZW_PROVIDER_MODEL_FILE, PORT_ZW_PROVIDER_FACE_FILE,
              PORT_ZW_PROVIDER_DATA_FILE, PORT_ZW_PROVIDER_ROSTER_COUNT, NULL, NULL, &scan_ops));
    }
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
            CHECK(core.body[0] != 0 && core.moves[0] != 0);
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
        CHECK(PortZwRecipe_Set(&recipe, "hair", "Trunks, costume 2"));
        CHECK(PortZwRecipe_Set(&recipe, "+hair", "Future Trunks"));
        CHECK(strcmp(PortZwRecipe_GetPartDonor(&recipe, 0u, 0), "Trunks, costume 2") == 0);
        CHECK(strcmp(PortZwRecipe_GetPartDonor(&recipe, 0u, 1), "Future Trunks") == 0);
        CHECK(PortZwRecipe_GetPartDonor(&recipe, 12u, 0) == NULL);
        CHECK(PortZwRecipe_Set(&recipe, "head", "mod/My Custom Fighter, costume 2"));
        CHECK(PortZwRecipe_Set(&recipe, "+head", "Goku, costume 3"));
        {
            PortZwComposeDonor typed[PORT_ZW_SLOT_COUNT];
            CHECK(PortZwRecipe_ResolveDonorsTyped(&recipe, resolve_typed_model, NULL, typed));
            CHECK(typed[PORT_ZW_SLOT_HEAD].selected == 1);
            CHECK(typed[PORT_ZW_SLOT_HAIR].selected == 1);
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
        CHECK(PortZwRecipe_Remove(&recipe, "+head"));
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
    CHECK(PortZwRecipe_Get(&reparsed, "+head") == NULL);
    {
        PortZwRecipe minimal;
        PortZwComposeDonor minimal_donors[PORT_ZW_SLOT_COUNT];
        const PortZwModelInfo *minimal_body = NULL;
        uint32_t minimal_costume = 0u;
        CHECK(PortZwRecipe_Parse("", 0u, &minimal));
        CHECK(PortZwRecipe_Set(&minimal, "body", "Goku, costume 2"));
        CHECK(PortZwRecipe_Set(&minimal, "hair", "vegeta"));
        CHECK(PortZwRecipe_Set(&minimal, "+hair", "Raditz, costume 1"));
        CHECK(PortZwRecipe_BuildDonors(&minimal, catalogue,
              sizeof(catalogue) / sizeof(catalogue[0]),
              &minimal_body, &minimal_costume, minimal_donors));
        CHECK(minimal_body == &body_model && minimal_costume == 2u);
    }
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
    {
        PortZwProvider provider;
        PortZwRecipeDonorIdentity donor;
        char path[128];
        memset(&provider, 0, sizeof(provider));
        provider.resolve_roster = provider_roster;
        provider.inspect_mod = provider_inspect_mod;
        provider.mod_file = provider_mod_file;
        provider.stock_file = provider_stock_file;

        {
            static const char metadata[] = "# creator metadata\r\nmode=new\ntarget=8\ntemplate=12\nvoice=4\n";
            PortZwProviderModInfo parsed;
            CHECK(PortZwProvider_ParseModMetadata("Test Fighter", metadata,
                                                   sizeof(metadata) - 1u, &parsed));
            CHECK(parsed.is_new == 1 && parsed.target == 8 &&
                  parsed.template_fighter == 12 && parsed.chara == -1);
            CHECK(!PortZwProvider_ParseModMetadata("../escape", metadata,
                                                    sizeof(metadata) - 1u, &parsed));
            CHECK(!PortZwProvider_ParseModMetadata("Test Fighter", "mode=unknown\n",
                                                    sizeof("mode=unknown\n") - 1u, &parsed));
        }

        {
            ProviderFolderFixture fixture = {
                {"Test Fighter", "Replacement", NULL, NULL},
                {"mode=new\ntemplate=12\n", "mode=replace\ntarget=7\n", NULL, NULL}
            };
            PortZwProviderFolderOps ops;
            PortZwProviderRegistry registry;
            ops.context = &fixture;
            ops.list_folder = provider_list_folder;
            ops.read_metadata = provider_read_metadata;
            CHECK(PortZwProvider_BuildRegistry(&ops, &registry));
            CHECK(registry.count == 2u);
            CHECK(PortZwProvider_FindMod(&registry, "Test Fighter") != NULL);
            CHECK(PortZwProvider_FindMod(&registry, "Test Fighter")->template_fighter == 12);
            CHECK(PortZwProvider_FindMod(&registry, "Replacement")->target == 7);
            CHECK(PortZwProvider_FindMod(&registry, "replacement") == NULL);
            fixture.names[2] = "../escape";
            fixture.names[3] = NULL;
            CHECK(!PortZwProvider_BuildRegistry(&ops, &registry));
        }

        {
            int fighter = -1, legacy_kind = -1;
            uint32_t kind = 99u;
            CHECK(PortZwProvider_MapArchiveIndexWithLayout(0x590u - 1u, 0x590u,
                                                  0x2f9u, 8u, 161u,
                                                  &fighter, &kind));
            CHECK(fighter == 0 && kind == 0u);
            CHECK(PortZwProvider_MapArchiveIndexWithLayout(0x590u + 6u, 0x590u,
                                                  0x2f9u, 8u, 161u,
                                                  &fighter, &kind));
            CHECK(fighter == 0 && kind == 7u);
            CHECK(PortZwProvider_MapArchiveIndexWithLayout(0x2f9u - 1u, 0x590u,
                                                  0x2f9u, 8u, 161u,
                                                  &fighter, &kind));
            CHECK(fighter == 0 && kind == 10u);
            CHECK(PortZwProvider_MapArchiveIndexWithLayout(7u, 0x590u,
                                                  0x2f9u, 8u, 161u,
                                                  &fighter, &kind));
            CHECK(fighter == 0 && kind == 11u);
            CHECK(!PortZwProvider_MapArchiveIndex(-1, -1, &fighter, &legacy_kind));
        }



        {
            PortZwProviderScanOps scan_ops;
            PortZwProviderScanResult scan_result;
            memset(&scan_ops, 0, sizeof(scan_ops));
            scan_ops.list_entry = provider_scan_list;
            scan_ops.inspect_content = provider_scan_inspect;
            scan_ops.resolve_fighter = provider_scan_fighter_id;
            scan_ops.model_file = 0x590u;
            scan_ops.face_file = 0x2f9u;
            scan_ops.data_file = 8u;
            scan_ops.fighter_count = 161u;
            memset(&scan_result, 0, sizeof(scan_result));
            CHECK(PortZwProvider_ScanMod(&scan_ops, &scan_result));
            CHECK(scan_result.fighter_count == 2u);
            CHECK(scan_result.entries_seen == 8u);
            CHECK(scan_result.fighters[0].fighter_id == 7);
            CHECK(strcmp(scan_result.fighters[0].files[0], "Goku_1p.pak") == 0);
            CHECK(strcmp(scan_result.fighters[0].files[1], "Goku_2p.pak") == 0);
            CHECK(strcmp(scan_result.fighters[0].files[8], "sub/Goku_anm.pak") == 0);
            CHECK(scan_result.fighters[1].fighter_id == 8);
            CHECK(strcmp(scan_result.fighters[1].files[0], "sub/Vegeta_1p.pak") == 0);
            /* Archive-indexed face files are inference-only, never imported as model resources. */
            CHECK(scan_result.fighters[0].files[10][0] == 0);
            /* An image-looking extension is not accepted until the adapter validates its payload. */
            strcpy(scan_result.fighters[0].files[0], "preserve");
            scan_ops.list_entry = NULL;
            CHECK(!PortZwProvider_ScanMod(&scan_ops, &scan_result));
            CHECK(strcmp(scan_result.fighters[0].files[0], "preserve") == 0);
            scan_ops.list_entry = provider_scan_list;
            gScanResolveStatus = 2; /* callbacks must return exactly 1 for success */
            CHECK(!PortZwProvider_ScanMod(&scan_ops, &scan_result));
            CHECK(strcmp(scan_result.fighters[0].files[0], "preserve") == 0);
            gScanResolveStatus = 1;
            gScanInvalidEntryFlag = 1;
            CHECK(!PortZwProvider_ScanMod(&scan_ops, &scan_result));
            CHECK(strcmp(scan_result.fighters[0].files[0], "preserve") == 0);
            gScanInvalidEntryFlag = 0;
        }

        {
            int classified = -1;
            CHECK(PortZwProvider_InspectPakFile("missing-z-warriors-test.pak", 0u) == -1);
            CHECK(PortZwProvider_ClassifyResource("Goku_1p.pak", 0, 0u, &classified));
            CHECK(classified == 0);
            CHECK(PortZwProvider_ClassifyResource("Goku_3p_dmg.pak", 0, 0u, &classified));
            CHECK(classified == 6);
            CHECK(PortZwProvider_ClassifyResource("fighter_anm.pak", 8, 0u, &classified));
            CHECK(classified == 8);
            CHECK(PortZwProvider_ClassifyResource("face_img.unk", -1, 0u, &classified));
            CHECK(classified == 10);
            CHECK(!PortZwProvider_ClassifyResource("unknown_model.pak", 0, 15u, &classified));
            CHECK(!PortZwProvider_ClassifyResource("fighter_voice.pak", -1, 0u, &classified));
            CHECK(!PortZwProvider_ClassifyResource("fighter_anm.txt", -1, 0u, &classified));
        }

        {
            int fighter = -1, kind = -99;
            CHECK(PortZwProvider_MapArchiveIndex(0x590 - 1, 0, &fighter, &kind));
            CHECK(fighter == 0 && kind == 0);
            CHECK(PortZwProvider_MapArchiveIndex(0x590 + 6 - 1, 0, &fighter, &kind));
            CHECK(fighter == 0 && kind == 6);
            CHECK(PortZwProvider_MapArchiveIndex(0x590 + 18 - 1, 8, &fighter, &kind));
            CHECK(fighter == 1 && kind == 8);
            CHECK(PortZwProvider_MapArchiveIndex(0x2f9 - 1, -1, &fighter, &kind));
            CHECK(fighter == 0 && kind == 10);
            CHECK(PortZwProvider_MapArchiveIndex(8 - 1, -1, &fighter, &kind));
            CHECK(fighter == 0 && kind == -1);
            CHECK(!PortZwProvider_MapArchiveIndex(0x590 + 8 - 1, 0, &fighter, &kind));
            CHECK(!PortZwProvider_MapArchiveIndex(0x590 + 1610, 0, &fighter, &kind));
        }

        CHECK(PortZwRecipe_ParseDonorIdentity("Goku, costume 3", &donor));
        CHECK(PortZwProvider_ResolveResource(&provider, &donor, NULL, 6u,
                                             path, sizeof(path)));
        CHECK(strcmp(path, "stock/7/6.bin") == 0);
        CHECK(gLastStockFighter == 7 && gLastStockKind == 6u);

        CHECK(PortZwRecipe_ParseDonorIdentity("mod/Test Fighter, costume 2", &donor));
        gModFileStatus = 1;
        gModFileKind = 5u;
        gModCallCount = 0u;
        CHECK(PortZwProvider_ResolveResource(&provider, &donor, "Another Fighter", 5u,
                                             path, sizeof(path)));
        CHECK(strcmp(path, "mods/custom.pak") == 0);

        CHECK(PortZwRecipe_ParseDonorIdentity("mod/Test Fighter", &donor));
        gModFileStatus = 0;
        gModFileKind = 6u;
        gModCallCount = 0u;
        CHECK(PortZwProvider_ResolveResource(&provider, &donor, NULL, 6u,
                                             path, sizeof(path)));
        CHECK(strcmp(path, "stock/12/6.bin") == 0);
        CHECK(gLastStockFighter == 12 && gLastStockKind == 6u);

        /* Damaged kind 6 tries 6, then undamaged kind 2, then base kind 0. */
        gModFileStatus = 1;
        gModFileKind = 0u;
        gModCallCount = 0u;
        CHECK(PortZwProvider_ResolveResource(&provider, &donor, NULL, 6u,
                                             path, sizeof(path)));
        CHECK(strcmp(path, "mods/custom.pak") == 0);
        CHECK(gModCallCount == 3u && gModCalls[0] == 6u &&
              gModCalls[1] == 2u && gModCalls[2] == 0u);

        gModFileStatus = -1;
        gModFileKind = 6u;
        gModCallCount = 0u;
        strcpy(path, "unchanged");
        CHECK(!PortZwProvider_ResolveResource(&provider, &donor, NULL, 6u,
                                              path, sizeof(path)));
        CHECK(strcmp(path, "unchanged") == 0);
        gModFileStatus = 0;
        CHECK(!PortZwProvider_ResolveResource(&provider, &donor, "Test Fighter", 6u,
                                              path, sizeof(path)));
        CHECK(!PortZwProvider_ResolveResource(&provider, &donor, NULL, 13u,
                                              path, sizeof(path)));
    }
    CHECK(!PortZwRecipe_Set(&reparsed, "bad=key", "x"));
    CHECK(!PortZwRecipe_Set(&reparsed, "valid", "line\nbreak"));
    CHECK(!PortZwRecipe_Write(&reparsed, output, 1u, &output_size));
    puts("Z Warriors recipe tests passed.");
    return 0;
}
