#include "ui_android.h"

#if defined(__ANDROID__)
#include <SDL3/SDL_system.h>
#include <jni.h>

extern "C" void PortAndroidUi_OpenTouchEditor(void) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return;

    jclass activityClass = env->GetObjectClass(activity);
    jmethodID method = activityClass != NULL ? env->GetMethodID(activityClass, "openTouchEditor", "()V") : NULL;
    if (method != NULL) env->CallVoidMethod(activity, method);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    if (activityClass != NULL) env->DeleteLocalRef(activityClass);
    env->DeleteLocalRef(activity);
}

extern "C" void PortAndroidUi_RestartGame(void) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return;

    jclass activityClass = env->GetObjectClass(activity);
    jmethodID method = activityClass != NULL ? env->GetMethodID(activityClass, "restartGame", "()V") : NULL;
    if (method != NULL) env->CallVoidMethod(activity, method);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    if (activityClass != NULL) env->DeleteLocalRef(activityClass);
    env->DeleteLocalRef(activity);
}

extern "C" void PortAndroidUi_ReturnToLauncher(void) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return;

    jclass activityClass = env->GetObjectClass(activity);
    jmethodID method = activityClass != NULL ? env->GetMethodID(activityClass, "returnToLauncher", "()V") : NULL;
    if (method != NULL) env->CallVoidMethod(activity, method);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    if (activityClass != NULL) env->DeleteLocalRef(activityClass);
    env->DeleteLocalRef(activity);
}

#else
extern "C" void PortAndroidUi_OpenTouchEditor(void) {
}
extern "C" void PortAndroidUi_RestartGame(void) {
}
extern "C" void PortAndroidUi_ReturnToLauncher(void) {
}
#endif
