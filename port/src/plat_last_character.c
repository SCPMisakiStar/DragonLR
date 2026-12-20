/*
 * Last Player 1 character selected in a battle.
 *
 * The Android Launcher and GameActivity run in separate processes, so this state
 * is written to the selected installation's BT3_DATA directory instead of a
 * process-local global. The temporary file + rename keeps reads atomic.
 */
#include <limits.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>

extern const char *Port_FileRoot(void);

static int sLastChara = INT_MIN;
static int sLastCostume = INT_MIN;
static int sLastVariant = INT_MIN;
static int sLastOrigin = INT_MIN;

void PortLastCharacter_Save(int chara, int costume, int variant, int transformOrigin) {
    const char *root = Port_FileRoot();
    char path[1024];
    char temporary[1056];
    FILE *file;
    int ok;

    if (root == NULL || root[0] == '\0' || chara < 0 || costume < 0 || variant < 0) {
        return;
    }
    if (chara == sLastChara && costume == sLastCostume &&
        variant == sLastVariant && transformOrigin == sLastOrigin) {
        return;
    }
    if (snprintf(path, sizeof(path), "%s/last_player1_character.dat", root) >= (int)sizeof(path) ||
        snprintf(temporary, sizeof(temporary), "%s.tmp", path) >= (int)sizeof(temporary)) {
        return;
    }

    file = fopen(temporary, "wb");
    if (file == NULL) {
        return;
    }
    ok = fprintf(file, "BT3_LAST_PLAYER1_V1\n%d %d %d %d\n",
                 chara, costume, variant, transformOrigin) > 0;
    if (ok && fflush(file) != 0) ok = 0;
    if (ok && fsync(fileno(file)) != 0) ok = 0;
    if (fclose(file) != 0) ok = 0;
    if (!ok || rename(temporary, path) != 0) {
        remove(temporary);
        return;
    }

    sLastChara = chara;
    sLastCostume = costume;
    sLastVariant = variant;
    sLastOrigin = transformOrigin;
}
