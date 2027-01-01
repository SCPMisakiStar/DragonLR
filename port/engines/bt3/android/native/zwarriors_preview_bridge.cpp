#include <jni.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "sys/file.h"
#include "sys/heap.h"
#include "plat_zw_recipe.h"
#include "plat_zw_provider.h"
#include "plat_zw_runtime.h"
#include "studio_preview_bridge.h"

/* libmain is a launcher-side process and does not link the game's ADXF runtime.
   Its stock-resource bridge reads the engine's already-extracted pzs3usN files. */
static int preview_ensure_directory(const char *path) {
    struct stat st;
    if (lstat(path, &st) == 0)
        return S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode);
    if (errno != ENOENT || mkdir(path, 0700) != 0) return 0;
    return lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode);
}

static int preview_write_cache(const char *path, const uint8_t *bytes, size_t size) {
    int fd;
    size_t offset = 0u;
    struct stat st;
    if (lstat(path, &st) == 0)
        return S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode) &&
               (uint64_t)st.st_size == size;
    if (errno != ENOENT) return 0;
    fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) return 0;
    while (offset < size) {
        ssize_t written = write(fd, bytes + offset, size - offset);
        if (written <= 0) { close(fd); unlink(path); return 0; }
        offset += (size_t)written;
    }
    {
        int sync_result = fsync(fd);
        int close_result = close(fd);
        if (sync_result != 0 || close_result != 0) { unlink(path); return 0; }
    }
    return 1;
}

static int preview_stock_path(int partition, int file_index, char *out, size_t cap) {
    const char *root = getenv("BT3_DATA");
    const char *mods = getenv("BT3_MODS");
    struct stat st;
    int n;
    if (root == NULL || root[0] == '\0' || partition < 1 || partition > 2 ||
        file_index < 0 || out == NULL || cap == 0u) return 0;
    n = snprintf(out, cap, "%s/pzs3us%d/%05d.bin", root, partition, file_index);
    if (n >= 0 && (size_t)n < cap && lstat(out, &st) == 0 &&
        S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode)) return 1;
    n = snprintf(out, cap, "%s/disc/DATA/pzs3us%d/%05d.bin",
                 root, partition, file_index);
    if (n >= 0 && (size_t)n < cap && lstat(out, &st) == 0 &&
        S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode)) return 1;

    /* If the installer kept the original AFS instead of extracted loose files,
       extract only the requested stock entry into a private, bounded cache. */
    if (mods != NULL && mods[0] != '\0') {
        char cache_root[1024], cache_part[1200], afs_name[32];
        struct stat mods_stat;
        uint8_t *bytes = NULL;
        if (lstat(mods, &mods_stat) != 0 || !S_ISDIR(mods_stat.st_mode) ||
            S_ISLNK(mods_stat.st_mode)) return 0;
        uint32_t size = 0u;
        n = snprintf(cache_root, sizeof(cache_root), "%s/.zwafs-cache", mods);
        if (n < 0 || (size_t)n >= sizeof(cache_root) ||
            !preview_ensure_directory(cache_root)) return 0;
        n = snprintf(cache_part, sizeof(cache_part), "%s/pzs3us%d", cache_root, partition);
        if (n < 0 || (size_t)n >= sizeof(cache_part) ||
            !preview_ensure_directory(cache_part)) return 0;
        n = snprintf(out, cap, "%s/%05d.bin", cache_part, file_index);
        if (n < 0 || (size_t)n >= cap) return 0;
        if (lstat(out, &st) == 0)
            return S_ISREG(st.st_mode) && !S_ISLNK(st.st_mode);
        snprintf(afs_name, sizeof(afs_name), "PZS3US%d.AFS", partition);
        if (!StudioPreview_ExtractAfsEntry(root, afs_name, file_index,
                                           &bytes, &size)) return 0;
        int ok = size > 0u && preview_write_cache(out, bytes, size);
        free(bytes);
        return ok;
    }
    return 0;
}

extern "C" int Port_FilePath(int ptid, int flid, const char *fname,
                              char *out, int out_capacity) {
    (void)fname;
    return out_capacity > 0 &&
        preview_stock_path(ptid, flid, out, (size_t)out_capacity) ? 1 : 0;
}

static int preview_file_id_path(int file_id, char *out, size_t cap) {
    int partition, index;
    if (file_id <= 0) return 0;
    if (file_id < FILE_PT2_FIRST_ID) {
        partition = 1;
        index = file_id - FILE_PT1_FIRST_ID;
    } else {
        partition = 2;
        index = file_id - FILE_PT2_FIRST_ID;
    }
    return preview_stock_path(partition, index, out, cap);
}

extern "C" s32 File_GetSize(s32 file_id) {
    char path[1024];
    struct stat st;
    uint64_t padded;
    if (!preview_file_id_path(file_id, path, sizeof(path)) ||
        stat(path, &st) != 0 || st.st_size <= 0) return -1;
    padded = ((uint64_t)st.st_size + FILE_SECTOR_SIZE - 1u) &
             ~((uint64_t)FILE_SECTOR_SIZE - 1u);
    return padded <= 0x7fffffffu ? (s32)padded : -1;
}

extern "C" void *File_LoadSync(s32 file_id, void *buffer, s32 unused) {
    char path[1024];
    FILE *fp;
    struct stat st;
    s32 padded = File_GetSize(file_id);
    void *dst = buffer;
    size_t got;
    (void)unused;
    if (padded <= 0 || !preview_file_id_path(file_id, path, sizeof(path)) ||
        stat(path, &st) != 0 || st.st_size <= 0 || st.st_size > padded) return NULL;
    fp = fopen(path, "rb");
    if (fp == NULL) return NULL;
    if (dst == NULL) {
        dst = malloc((size_t)padded);
        if (dst == NULL) { fclose(fp); return NULL; }
    }
    memset(dst, 0, (size_t)padded);
    got = fread(dst, 1u, (size_t)st.st_size, fp);
    {
        int failed = ferror(fp);
        if (fclose(fp) != 0) failed = 1;
        if (failed || got != (size_t)st.st_size) {
            if (buffer == NULL) free(dst);
            return NULL;
        }
    }
    return dst;
}

extern "C" void Heap_Free(void *ptr) { free(ptr); }

static bool get_string(JNIEnv *env, jstring value, std::string &out) {
    if (value == NULL) return false;
    const char *chars = env->GetStringUTFChars(value, NULL);
    if (chars == NULL) return false;
    out.assign(chars);
    env->ReleaseStringUTFChars(value, chars);
    return true;
}

static std::string json_escape(const std::string &value) {
    std::string out;
    out.reserve(value.size() + 16u);
    for (unsigned char ch : value) {
        if (ch == '"' || ch == '\\') { out.push_back('\\'); out.push_back((char)ch); }
        else if (ch < 0x20u) {
            char escaped[7];
            snprintf(escaped, sizeof(escaped), "\\u%04x", (unsigned)ch);
            out += escaped;
        } else out.push_back((char)ch);
    }
    return out;
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_dragonlr_bt3_ZWarriorsPreviewNative_nativeInstallRecipePackage(
    JNIEnv *env, jclass, jstring jRecipeText, jstring jPackageId,
    jstring jDisplayName, jstring jDataDir, jstring jModsDir) {
    std::string recipe_text, package_id, display_name, data_dir, mods_dir;
    PortZwRecipe recipe;
    PortZwRecipeCore core;
    PortZwRecipeDonorIdentity moves;
    uint32_t runtime_id = 0u;
    int moves_id = -1;
    char characters_root[1024];
    char model_path[1536];
    char result[2048];
    int n;
    if (!get_string(env, jRecipeText, recipe_text) ||
        !get_string(env, jPackageId, package_id) ||
        !get_string(env, jDisplayName, display_name) ||
        !get_string(env, jDataDir, data_dir) ||
        !get_string(env, jModsDir, mods_dir) ||
        recipe_text.empty() || recipe_text.size() > PORT_ZW_PROVIDER_METADATA_CAPACITY ||
        data_dir.empty() || mods_dir.empty() ||
        setenv("BT3_DATA", data_dir.c_str(), 1) != 0 ||
        setenv("BT3_MODS", mods_dir.c_str(), 1) != 0) return NULL;
    n = snprintf(characters_root, sizeof(characters_root), "%s/characters", mods_dir.c_str());
    if (n < 0 || (size_t)n >= sizeof(characters_root) ||
        setenv("BT3_CHARACTERS", characters_root, 1) != 0) return NULL;
    memset(&recipe, 0, sizeof(recipe));
    if (!PortZwRecipe_Parse(recipe_text.data(), recipe_text.size(), &recipe) ||
        !PortZwRecipe_ResolveCore(&recipe, &core, NULL) ||
        !PortZwRecipe_ParseDonorIdentity(core.moves, &moves) ||
        moves.kind != PORT_ZW_RECIPE_DONOR_ROSTER ||
        !PortZwProvider_ResolveRosterName(NULL, moves.name, &moves_id) ||
        !PortZwRuntime_InstallRecipePackageFromAndroid(&recipe,
            package_id.c_str(), display_name.c_str(), NULL, &runtime_id)) return NULL;
    n = snprintf(model_path, sizeof(model_path), "%s/%s/model.pak",
                 characters_root, package_id.c_str());
    if (n < 0 || (size_t)n >= sizeof(model_path)) return NULL;
    {
        std::string escaped_path = json_escape(model_path);
        std::string escaped_id = json_escape(package_id);
        n = snprintf(result, sizeof(result),
            "{\"runtime_id\":%u,\"moves_id\":%d,\"package_id\":\"%s\",\"model_path\":\"%s\"}",
            (unsigned)runtime_id, moves_id, escaped_id.c_str(), escaped_path.c_str());
    }
    if (n < 0 || (size_t)n >= sizeof(result)) return NULL;
    return env->NewStringUTF(result);
}
