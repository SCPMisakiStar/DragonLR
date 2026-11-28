#pragma once

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_system.h>

#include <jni.h>
#include <stdlib.h>

// SDL3 owns the Android activity, input/event loop and native window;
// Vulkan presentation is provided by ReXGlue's AndroidNativeWindowSurface.
// SDL_GetPrefPath maps to Android's private internal-storage directory.
namespace dbz3::android {
inline void CaptureLaunchIntent() {
    auto* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;

    jclass activity_class = env->GetObjectClass(activity);
    if (!activity_class) return;
    jmethodID get_intent = env->GetMethodID(
        activity_class, "getIntent", "()Landroid/content/Intent;");
    if (!get_intent) {
        env->DeleteLocalRef(activity_class);
        return;
    }

    jobject intent = env->CallObjectMethod(activity, get_intent);
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        env->DeleteLocalRef(activity_class);
        return;
    }
    if (!intent) {
        env->DeleteLocalRef(activity_class);
        return;
    }

    jclass intent_class = env->GetObjectClass(intent);
    jmethodID get_string_extra = env->GetMethodID(
        intent_class, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;");
    if (get_string_extra) {
        jstring key = env->NewStringUTF("dragonlr.iso_path");
        auto value = static_cast<jstring>(
            env->CallObjectMethod(intent, get_string_extra, key));
        if (!env->ExceptionCheck() && value) {
            const char* path = env->GetStringUTFChars(value, nullptr);
            if (path && path[0] != '\0') setenv("REX_DBZ3_ISO_PATH", path, 1);
            if (path) env->ReleaseStringUTFChars(value, path);
            env->DeleteLocalRef(value);
        } else if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(key);
    }

    env->DeleteLocalRef(intent_class);
    env->DeleteLocalRef(intent);
    env->DeleteLocalRef(activity_class);
}
}  // namespace dbz3::android

#define DBZ3_PLATFORM_EARLY_INIT()                                           \
    do {                                                                     \
        char* dragonlr_data_path = SDL_GetPrefPath("DragonLR", "DragonLR");  \
        if (dragonlr_data_path) {                                            \
            setenv("XDG_DATA_HOME", dragonlr_data_path, 1);                  \
            setenv("XDG_CACHE_HOME", dragonlr_data_path, 1);                 \
            setenv("HOME", dragonlr_data_path, 1);                           \
            setenv("TMPDIR", dragonlr_data_path, 1);                         \
            SDL_free(dragonlr_data_path);                                    \
        }                                                                    \
        dbz3::android::CaptureLaunchIntent();                                \
    } while (0)

#define DBZ3_PLATFORM_PRE_SETUP(config)                                      \
    do {                                                                       \
        (void)(config);                                                        \
        rex::cvar::SetFlagByName("dbz3_skip_launcher", "true");               \
    } while (0)
#define DBZ3_PLATFORM_APP_MEMBERS
#define DBZ3_PLATFORM_SHUTDOWN() ((void)0)
