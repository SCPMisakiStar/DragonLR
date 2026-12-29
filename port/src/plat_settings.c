/*
 * The player's settings, kept between runs in a small text file of `name=number` lines:
 *
 *     bt3_settings.txt in the app folder (the directory the launcher starts the game in; pinned to an absolute path at first use), or the path in $BT3_SETTINGS (an empty $BT3_SETTINGS: no file)
 *
 * The settings overlay (port/src/gs/gs_gpu.c) writes it whenever a setting changes. At start an environment
 * variable (BT3_SCALE, BT3_ASPECT, ...) still wins over the file, so a single run can be started differently.
 * Names: scale, aspect_milli, fullscreen, fx_off, glow, music, effects, voices, stage_sounds, hud_layout, game_speed, music_follows_speed, display, gpu_api (0 Vulkan, 1 OpenGL, 2 automatic), gpu_backface_culling, gpu_occlusion_probe, gameplay_modern, gameplay_controls (0 classic, 1 modern); the bindings of port/src/gs/gs_input.c
 * (key_p1_cross = an SDL scancode, pad_p1_cross = a controller button, padslot_p1 = which controller,
 * deadzone_p1_ls / deadzone_p1_rs = a stick's deadzone, vibration_p1 and vibration_p1_strength).
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>
#include "plat_settings.h"

#define MAX_SETTINGS 200
static struct { char name[24]; int value; } sSet[MAX_SETTINGS];
/* The few settings that are text (online name, menu language): `name="text"` in the file, after the numbers. A
   release from before these reads past such a line. */
#define MAX_TEXTS 8
static struct { char name[24]; char value[64]; } sText[MAX_TEXTS];
static int sTextCount;
static int sDirty;
static int sCount;
static pthread_once_t sOnce = PTHREAD_ONCE_INIT;
static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
/* The launcher (another process) writes the same file while the game waits in the background: the file's time is
   looked at about twice a second and, when it changed and the game has nothing of its own to write, the file is read
   again; the generation changes with each read so that cached settings know to look again. */
static long long sMtimeSec, sMtimeNsec;
static long long sPollMs;
static volatile int sGeneration;

/* The file is pinned to an absolute path the first time it is needed: the launcher makes the app folder the current
   directory before the game starts, so a later chdir (a mod, a library) can never move or split the settings. */
static char sPath[1024];
static int sPathOn;
static pthread_once_t sPathOnce = PTHREAD_ONCE_INIT;

static void path_init(void) {
    const char *p = getenv("BT3_SETTINGS");
    char cwd[900];

    if (p != NULL) {
        if (p[0] != '\0' && strlen(p) < sizeof(sPath)) {
            strcpy(sPath, p);
            sPathOn = 1;
        }
        return;
    }
    if (getcwd(cwd, sizeof(cwd)) != NULL && snprintf(sPath, sizeof(sPath), "%s/bt3_settings.txt", cwd) < (int)sizeof(sPath)) {
        sPathOn = 1;
    } else {
        strcpy(sPath, "bt3_settings.txt");
        sPathOn = 1;
    }
}

static const char *path(void) {
    pthread_once(&sPathOnce, path_init);
    return sPathOn ? sPath : NULL;
}

static void file_time(long long *sec, long long *nsec) {
    struct stat st;

    *sec = *nsec = 0;
    if (path() != NULL && stat(path(), &st) == 0) {
        *sec = (long long)st.st_mtim.tv_sec;
        *nsec = (long long)st.st_mtim.tv_nsec;
    }
}

static void parse_file(void) {
    char line[128], name[24];
    int value;
    FILE *fp = path() != NULL ? fopen(path(), "r") : NULL;

    while (fp != NULL && fgets(line, sizeof(line), fp) != NULL && sCount < MAX_SETTINGS) {
        char text[64];
        if (sscanf(line, " %23[a-z0-9_]=\"%63[^\"\n]", name, text) == 2) {
            if (sTextCount < MAX_TEXTS) {
                strcpy(sText[sTextCount].name, name);
                strcpy(sText[sTextCount++].value, text);
            }
        } else if (sscanf(line, " %23[a-z0-9_]=%d", name, &value) == 2) {
            strcpy(sSet[sCount].name, name);
            sSet[sCount++].value = value;
        }
    }
    if (fp != NULL) {
        fclose(fp);
    }
}

static void load(void) {
    file_time(&sMtimeSec, &sMtimeNsec);
    parse_file();
}

/* With sLock held. */
static void poll_locked(void) {
    struct timespec ts;
    long long now, sec, nsec;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    now = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    if (now - sPollMs < 500) {
        return;
    }
    sPollMs = now;
    file_time(&sec, &nsec);
    if ((sec != sMtimeSec || nsec != sMtimeNsec) && !sDirty) {
        sCount = 0;
        sTextCount = 0;
        parse_file();
        sMtimeSec = sec;
        sMtimeNsec = nsec;
        sGeneration++;
        fprintf(stderr, "bt3: settings file changed: read again (generation %d)\n", sGeneration);
    }
}

/* Changes whenever the settings were read again from the file (checked here at most twice a second). */
int Port_SettingsGeneration(void) {
    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    poll_locked();
    pthread_mutex_unlock(&sLock);
    return sGeneration;
}

/* The saved value of a setting, or `def` when the file does not have it. */
int Port_Setting(const char *name, int def) {
    int i, v = def;

    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    poll_locked();
    for (i = 0; i < sCount; i++) {
        if (strcmp(sSet[i].name, name) == 0) {
            v = sSet[i].value;
        }
    }
    pthread_mutex_unlock(&sLock);
    return v;
}

/* Stores a setting; Port_SettingsWrite puts the changes into the file. */
void Port_SettingSave(const char *name, int value) {
    int i;

    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    for (i = 0; i < sCount && strcmp(sSet[i].name, name) != 0; i++) {
    }
    if (i < MAX_SETTINGS) {
        if (i == sCount) {
            snprintf(sSet[sCount++].name, sizeof(sSet[0].name), "%s", name);
            sDirty = 1;
        }
        if (sSet[i].value != value) {
            sSet[i].value = value;
            sDirty = 1;
        }
    }
    pthread_mutex_unlock(&sLock);
}

/* A saved text setting copied into out (size bytes), or `def` when the file does not have it. */
void Port_SettingText(const char *name, const char *def, char *out, int size) {
    int i;

    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    snprintf(out, (size_t)size, "%s", def);
    for (i = 0; i < sTextCount; i++) {
        if (strcmp(sText[i].name, name) == 0) {
            snprintf(out, (size_t)size, "%s", sText[i].value);
        }
    }
    pthread_mutex_unlock(&sLock);
}

/* Stores a text setting (a double quote or a line break in it becomes an apostrophe or a space: the file's form). */
void Port_SettingTextSave(const char *name, const char *value) {
    char clean[64];
    int i;

    snprintf(clean, sizeof(clean), "%s", value);
    for (i = 0; clean[i] != '\0'; i++) {
        clean[i] = clean[i] == '"' ? '\'' : clean[i] == '\n' || clean[i] == '\r' ? ' ' : clean[i];
    }
    pthread_once(&sOnce, load);
    pthread_mutex_lock(&sLock);
    for (i = 0; i < sTextCount && strcmp(sText[i].name, name) != 0; i++) {
    }
    if (i < MAX_TEXTS) {
        if (i == sTextCount) {
            snprintf(sText[i].name, sizeof(sText[i].name), "%s", name);
            sText[i].value[0] = '\0';
            sTextCount++;
            sDirty = 1;
        }
        if (strcmp(sText[i].value, clean) != 0) {
            strcpy(sText[i].value, clean);
            sDirty = 1;
        }
    }
    pthread_mutex_unlock(&sLock);
}

void Port_SettingsWrite(void) {
    FILE *fp;
    int i;

    pthread_mutex_lock(&sLock);
    /* written to a temporary file and renamed over the real one, so a crash or a full disk mid-write cannot leave a
       half-written settings file (a torn file would reset every setting) */
    char tmp[1032];
    int ok = 0;
    fp = NULL;
    if (sDirty && path() != NULL && snprintf(tmp, sizeof(tmp), "%s.tmp", path()) < (int)sizeof(tmp)) {
        fp = fopen(tmp, "w");
    }
    if (fp != NULL) {
        for (i = 0; i < sCount; i++) {
            fprintf(fp, "%s=%d\n", sSet[i].name, sSet[i].value);
        }
        for (i = 0; i < sTextCount; i++) {
            fprintf(fp, "%s=\"%s\"\n", sText[i].name, sText[i].value);
        }
        ok = fflush(fp) == 0 && !ferror(fp);
        ok = (fclose(fp) == 0) && ok;
        if (ok) {
            ok = rename(tmp, path()) == 0;
        }
        if (!ok) {
            remove(tmp);
            fprintf(stderr, "bt3: could not save the settings to %s\n", path());
        }
    }
    sDirty = 0;
    file_time(&sMtimeSec, &sMtimeNsec); /* our own write is not a change to read again */
    pthread_mutex_unlock(&sLock);
}

/* Returns nonzero when the launcher has enabled the optional modern gameplay mode. */
int Port_GameplayModern(void) {
    return Port_Setting("gameplay_modern", 0) != 0;
}

/* The optional Tenkaichi Tag Team (PSP) button profile: Select + a face / shoulder button stands in for the buttons a PSP
   does not have (L2, R2, R3, L3 + R3). It belongs to the original gameplay, so it is off while Gameplay Modern is on. */
int Port_GameplayTtt(void) {
    return !Port_GameplayModern() && Port_Setting("gameplay_ttt", 0) != 0;
}

/* Linked transformations are a Gameplay Modern feature; their saved toggle cannot bypass the master option. */
int Port_GameplayLinkedTransformations(void) {
    return Port_GameplayModern() && Port_Setting("gameplay_linked_transformations", 1) != 0;
}

/* The selected control profile only applies while modern gameplay is enabled. */
int Port_GameplayModernControls(void) {
    return Port_GameplayModern() && Port_Setting("gameplay_controls", 1) != 0;
}

int Port_GameplayClassicControls(void) {
    return Port_GameplayModern() && Port_Setting("gameplay_controls", 1) == 0;
}
