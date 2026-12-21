/*
 * Native DLC package registry and lifecycle.
 *
 * This is the first framework layer: it discovers validated packages, checks dependency
 * graphs, controls activation, and resolves package-local assets. It does not yet register
 * gameplay entities or alter stock battle tables.
 */
#define _XOPEN_SOURCE 700
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "dlc_core.h"

#define DLC_MANIFEST_NAME "dlc.json"
#define DLC_MANIFEST_MAX (64u * 1024u)
#define DLC_JSON_DEPTH_MAX 16
#define DLC_JSON_KEY_MAX 128

typedef struct DlcPackage {
    DlcPackageInfo info;
    char dependencies[DLC_DEPENDENCY_MAX][DLC_PACKAGE_ID_MAX + 1];
    int visit;
} DlcPackage;

typedef struct JsonCursor {
    const char *p;
    const char *end;
    unsigned depth;
} JsonCursor;

static DlcPackage sPackages[DLC_PACKAGE_MAX];
static int sCount;
static int sInitialized;
static char sRoot[DLC_PACKAGE_PATH_MAX];
static char sError[256];

static void set_error(const char *message) {
    snprintf(sError, sizeof(sError), "%s", message != NULL ? message : "unknown DLC error");
}

const char *DlcCore_LastError(void) { return sError; }
const char *DlcCore_Root(void) { return sRoot; }

static void ws(JsonCursor *j) {
    while (j->p < j->end && (*j->p == ' ' || *j->p == '\t' || *j->p == '\r' || *j->p == '\n')) j->p++;
}

static int json_string(JsonCursor *j, char *out, size_t capacity) {
    size_t n = 0;
    ws(j);
    if (j->p >= j->end || *j->p++ != '"') return 0;
    while (j->p < j->end && *j->p != '"') {
        unsigned char c = (unsigned char)*j->p++;
        if (c == '\\') {
            if (j->p >= j->end) return 0;
            c = (unsigned char)*j->p++;
            switch (c) {
                case '"': case '\\': case '/': break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                default: return 0;
            }
        }
        if (c < 0x20 || n + 1 >= capacity) return 0;
        out[n++] = (char)c;
    }
    if (j->p >= j->end || *j->p++ != '"') return 0;
    out[n] = '\0';
    return 1;
}

static int skip_value(JsonCursor *j);

static int skip_compound(JsonCursor *j, char open, char close) {
    char key[DLC_JSON_KEY_MAX];
    ws(j);
    if (j->p >= j->end || *j->p++ != open) return 0;
    ws(j);
    if (j->p < j->end && *j->p == close) { j->p++; return 1; }
    for (;;) {
        if (open == '{') {
            if (!json_string(j, key, sizeof(key))) return 0;
            ws(j);
            if (j->p >= j->end || *j->p++ != ':') return 0;
        }
        if (!skip_value(j)) return 0;
        ws(j);
        if (j->p >= j->end) return 0;
        if (*j->p == close) { j->p++; return 1; }
        if (*j->p++ != ',') return 0;
    }
}

static int skip_value(JsonCursor *j) {
    const char *start;
    ws(j);
    if (j->p >= j->end || j->depth > DLC_JSON_DEPTH_MAX) return 0;
    if (*j->p == '"') {
        char ignored[1];
        /* Skip strings of any length without allocating. */
        j->p++;
        while (j->p < j->end) {
            char c = *j->p++;
            if (c == '"') return 1;
            if (c == '\\') { if (j->p >= j->end) return 0; j->p++; }
            else if ((unsigned char)c < 0x20) return 0;
        }
        (void)ignored;
        return 0;
    }
    if (*j->p == '{' || *j->p == '[') {
        char open = *j->p, close = open == '{' ? '}' : ']';
        j->depth++;
        {
            int ok = skip_compound(j, open, close);
            j->depth--;
            return ok;
        }
    }
    start = j->p;
    if (j->end - j->p >= 4 && memcmp(j->p, "true", 4) == 0) j->p += 4;
    else if (j->end - j->p >= 5 && memcmp(j->p, "false", 5) == 0) j->p += 5;
    else if (j->end - j->p >= 4 && memcmp(j->p, "null", 4) == 0) j->p += 4;
    else {
        const char *p = j->p;
        if (p < j->end && *p == '-') p++;
        if (p >= j->end) return 0;
        if (*p == '0') p++;
        else {
            if (*p < '1' || *p > '9') return 0;
            while (p < j->end && *p >= '0' && *p <= '9') p++;
        }
        if (p < j->end && *p == '.') {
            p++;
            if (p >= j->end || *p < '0' || *p > '9') return 0;
            while (p < j->end && *p >= '0' && *p <= '9') p++;
        }
        if (p < j->end && (*p == 'e' || *p == 'E')) {
            p++;
            if (p < j->end && (*p == '+' || *p == '-')) p++;
            if (p >= j->end || *p < '0' || *p > '9') return 0;
            while (p < j->end && *p >= '0' && *p <= '9') p++;
        }
        j->p = p;
    }
    if (j->p == start) return 0;
    if (j->p < j->end && *j->p != ',' && *j->p != ']' && *j->p != '}' &&
        *j->p != ' ' && *j->p != '\t' && *j->p != '\r' && *j->p != '\n') return 0;
    return 1;
}

static int valid_id(const char *id) {
    size_t i, n;
    if (id == NULL) return 0;
    n = strlen(id);
    if (n < 2 || n > DLC_PACKAGE_ID_MAX || !isalnum((unsigned char)id[0])) return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)id[i];
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') &&
            c != '.' && c != '_' && c != '-') return 0;
    }
    return 1;
}

static int safe_relative(const char *path) {
    const char *p, *part;
    if (path == NULL || path[0] == '\0' || path[0] == '/' || strchr(path, '\\') != NULL ||
        strchr(path, ':') != NULL) return 0;
    part = path;
    for (p = path; ; p++) {
        if (*p == '\0' || *p == '/') {
            size_t n = (size_t)(p - part);
            if (n == 0 || (n == 1 && part[0] == '.') ||
                (n == 2 && part[0] == '.' && part[1] == '.')) return 0;
            if (*p == '\0') break;
            part = p + 1;
        }
    }
    return 1;
}

static int read_file(const char *path, char *buffer, size_t capacity, size_t *size_out) {
    FILE *fp;
    size_t n;
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode) || S_ISLNK(st.st_mode) ||
        st.st_size <= 0 || (unsigned long)st.st_size >= capacity) return 0;
    fp = fopen(path, "rb");
    if (fp == NULL) return 0;
    n = fread(buffer, 1, (size_t)st.st_size, fp);
    {
        int failed = ferror(fp) || n != (size_t)st.st_size;
        if (fclose(fp) != 0) failed = 1;
        if (failed) return 0;
    }
    buffer[n] = '\0';
    if (size_out != NULL) *size_out = n;
    return 1;
}

static int parse_dependencies(const char *begin, const char *end, DlcPackage *pkg) {
    JsonCursor j;
    char id[DLC_PACKAGE_ID_MAX + 1];
    j.p = begin; j.end = end; j.depth = 0;
    ws(&j);
    if (j.p >= j.end || *j.p++ != '[') return 0;
    ws(&j);
    if (j.p < j.end && *j.p == ']') { j.p++; return j.p == j.end; }
    for (;;) {
        unsigned i;
        if (pkg->info.dependency_count >= DLC_DEPENDENCY_MAX ||
            !json_string(&j, id, sizeof(id)) || !valid_id(id)) return 0;
        for (i = 0; i < pkg->info.dependency_count; i++)
            if (strcmp(pkg->dependencies[i], id) == 0) return 0;
        strcpy(pkg->dependencies[pkg->info.dependency_count++], id);
        ws(&j);
        if (j.p >= j.end) return 0;
        if (*j.p == ']') { j.p++; ws(&j); return j.p == j.end; }
        if (*j.p++ != ',') return 0;
        ws(&j);
    }
}

static int parse_manifest(const char *data, size_t size, DlcPackage *pkg) {
    JsonCursor j;
    char key[DLC_JSON_KEY_MAX], value[DLC_PACKAGE_NAME_MAX];
    int have_schema = 0, have_id = 0, have_name = 0, have_version = 0;
    int have_dependencies = 0, closed = 0;
    j.p = data; j.end = data + size; j.depth = 0;
    ws(&j);
    if (j.p >= j.end || *j.p++ != '{') return 0;
    ws(&j);
    while (j.p < j.end && *j.p != '}') {
        const char *value_start, *value_end;
        if (!json_string(&j, key, sizeof(key))) return 0;
        ws(&j);
        if (j.p >= j.end || *j.p++ != ':') return 0;
        ws(&j);
        value_start = j.p;
        if (strcmp(key, "schema") == 0) {
            if (have_schema || j.p >= j.end || *j.p++ != '1') return 0;
            have_schema = 1;
        } else if (strcmp(key, "id") == 0 || strcmp(key, "name") == 0 || strcmp(key, "version") == 0) {
            size_t cap = strcmp(key, "id") == 0 ? sizeof(pkg->info.id) :
                         strcmp(key, "name") == 0 ? sizeof(pkg->info.name) : sizeof(pkg->info.version);
            char *dst = strcmp(key, "id") == 0 ? pkg->info.id :
                        strcmp(key, "name") == 0 ? pkg->info.name : pkg->info.version;
            int *flag = strcmp(key, "id") == 0 ? &have_id :
                        strcmp(key, "name") == 0 ? &have_name : &have_version;
            if (*flag || !json_string(&j, dst, cap) || dst[0] == '\0') return 0;
            *flag = 1;
        } else if (strcmp(key, "dependencies") == 0) {
            JsonCursor probe = j;
            if (have_dependencies || !skip_value(&probe)) return 0;
            value_end = probe.p;
            if (!parse_dependencies(value_start, value_end, pkg)) return 0;
            j = probe;
            have_dependencies = 1;
        } else if (!skip_value(&j)) {
            return 0;
        }
        ws(&j);
        if (j.p >= j.end) return 0;
        if (*j.p == '}') { j.p++; closed = 1; break; }
        if (*j.p++ != ',') return 0;
        ws(&j);
        if (j.p < j.end && *j.p == '}') return 0;
    }
    ws(&j);
    if (!closed || j.p != j.end || !have_schema || !have_id || !have_name || !have_version ||
        !valid_id(pkg->info.id)) return 0;
    (void)value;
    return 1;
}

static int find_index(const char *id) {
    int i;
    if (id == NULL) return -1;
    for (i = 0; i < sCount; i++)
        if (strcmp(sPackages[i].info.id, id) == 0) return i;
    return -1;
}

static int load_package(const char *folder, DlcPackage *out) {
    char manifest[DLC_PACKAGE_PATH_MAX * 2];
    char data[DLC_MANIFEST_MAX + 1];
    struct stat st;
    size_t size;
    if (snprintf(out->info.directory, sizeof(out->info.directory), "%s", folder) >=
        (int)sizeof(out->info.directory)) return 0;
    if (lstat(folder, &st) != 0 || !S_ISDIR(st.st_mode) || S_ISLNK(st.st_mode)) return 0;
    if (snprintf(manifest, sizeof(manifest), "%s/%s", folder, DLC_MANIFEST_NAME) >=
        (int)sizeof(manifest)) return 0;
    if (!read_file(manifest, data, sizeof(data), &size) || !parse_manifest(data, size, out)) return 0;
    out->info.state = DLC_PACKAGE_DISCOVERED;
    return 1;
}

static int compare_names(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

int DlcCore_Refresh(void) {
    const char *override = getenv("BT3_DLC");
    const char *mods = getenv("BT3_MODS");
    DIR *dir;
    struct dirent *entry;
    char folders[DLC_PACKAGE_MAX][DLC_PACKAGE_PATH_MAX];
    unsigned folder_count = 0, i;
    sCount = 0;
    memset(sPackages, 0, sizeof(sPackages));
    sRoot[0] = '\0';
    if (override != NULL && override[0] != '\0') {
        snprintf(sRoot, sizeof(sRoot), "%s", override);
    } else if (mods != NULL && mods[0] != '\0') {
        snprintf(sRoot, sizeof(sRoot), "%s/dlc", mods);
    } else {
        snprintf(sRoot, sizeof(sRoot), "gamedata/mods/dlc");
    }
    dir = opendir(sRoot);
    if (dir == NULL) {
        if (errno == ENOENT) { sInitialized = 1; sError[0] = '\0'; return 1; }
        set_error("cannot open DLC package directory");
        return 0;
    }
    while ((entry = readdir(dir)) != NULL && folder_count < DLC_PACKAGE_MAX) {
        char path[DLC_PACKAGE_PATH_MAX];
        struct stat st;
        if (entry->d_name[0] == '.') continue;
        if (snprintf(path, sizeof(path), "%s/%s", sRoot, entry->d_name) >= (int)sizeof(path)) continue;
        if (lstat(path, &st) == 0 && S_ISDIR(st.st_mode) && !S_ISLNK(st.st_mode)) {
            snprintf(folders[folder_count++], sizeof(folders[0]), "%s", path);
        }
    }
    closedir(dir);
    qsort(folders, folder_count, sizeof(folders[0]), compare_names);
    for (i = 0; i < folder_count; i++) {
        DlcPackage candidate;
        memset(&candidate, 0, sizeof(candidate));
        if (!load_package(folders[i], &candidate)) continue;
        if (find_index(candidate.info.id) >= 0) {
            set_error("duplicate DLC package identifier");
            continue;
        }
        if (sCount >= DLC_PACKAGE_MAX) break;
        sPackages[sCount++] = candidate;
    }
    sInitialized = 1;
    sError[0] = '\0';
    return 1;
}

int DlcCore_Init(void) {
    if (sInitialized) return 1;
    return DlcCore_Refresh();
}

int DlcCore_Count(void) {
    if (!sInitialized) DlcCore_Init();
    return sCount;
}

const DlcPackageInfo *DlcCore_Get(int index) {
    if (!sInitialized) DlcCore_Init();
    return index >= 0 && index < sCount ? &sPackages[index].info : NULL;
}

const DlcPackageInfo *DlcCore_Find(const char *package_id) {
    int index;
    if (!sInitialized) DlcCore_Init();
    index = find_index(package_id);
    return index >= 0 ? &sPackages[index].info : NULL;
}

static int enable_index(int index, unsigned depth, int *activated, unsigned *activated_count) {
    DlcPackage *pkg;
    unsigned i;
    if (index < 0 || index >= sCount || depth > DLC_PACKAGE_MAX) {
        set_error("missing DLC dependency or dependency cycle");
        return 0;
    }
    pkg = &sPackages[index];
    if (pkg->info.state == DLC_PACKAGE_ENABLED) return 1;
    if (pkg->visit == 1) {
        set_error("DLC dependency cycle detected");
        return 0;
    }
    pkg->visit = 1;
    for (i = 0; i < pkg->info.dependency_count; i++) {
        int dependency = find_index(pkg->dependencies[i]);
        if (dependency < 0 || !enable_index(dependency, depth + 1, activated, activated_count)) {
            pkg->visit = 0;
            return 0;
        }
    }
    pkg->visit = 0;
    pkg->info.state = DLC_PACKAGE_ENABLED;
    activated[(*activated_count)++] = index;
    return 1;
}

int DlcCore_Enable(const char *package_id) {
    int index, activated[DLC_PACKAGE_MAX];
    unsigned count = 0, i;
    if (!sInitialized && !DlcCore_Init()) return 0;
    index = find_index(package_id);
    if (index < 0) { set_error("DLC package not found"); return 0; }
    if (enable_index(index, 0, activated, &count)) {
        sError[0] = '\0';
        return 1;
    }
    /* Activation is atomic: a failed dependency chain leaves no partial enablement. */
    for (i = 0; i < count; i++) sPackages[activated[i]].info.state = DLC_PACKAGE_DISCOVERED;
    for (i = 0; i < (unsigned)sCount; i++) sPackages[i].visit = 0;
    return 0;
}

int DlcCore_Disable(const char *package_id) {
    int index, i;
    unsigned d;
    if (!sInitialized && !DlcCore_Init()) return 0;
    index = find_index(package_id);
    if (index < 0) { set_error("DLC package not found"); return 0; }
    for (i = 0; i < sCount; i++) {
        if (sPackages[i].info.state != DLC_PACKAGE_ENABLED) continue;
        for (d = 0; d < sPackages[i].info.dependency_count; d++) {
            if (strcmp(sPackages[i].dependencies[d], package_id) == 0) {
                set_error("cannot disable a DLC package required by an enabled package");
                return 0;
            }
        }
    }
    sPackages[index].info.state = DLC_PACKAGE_DISCOVERED;
    sError[0] = '\0';
    return 1;
}

int DlcCore_ResolveAsset(const char *package_id, const char *relative_path,
                         char *out, size_t capacity) {
    int index;
    char path[DLC_PACKAGE_PATH_MAX * 2];
    const char *p;
    struct stat st;
    if (out == NULL || capacity == 0 || !safe_relative(relative_path)) {
        set_error("unsafe DLC asset path");
        return 0;
    }
    if (!sInitialized && !DlcCore_Init()) return 0;
    index = find_index(package_id);
    if (index < 0 || sPackages[index].info.state != DLC_PACKAGE_ENABLED) {
        set_error("DLC package is not enabled");
        return 0;
    }
    if (snprintf(path, sizeof(path), "%s", sPackages[index].info.directory) >= (int)sizeof(path)) return 0;
    p = relative_path;
    while (*p != '\0') {
        const char *slash = strchr(p, '/');
        size_t part = slash != NULL ? (size_t)(slash - p) : strlen(p);
        size_t used = strlen(path);
        if (used + 1 + part + 1 > sizeof(path)) { set_error("DLC asset path is too long"); return 0; }
        path[used++] = '/';
        memcpy(path + used, p, part);
        path[used + part] = '\0';
        if (lstat(path, &st) != 0 || S_ISLNK(st.st_mode)) {
            set_error("DLC asset is missing or contains a symlink");
            return 0;
        }
        if (slash != NULL && !S_ISDIR(st.st_mode)) {
            set_error("DLC asset path crosses a non-directory");
            return 0;
        }
        p = slash != NULL ? slash + 1 : p + part;
    }
    if (!S_ISREG(st.st_mode) || snprintf(out, capacity, "%s", path) >= (int)capacity) {
        set_error("DLC asset is not a regular file or output buffer is too small");
        return 0;
    }
    sError[0] = '\0';
    return 1;
}
