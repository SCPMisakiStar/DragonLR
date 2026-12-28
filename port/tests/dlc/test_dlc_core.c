#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "dlc_core.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAILED %s:%d: %s (%s)\n", __FILE__, __LINE__, #x, DlcCore_LastError()); return 1; } } while (0)

static int write_text(const char *path, const char *text) {
    FILE *fp = fopen(path, "wb");
    if (fp == NULL) return 0;
    if (fwrite(text, 1, strlen(text), fp) != strlen(text)) { fclose(fp); return 0; }
    return fclose(fp) == 0;
}

int main(void) {
    char root[] = "/tmp/dlc_core_test_XXXXXX";
    char dep[512], app[512], path[1024], resolved[1024];
    CHECK(mkdtemp(root) != NULL);
    snprintf(dep, sizeof(dep), "%s/base", root);
    snprintf(app, sizeof(app), "%s/addon", root);
    CHECK(mkdir(dep, 0700) == 0 && mkdir(app, 0700) == 0);
    snprintf(path, sizeof(path), "%s/dlc.json", dep);
    CHECK(write_text(path, "{\"schema\":1,\"id\":\"base.pack\",\"name\":\"Base\",\"version\":\"1.0\"}"));
    snprintf(path, sizeof(path), "%s/dlc.json", app);
    CHECK(write_text(path, "{\"schema\":1,\"id\":\"addon.pack\",\"name\":\"Addon\",\"version\":\"1.0\",\"dependencies\":[\"base.pack\"]}"));
    snprintf(path, sizeof(path), "%s/asset.bin", app);
    CHECK(write_text(path, "asset"));
    CHECK(setenv("BT3_DLC", root, 1) == 0);
    CHECK(DlcCore_Init());
    CHECK(DlcCore_Count() == 2);
    CHECK(DlcCore_Find("base.pack") != NULL);
    CHECK(DlcCore_Enable("addon.pack"));
    CHECK(DlcCore_Find("base.pack")->state == DLC_PACKAGE_ENABLED);
    CHECK(DlcCore_ResolveAsset("addon.pack", "asset.bin", resolved, sizeof(resolved)));
    CHECK(strstr(resolved, "asset.bin") != NULL);
    CHECK(!DlcCore_ResolveAsset("addon.pack", "../outside", resolved, sizeof(resolved)));
    CHECK(!DlcCore_Disable("base.pack"));
    CHECK(DlcCore_Disable("addon.pack"));
    CHECK(DlcCore_Disable("base.pack"));
    unlink(path);
    snprintf(path, sizeof(path), "%s/dlc.json", app); unlink(path);
    snprintf(path, sizeof(path), "%s/dlc.json", dep); unlink(path);
    snprintf(path, sizeof(path), "%s/asset.bin", app); unlink(path);
    rmdir(dep); rmdir(app); rmdir(root);
    puts("DLC core tests passed");
    return 0;
}
