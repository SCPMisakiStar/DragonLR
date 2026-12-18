/*
 * Optional Android display-orientation bridge for Lua script mods.
 *
 * This file owns all orientation state. Removing it together with the small hooks in mods.c,
 * GameActivity.java and AndroidManifest.xml restores the original landscape lock.
 */
#include "mods_orientation.h"

#if defined(__ANDROID__)
#include <jni.h>
#include <SDL3/SDL_system.h>
#endif

#define MODS_ORIENTATION_MAX 32

static signed char sRequest[MODS_ORIENTATION_MAX];
static int sInitialized;
static int sApplied = -1;
static volatile int sPortrait;

static void initialize(void) {
    int i;
    if (sInitialized) return;
    for (i = 0; i < MODS_ORIENTATION_MAX; i++) sRequest[i] = -1;
    sInitialized = 1;
}

static int effective_orientation(void) {
    int i;
    for (i = 0; i < MODS_ORIENTATION_MAX; i++) {
        if (sRequest[i] >= 0) return sRequest[i];
    }
    return 0; /* The game's original default is landscape. */
}

static void android_apply(int portrait) {
#if defined(__ANDROID__)
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    jclass cls;
    jmethodID method;

    if (env == NULL || activity == NULL) return;
    cls = (*env)->GetObjectClass(env, activity);
    method = cls != NULL ? (*env)->GetMethodID(env, cls, "setModOrientation", "(I)V") : NULL;
    if (method != NULL) {
        (*env)->CallVoidMethod(env, activity, method, (jint)(portrait ? 0 : 1));
    }
    if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
    if (cls != NULL) (*env)->DeleteLocalRef(env, cls);
    (*env)->DeleteLocalRef(env, activity);
#else
    (void)portrait;
#endif
}

static void apply_effective(void) {
    int next = effective_orientation();
    if (next == sApplied) return;
    sApplied = next;
    sPortrait = next != 0;
    android_apply(next);
}

void ModsOrientation_Request(int mod, int portrait) {
    initialize();
    if (mod < 0 || mod >= MODS_ORIENTATION_MAX) return;
    sRequest[mod] = portrait ? 1 : 0;
    apply_effective();
}

void ModsOrientation_Clear(int mod) {
    initialize();
    if (mod < 0 || mod >= MODS_ORIENTATION_MAX || sRequest[mod] < 0) return;
    sRequest[mod] = -1;
    apply_effective();
}

int ModsOrientation_IsPortrait(void) {
    return sPortrait;
}

void ModsOrientation_Reset(void) {
    int i;
    initialize();
    for (i = 0; i < MODS_ORIENTATION_MAX; i++) sRequest[i] = -1;
    apply_effective();
}
