// The Android app's native part (libmain.so).
//   1. The launcher imports the player's own disc image and unpacks it once (port/setup/native.cpp)
//      into the app's internal files/gamedata/iso n before it appears in the library. Tens of thousands of files
//      go in one folder, and the shared storage (Android/data) searches the whole folder for every new name.
//      Installations that earlier versions made in Android/data/com.dragonlr.bt3/files still work from there.
//   2. Reserves the game's 4 GB window, loads the game (libbt3.so) 0x20000000 into it and runs it
//      (port/src/plat_mem.c, "Android").
//   3. Feeds the on-screen buttons (GameActivity.java) to the game as a controller.
// The game's messages go to bt3.log in the same folder.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_system.h>

#include <android/dlext.h>
#include <jni.h>
#include <stdint.h>
#include <climits>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "native.h"
#include "loader_game.h"
#include "loader_input.h"
#include "loader_api.h"
#include "loader_installer.h"
#include "loader_device_info.h"
extern "C" {
#include "plat_characters.h"
}

namespace {

const char *signal_name(int value) {
    switch (value) {
        case SIGSEGV: return "SIGSEGV";
        case SIGABRT: return "SIGABRT";
        case SIGBUS: return "SIGBUS";
        case SIGILL: return "SIGILL";
        case SIGFPE: return "SIGFPE";
        default: return "SIGNAL";
    }
}

void crash_signal_handler(int value, siginfo_t *info, void *) {
    // Keep this handler allocation-free and use only write(), which is signal-safe.
    const char prefix[] = "\n\n=== FALLO NATIVO FATAL ===\nSenal: ";
    (void)write(STDERR_FILENO, prefix, sizeof(prefix) - 1);
    const char *name = signal_name(value);
    size_t length = 0;
    while (name[length] != '\0') ++length;
    (void)write(STDERR_FILENO, name, length);
    const char pidLabel[] = "\nPID: ";
    (void)write(STDERR_FILENO, pidLabel, sizeof(pidLabel) - 1);
    char digits[24];
    unsigned long pid = (unsigned long)getpid();
    size_t used = 0;
    do { digits[used++] = (char)('0' + pid % 10); pid /= 10; } while (pid && used < sizeof(digits));
    while (used) (void)write(STDERR_FILENO, &digits[--used], 1);
    const char codeLabel[] = "\nCodigo: ";
    (void)write(STDERR_FILENO, codeLabel, sizeof(codeLabel) - 1);
    unsigned long code = info != NULL ? (unsigned long)info->si_code : 0;
    used = 0;
    do { digits[used++] = (char)('0' + code % 10); code /= 10; } while (code && used < sizeof(digits));
    while (used) (void)write(STDERR_FILENO, &digits[--used], 1);
    const char addressLabel[] = "\nDireccion: 0x";
    (void)write(STDERR_FILENO, addressLabel, sizeof(addressLabel) - 1);
    static const char hex[] = "0123456789abcdef";
    uintptr_t address = info != NULL ? (uintptr_t)info->si_addr : 0;
    char encoded[sizeof(address) * 2];
    for (size_t i = 0; i < sizeof(address) * 2; ++i) {
        encoded[sizeof(address) * 2 - 1 - i] = hex[address & 15];
        address >>= 4;
    }
    (void)write(STDERR_FILENO, encoded, sizeof(encoded));
    const char tail[] = "\nAndroid debe conservar la tombstone del proceso con la traza nativa.\n";
    (void)write(STDERR_FILENO, tail, sizeof(tail) - 1);
    // SA_RESETHAND restores the default action. Returning lets the fault recur so
    // Android's debuggerd can collect its normal native tombstone and backtrace.
}

void install_crash_handlers() {
    const int signals[] = {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE};
    struct sigaction action = {};
    action.sa_sigaction = crash_signal_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_SIGINFO | SA_RESETHAND;
    for (int value : signals) sigaction(value, &action, NULL);
}

bool is_directory(const std::string &path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

// ------------------------------------------------------------------------------------------------------- the game
int fail(const char *text) {
    fprintf(stderr, "bt3: %s\n", text);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tenkaichi 3", text, NULL);
    return 1;
}


std::string activity_extra(const char *name) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return "";

    jclass activityClass = NULL;
    jobject intent = NULL;
    jclass intentClass = NULL;
    jstring key = NULL;
    jstring value = NULL;
    std::string result;

    // Stop using JNI as soon as one of these operations leaves an exception pending.
    // Clear only exceptions raised while reading this optional launch argument.
    do {
        activityClass = env->GetObjectClass(activity);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (activityClass == NULL) break;

        jmethodID getIntent = env->GetMethodID(
                activityClass, "getIntent", "()Landroid/content/Intent;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (getIntent == NULL) break;

        intent = env->CallObjectMethod(activity, getIntent);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (intent == NULL) break;

        intentClass = env->GetObjectClass(intent);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (intentClass == NULL) break;

        jmethodID getStringExtra = env->GetMethodID(
                intentClass, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (getStringExtra == NULL) break;

        key = env->NewStringUTF(name);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (key == NULL) break;

        value = (jstring)env->CallObjectMethod(intent, getStringExtra, key);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (value == NULL) break;

        const char *utf = env->GetStringUTFChars(value, NULL);
        if (env->ExceptionCheck()) {
            if (utf != NULL) env->ReleaseStringUTFChars(value, utf);
            env->ExceptionClear();
            break;
        }
        if (utf != NULL) {
            try {
                result.assign(utf);
            } catch (...) {
                env->ReleaseStringUTFChars(value, utf);
                result.clear();
                break;
            }
            env->ReleaseStringUTFChars(value, utf);
        }
    } while (false);

    if (value != NULL) env->DeleteLocalRef(value);
    if (key != NULL) env->DeleteLocalRef(key);
    if (intentClass != NULL) env->DeleteLocalRef(intentClass);
    if (intent != NULL) env->DeleteLocalRef(intent);
    if (activityClass != NULL) env->DeleteLocalRef(activityClass);
    env->DeleteLocalRef(activity);
    return result;
}

bool copy_asset(const char *name, const std::string &to) {
    SDL_IOStream *src = SDL_IOFromFile(name, "rb"); // (a plain name: found in the app's assets)
    if (src == NULL) {
        return false;
    }

    // Stage beside the destination so the final rename stays on the same filesystem.
    const std::string partPath = to + ".part";
    SDL_IOStream *dst = SDL_IOFromFile(partPath.c_str(), "wb");
    if (dst == NULL) {
        SDL_CloseIO(src);
        return false;
    }

    // Keep only a small fixed buffer in memory instead of loading the entire
    // asset before writing it to the app's data directory.
    unsigned char buffer[16 * 1024];
    bool ok = true;
    for (;;) {
        size_t n = SDL_ReadIO(src, buffer, sizeof(buffer));
        size_t written = 0;
        while (written < n) {
            size_t part = SDL_WriteIO(dst, buffer + written, n - written);
            if (part == 0) {
                ok = false;
                break;
            }
            written += part;
        }
        if (!ok) {
            break;
        }
        if (n < sizeof(buffer)) {
            if (SDL_GetIOStatus(src) == SDL_IO_STATUS_ERROR) {
                ok = false;
            }
            break;
        }
    }

    if (!SDL_CloseIO(src)) {
        ok = false;
    }
    if (!SDL_CloseIO(dst)) {
        ok = false;
    }
    if (ok && rename(partPath.c_str(), to.c_str()) != 0) {
        ok = false;
    }
    if (!ok) {
        unlink(partPath.c_str());
    }
    return ok;
}



// The size of an asset, or -1.
int64_t asset_size(const char *name) {
    SDL_IOStream *io = SDL_IOFromFile(name, "rb");
    if (io == NULL) {
        return -1;
    }
    const Sint64 size = SDL_GetIOSize(io);
    SDL_CloseIO(io);
    return size;
}

// The engine's TrueType fonts. menu_text.c (the main menu's headings, the fight panels, the online screens' letters)
// reads fonts/fonts.tsv and the fonts it lists from the app folder; build.sh packages port/third_party/fonts as the
// asset folder engine_fonts. Copied when missing or of another size, so that a replaced font is renewed.
void install_fonts(const std::string &root) {
    size_t listSize = 0;
    void *list = SDL_LoadFile("engine_fonts/fonts.tsv", &listSize);
    if (list == NULL) {
        fprintf(stderr, "bt3: the app has no engine_fonts (the engine's own letters will be missing)\n");
        return;
    }
    std::vector<std::string> files;
    files.push_back("fonts.tsv");
    const std::string text((const char *)list, listSize);
    SDL_free(list);
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.empty() || line[0] == '#') continue;
        const size_t tab = line.find('\t');
        files.push_back(tab == std::string::npos ? line : line.substr(0, tab));
    }
    int copied = 0, failed = 0;
    for (const std::string &file : files) {
        const std::string from = "engine_fonts/" + file;
        const std::string to = root + "fonts/" + file;
        const int64_t want = asset_size(from.c_str());
        if (want < 0) {
            fprintf(stderr, "bt3: font %s is not in the app\n", file.c_str());
            failed++;
            continue;
        }
        struct stat st;
        if (stat(to.c_str(), &st) == 0 && (int64_t)st.st_size == want) continue;
        for (size_t slash = to.find('/', root.size()); slash != std::string::npos; slash = to.find('/', slash + 1)) {
            mkdir(to.substr(0, slash).c_str(), 0755);
        }
        if (copy_asset(from.c_str(), to)) {
            copied++;
        } else {
            fprintf(stderr, "bt3: font %s could not be copied\n", file.c_str());
            failed++;
        }
    }
    fprintf(stderr, "bt3: fonts: %zu listed, %d copied, %d failed\n", files.size(), copied, failed);
}

// Android's BitmapFactory has native WebP support. Decode the compact APK asset to a PNG
// in the app's working directory because the GS artwork loader consumes PNG files.
bool decode_webp_asset_to_png(const char *asset, const std::string &destination) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject activity = SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return false;

    jclass activityClass = env->GetObjectClass(activity);
    jmethodID getAssets = activityClass != NULL
            ? env->GetMethodID(activityClass, "getAssets", "()Landroid/content/res/AssetManager;") : NULL;
    jobject manager = getAssets != NULL ? env->CallObjectMethod(activity, getAssets) : NULL;
    jclass managerClass = manager != NULL ? env->GetObjectClass(manager) : NULL;
    jmethodID openAsset = managerClass != NULL
            ? env->GetMethodID(managerClass, "open", "(Ljava/lang/String;)Ljava/io/InputStream;") : NULL;
    jstring assetName = env->NewStringUTF(asset);
    jobject input = openAsset != NULL && assetName != NULL
            ? env->CallObjectMethod(manager, openAsset, assetName) : NULL;
    jclass factoryClass = env->FindClass("android/graphics/BitmapFactory");
    jmethodID decodeStream = factoryClass != NULL
            ? env->GetStaticMethodID(factoryClass, "decodeStream",
                    "(Ljava/io/InputStream;)Landroid/graphics/Bitmap;") : NULL;
    jobject bitmap = decodeStream != NULL && input != NULL
            ? env->CallStaticObjectMethod(factoryClass, decodeStream, input) : NULL;
    jclass streamClass = env->FindClass("java/io/ByteArrayOutputStream");
    jmethodID streamCtor = streamClass != NULL ? env->GetMethodID(streamClass, "<init>", "()V") : NULL;
    jobject output = streamCtor != NULL ? env->NewObject(streamClass, streamCtor) : NULL;
    jclass formatClass = env->FindClass("android/graphics/Bitmap$CompressFormat");
    jfieldID pngField = formatClass != NULL
            ? env->GetStaticFieldID(formatClass, "PNG", "Landroid/graphics/Bitmap$CompressFormat;") : NULL;
    jobject pngFormat = pngField != NULL ? env->GetStaticObjectField(formatClass, pngField) : NULL;
    jclass bitmapClass = bitmap != NULL ? env->GetObjectClass(bitmap) : NULL;
    jmethodID compress = bitmapClass != NULL
            ? env->GetMethodID(bitmapClass, "compress",
                    "(Landroid/graphics/Bitmap$CompressFormat;ILjava/io/OutputStream;)Z") : NULL;
    jboolean compressed = compress != NULL && pngFormat != NULL && output != NULL
            ? env->CallBooleanMethod(bitmap, compress, pngFormat, 100, output) : JNI_FALSE;
    jmethodID toByteArray = streamClass != NULL
            ? env->GetMethodID(streamClass, "toByteArray", "()[B") : NULL;
    jbyteArray bytes = compressed == JNI_TRUE && toByteArray != NULL
            ? (jbyteArray)env->CallObjectMethod(output, toByteArray) : NULL;
    bool ok = false;
    if (bytes != NULL && !env->ExceptionCheck()) {
        const jsize length = env->GetArrayLength(bytes);
        std::vector<jbyte> data((size_t)length);
        if (length > 0) {
            env->GetByteArrayRegion(bytes, 0, length, data.data());
            if (!env->ExceptionCheck()) {
                FILE *file = fopen(destination.c_str(), "wb");
                if (file != NULL) {
                    ok = fwrite(data.data(), 1, data.size(), file) == data.size();
                    if (fclose(file) != 0) ok = false;
                }
            }
        }
    }
    if (input != NULL) {
        jclass inputClass = env->GetObjectClass(input);
        jmethodID close = inputClass != NULL ? env->GetMethodID(inputClass, "close", "()V") : NULL;
        if (close != NULL) env->CallVoidMethod(input, close);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        ok = false;
    }
    if (activityClass) env->DeleteLocalRef(activityClass);
    if (manager) env->DeleteLocalRef(manager);
    if (managerClass) env->DeleteLocalRef(managerClass);
    if (assetName) env->DeleteLocalRef(assetName);
    if (input) env->DeleteLocalRef(input);
    if (factoryClass) env->DeleteLocalRef(factoryClass);
    if (bitmap) env->DeleteLocalRef(bitmap);
    if (streamClass) env->DeleteLocalRef(streamClass);
    if (output) env->DeleteLocalRef(output);
    if (formatClass) env->DeleteLocalRef(formatClass);
    if (pngFormat) env->DeleteLocalRef(pngFormat);
    if (bitmapClass) env->DeleteLocalRef(bitmapClass);
    if (bytes) env->DeleteLocalRef(bytes);
    return ok;
}

// Install only the four controller-button illustrations used by the multiplayer help panel.
// Keep the larger TBO backgrounds, hosts, interface pieces and radar out of the base APK.
void install_tbo_button_art(const std::string &root) {
    static const char *const files[] = {
            "btn_triangle", "btn_square", "btn_circle", "btn_cross"
    };
    const std::string directory = root + "tbo/ui/";
    mkdir((root + "tbo").c_str(), 0755);
    mkdir(directory.c_str(), 0755);
    for (const char *name : files) {
        const std::string from = std::string("engine_tbo/ui/") + name + ".webp";
        const std::string to = directory + name + ".png";
        const int64_t want = asset_size(from.c_str());
        if (want < 0) {
            fprintf(stderr, "bt3: multiplayer WebP asset missing from APK: %s.webp\\n", name);
            continue;
        }
        if (!decode_webp_asset_to_png(from.c_str(), to)) {
            fprintf(stderr, "bt3: multiplayer WebP decode failed: %s.webp\\n", name);
            continue;
        }
        struct stat st;
        if (stat(to.c_str(), &st) != 0 || st.st_size <= 0) {
            fprintf(stderr, "bt3: multiplayer PNG output invalid: %s.png\\n", name);
            continue;
        }
        fprintf(stderr, "bt3: multiplayer WebP installed: %s.webp (%lld bytes APK -> %lld bytes PNG)\\n",
                name, (long long)want, (long long)st.st_size);
    }
} The Android app's native part (libmain.so).
//   1. The launcher imports the player's own disc image and unpacks it once (port/setup/native.cpp)
//      into the app's internal files/gamedata/iso n before it appears in the library. Tens of thousands of files
//      go in one folder, and the shared storage (Android/data) searches the whole folder for every new name.
//      Installations that earlier versions made in Android/data/com.dragonlr.bt3/files still work from there.
//   2. Reserves the game's 4 GB window, loads the game (libbt3.so) 0x20000000 into it and runs it
//      (port/src/plat_mem.c, "Android").
//   3. Feeds the on-screen buttons (GameActivity.java) to the game as a controller.
// The game's messages go to bt3.log in the same folder.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_system.h>

#include <android/dlext.h>
#include <jni.h>
#include <stdint.h>
#include <climits>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "native.h"
#include "loader_game.h"
#include "loader_input.h"
#include "loader_api.h"
#include "loader_installer.h"
#include "loader_device_info.h"
extern "C" {
#include "plat_characters.h"
}

namespace {

const char *signal_name(int value) {
    switch (value) {
        case SIGSEGV: return "SIGSEGV";
        case SIGABRT: return "SIGABRT";
        case SIGBUS: return "SIGBUS";
        case SIGILL: return "SIGILL";
        case SIGFPE: return "SIGFPE";
        default: return "SIGNAL";
    }
}

void crash_signal_handler(int value, siginfo_t *info, void *) {
    // Keep this handler allocation-free and use only write(), which is signal-safe.
    const char prefix[] = "\n\n=== FALLO NATIVO FATAL ===\nSenal: ";
    (void)write(STDERR_FILENO, prefix, sizeof(prefix) - 1);
    const char *name = signal_name(value);
    size_t length = 0;
    while (name[length] != '\0') ++length;
    (void)write(STDERR_FILENO, name, length);
    const char pidLabel[] = "\nPID: ";
    (void)write(STDERR_FILENO, pidLabel, sizeof(pidLabel) - 1);
    char digits[24];
    unsigned long pid = (unsigned long)getpid();
    size_t used = 0;
    do { digits[used++] = (char)('0' + pid % 10); pid /= 10; } while (pid && used < sizeof(digits));
    while (used) (void)write(STDERR_FILENO, &digits[--used], 1);
    const char codeLabel[] = "\nCodigo: ";
    (void)write(STDERR_FILENO, codeLabel, sizeof(codeLabel) - 1);
    unsigned long code = info != NULL ? (unsigned long)info->si_code : 0;
    used = 0;
    do { digits[used++] = (char)('0' + code % 10); code /= 10; } while (code && used < sizeof(digits));
    while (used) (void)write(STDERR_FILENO, &digits[--used], 1);
    const char addressLabel[] = "\nDireccion: 0x";
    (void)write(STDERR_FILENO, addressLabel, sizeof(addressLabel) - 1);
    static const char hex[] = "0123456789abcdef";
    uintptr_t address = info != NULL ? (uintptr_t)info->si_addr : 0;
    char encoded[sizeof(address) * 2];
    for (size_t i = 0; i < sizeof(address) * 2; ++i) {
        encoded[sizeof(address) * 2 - 1 - i] = hex[address & 15];
        address >>= 4;
    }
    (void)write(STDERR_FILENO, encoded, sizeof(encoded));
    const char tail[] = "\nAndroid debe conservar la tombstone del proceso con la traza nativa.\n";
    (void)write(STDERR_FILENO, tail, sizeof(tail) - 1);
    // SA_RESETHAND restores the default action. Returning lets the fault recur so
    // Android's debuggerd can collect its normal native tombstone and backtrace.
}

void install_crash_handlers() {
    const int signals[] = {SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE};
    struct sigaction action = {};
    action.sa_sigaction = crash_signal_handler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_SIGINFO | SA_RESETHAND;
    for (int value : signals) sigaction(value, &action, NULL);
}

bool is_directory(const std::string &path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

// ------------------------------------------------------------------------------------------------------- the game
int fail(const char *text) {
    fprintf(stderr, "bt3: %s\n", text);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tenkaichi 3", text, NULL);
    return 1;
}


std::string activity_extra(const char *name) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return "";

    jclass activityClass = NULL;
    jobject intent = NULL;
    jclass intentClass = NULL;
    jstring key = NULL;
    jstring value = NULL;
    std::string result;

    // Stop using JNI as soon as one of these operations leaves an exception pending.
    // Clear only exceptions raised while reading this optional launch argument.
    do {
        activityClass = env->GetObjectClass(activity);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (activityClass == NULL) break;

        jmethodID getIntent = env->GetMethodID(
                activityClass, "getIntent", "()Landroid/content/Intent;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (getIntent == NULL) break;

        intent = env->CallObjectMethod(activity, getIntent);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (intent == NULL) break;

        intentClass = env->GetObjectClass(intent);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (intentClass == NULL) break;

        jmethodID getStringExtra = env->GetMethodID(
                intentClass, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;");
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (getStringExtra == NULL) break;

        key = env->NewStringUTF(name);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (key == NULL) break;

        value = (jstring)env->CallObjectMethod(intent, getStringExtra, key);
        if (env->ExceptionCheck()) { env->ExceptionClear(); break; }
        if (value == NULL) break;

        const char *utf = env->GetStringUTFChars(value, NULL);
        if (env->ExceptionCheck()) {
            if (utf != NULL) env->ReleaseStringUTFChars(value, utf);
            env->ExceptionClear();
            break;
        }
        if (utf != NULL) {
            try {
                result.assign(utf);
            } catch (...) {
                env->ReleaseStringUTFChars(value, utf);
                result.clear();
                break;
            }
            env->ReleaseStringUTFChars(value, utf);
        }
    } while (false);

    if (value != NULL) env->DeleteLocalRef(value);
    if (key != NULL) env->DeleteLocalRef(key);
    if (intentClass != NULL) env->DeleteLocalRef(intentClass);
    if (intent != NULL) env->DeleteLocalRef(intent);
    if (activityClass != NULL) env->DeleteLocalRef(activityClass);
    env->DeleteLocalRef(activity);
    return result;
}

bool copy_asset(const char *name, const std::string &to) {
    SDL_IOStream *src = SDL_IOFromFile(name, "rb"); // (a plain name: found in the app's assets)
    if (src == NULL) {
        return false;
    }

    // Stage beside the destination so the final rename stays on the same filesystem.
    const std::string partPath = to + ".part";
    SDL_IOStream *dst = SDL_IOFromFile(partPath.c_str(), "wb");
    if (dst == NULL) {
        SDL_CloseIO(src);
        return false;
    }

    // Keep only a small fixed buffer in memory instead of loading the entire
    // asset before writing it to the app's data directory.
    unsigned char buffer[16 * 1024];
    bool ok = true;
    for (;;) {
        size_t n = SDL_ReadIO(src, buffer, sizeof(buffer));
        size_t written = 0;
        while (written < n) {
            size_t part = SDL_WriteIO(dst, buffer + written, n - written);
            if (part == 0) {
                ok = false;
                break;
            }
            written += part;
        }
        if (!ok) {
            break;
        }
        if (n < sizeof(buffer)) {
            if (SDL_GetIOStatus(src) == SDL_IO_STATUS_ERROR) {
                ok = false;
            }
            break;
        }
    }

    if (!SDL_CloseIO(src)) {
        ok = false;
    }
    if (!SDL_CloseIO(dst)) {
        ok = false;
    }
    if (ok && rename(partPath.c_str(), to.c_str()) != 0) {
        ok = false;
    }
    if (!ok) {
        unlink(partPath.c_str());
    }
    return ok;
}



// The size of an asset, or -1.
int64_t asset_size(const char *name) {
    SDL_IOStream *io = SDL_IOFromFile(name, "rb");
    if (io == NULL) {
        return -1;
    }
    const Sint64 size = SDL_GetIOSize(io);
    SDL_CloseIO(io);
    return size;
}

// The engine's TrueType fonts. menu_text.c (the main menu's headings, the fight panels, the online screens' letters)
// reads fonts/fonts.tsv and the fonts it lists from the app folder; build.sh packages port/third_party/fonts as the
// asset folder engine_fonts. Copied when missing or of another size, so that a replaced font is renewed.
void install_fonts(const std::string &root) {
    size_t listSize = 0;
    void *list = SDL_LoadFile("engine_fonts/fonts.tsv", &listSize);
    if (list == NULL) {
        fprintf(stderr, "bt3: the app has no engine_fonts (the engine's own letters will be missing)\n");
        return;
    }
    std::vector<std::string> files;
    files.push_back("fonts.tsv");
    const std::string text((const char *)list, listSize);
    SDL_free(list);
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.empty() || line[0] == '#') continue;
        const size_t tab = line.find('\t');
        files.push_back(tab == std::string::npos ? line : line.substr(0, tab));
    }
    int copied = 0, failed = 0;
    for (const std::string &file : files) {
        const std::string from = "engine_fonts/" + file;
        const std::string to = root + "fonts/" + file;
        const int64_t want = asset_size(from.c_str());
        if (want < 0) {
            fprintf(stderr, "bt3: font %s is not in the app\n", file.c_str());
            failed++;
            continue;
        }
        struct stat st;
        if (stat(to.c_str(), &st) == 0 && (int64_t)st.st_size == want) continue;
        for (size_t slash = to.find('/', root.size()); slash != std::string::npos; slash = to.find('/', slash + 1)) {
            mkdir(to.substr(0, slash).c_str(), 0755);
        }
        if (copy_asset(from.c_str(), to)) {
            copied++;
        } else {
            fprintf(stderr, "bt3: font %s could not be copied\n", file.c_str());
            failed++;
        }
    }
    fprintf(stderr, "bt3: fonts: %zu listed, %d copied, %d failed\n", files.size(), copied, failed);
}

// Android's BitmapFactory has native WebP support. Decode the compact APK asset to a PNG
// in the app's working directory because the GS artwork loader consumes PNG files.
bool decode_webp_asset_to_png(const char *asset, const std::string &destination) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject activity = SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return false;

    jclass activityClass = env->GetObjectClass(activity);
    jmethodID getAssets = activityClass != NULL
            ? env->GetMethodID(activityClass, "getAssets", "()Landroid/content/res/AssetManager;") : NULL;
    jobject manager = getAssets != NULL ? env->CallObjectMethod(activity, getAssets) : NULL;
    jclass managerClass = manager != NULL ? env->GetObjectClass(manager) : NULL;
    jmethodID openAsset = managerClass != NULL
            ? env->GetMethodID(managerClass, "open", "(Ljava/lang/String;)Ljava/io/InputStream;") : NULL;
    jstring assetName = env->NewStringUTF(asset);
    jobject input = openAsset != NULL && assetName != NULL
            ? env->CallObjectMethod(manager, openAsset, assetName) : NULL;
    jclass factoryClass = env->FindClass("android/graphics/BitmapFactory");
    jmethodID decodeStream = factoryClass != NULL
            ? env->GetStaticMethodID(factoryClass, "decodeStream",
                    "(Ljava/io/InputStream;)Landroid/graphics/Bitmap;") : NULL;
    jobject bitmap = decodeStream != NULL && input != NULL
            ? env->CallStaticObjectMethod(factoryClass, decodeStream, input) : NULL;
    jclass streamClass = env->FindClass("java/io/ByteArrayOutputStream");
    jmethodID streamCtor = streamClass != NULL ? env->GetMethodID(streamClass, "<init>", "()V") : NULL;
    jobject output = streamCtor != NULL ? env->NewObject(streamClass, streamCtor) : NULL;
    jclass formatClass = env->FindClass("android/graphics/Bitmap$CompressFormat");
    jfieldID pngField = formatClass != NULL
            ? env->GetStaticFieldID(formatClass, "PNG", "Landroid/graphics/Bitmap$CompressFormat;") : NULL;
    jobject pngFormat = pngField != NULL ? env->GetStaticObjectField(formatClass, pngField) : NULL;
    jclass bitmapClass = bitmap != NULL ? env->GetObjectClass(bitmap) : NULL;
    jmethodID compress = bitmapClass != NULL
            ? env->GetMethodID(bitmapClass, "compress",
                    "(Landroid/graphics/Bitmap$CompressFormat;ILjava/io/OutputStream;)Z") : NULL;
    jboolean compressed = compress != NULL && pngFormat != NULL && output != NULL
            ? env->CallBooleanMethod(bitmap, compress, pngFormat, 100, output) : JNI_FALSE;
    jmethodID toByteArray = streamClass != NULL
            ? env->GetMethodID(streamClass, "toByteArray", "()[B") : NULL;
    jbyteArray bytes = compressed == JNI_TRUE && toByteArray != NULL
            ? (jbyteArray)env->CallObjectMethod(output, toByteArray) : NULL;
    bool ok = false;
    if (bytes != NULL && !env->ExceptionCheck()) {
        const jsize length = env->GetArrayLength(bytes);
        std::vector<jbyte> data((size_t)length);
        if (length > 0) {
            env->GetByteArrayRegion(bytes, 0, length, data.data());
            if (!env->ExceptionCheck()) {
                FILE *file = fopen(destination.c_str(), "wb");
                if (file != NULL) {
                    ok = fwrite(data.data(), 1, data.size(), file) == data.size();
                    if (fclose(file) != 0) ok = false;
                }
            }
        }
    }
    if (input != NULL) {
        jclass inputClass = env->GetObjectClass(input);
        jmethodID close = inputClass != NULL ? env->GetMethodID(inputClass, "close", "()V") : NULL;
        if (close != NULL) env->CallVoidMethod(input, close);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
        ok = false;
    }
    if (activityClass) env->DeleteLocalRef(activityClass);
    if (manager) env->DeleteLocalRef(manager);
    if (managerClass) env->DeleteLocalRef(managerClass);
    if (assetName) env->DeleteLocalRef(assetName);
    if (input) env->DeleteLocalRef(input);
    if (factoryClass) env->DeleteLocalRef(factoryClass);
    if (bitmap) env->DeleteLocalRef(bitmap);
    if (streamClass) env->DeleteLocalRef(streamClass);
    if (output) env->DeleteLocalRef(output);
    if (formatClass) env->DeleteLocalRef(formatClass);
    if (pngFormat) env->DeleteLocalRef(pngFormat);
    if (bitmapClass) env->DeleteLocalRef(bitmapClass);
    if (bytes) env->DeleteLocalRef(bytes);
    return ok;
}

// Install only the four controller-button illustrations used by the multiplayer help panel.
// Keep the larger TBO backgrounds, hosts, interface pieces and radar out of the base APK.
void install_tbo_button_art(const std::string &root) {
    static const char *const files[] = {
            "btn_triangle.png", "btn_square.png", "btn_circle.png", "btn_cross.png"
    };
    const std::string directory = root + "tbo/ui/";
    mkdir((root + "tbo").c_str(), 0755);
    mkdir(directory.c_str(), 0755);
    for (const char *file : files) {
        const std::string from = std::string("engine_tbo/ui/") + file;
        const std::string to = directory + file;
        const int64_t want = asset_size(from.c_str());
        struct stat st;
        if (want < 0) {
            fprintf(stderr, "bt3: multiplayer button art missing from APK: %s\\n", file);
            continue;
        }
        /* Always refresh these four small files. Older APKs installed a larger artwork set,
           and a same-sized stale file must not survive an application update. */
        if (!copy_asset(from.c_str(), to)) {
            fprintf(stderr, "bt3: multiplayer button art could not be installed: %s\\n", file);
            continue;
        }
        if (stat(to.c_str(), &st) != 0 || (int64_t)st.st_size != want) {
            fprintf(stderr, "bt3: multiplayer button art verification failed: %s\\n", file);
            continue;
        }
        fprintf(stderr, "bt3: multiplayer button art installed: %s (%lld bytes)\\n",
                file, (long long)want);
    }
}

// Install the bundled English catalogs into the shared app folder. Existing files are user data:
// never replace a user's translated or edited catalog during an application update.
void install_translations(const std::string &root) {
    static const char *const files[] = {
            "labels/en.json",
            "port/en.json"
    };
    for (const char *file : files) {
        const std::string from = std::string("engine_translations/") + file;
        const std::string to = root + "translations/" + file;
        struct stat st;
        if (stat(to.c_str(), &st) == 0) {
            continue;
        }
        if (asset_size(from.c_str()) < 0) {
            continue;
        }
        for (size_t slash = to.find('/', root.size()); slash != std::string::npos; slash = to.find('/', slash + 1)) {
            mkdir(to.substr(0, slash).c_str(), 0755);
        }
        copy_asset(from.c_str(), to);
    }
}

void append_json_string(std::string &out, const char *value) {
    static const char hex[] = "0123456789abcdef";
    out += '"';
    if (value != NULL) {
        for (const unsigned char *p = (const unsigned char *)value; *p != 0; ++p) {
            if (*p == '"' || *p == '\\') {
                out += '\\';
                out += (char)*p;
            } else if (*p < 0x20) {
                out += "\\u00";
                out += hex[*p >> 4];
                out += hex[*p & 15];
            } else {
                out += (char)*p;
            }
        }
    }
    out += '"';
}

std::string character_catalog_json(const char *directory) {
    PortCharacterInfo packages[PORT_CHARACTER_MAX];
    std::vector<PortCharacterAssetInfo> assets(PORT_CHARACTER_MAX_ASSETS);
    int count = PortCharacters_EnumerateDirectory(directory, packages, PORT_CHARACTER_MAX);
    std::string json;
    json.reserve(4096);
    json += "{\"schema\":1,\"packages\":[";
    if (count < 0) count = 0;
    for (int i = 0; i < count; ++i) {
        if (i != 0) json += ',';
        const PortCharacterInfo &info = packages[i];
        json += "{\"runtime_id\":";
        json += std::to_string((unsigned long long)info.runtime_id);
        json += ",\"base_character_id\":";
        json += std::to_string(info.base_character_id);
        json += ",\"id\":";
        append_json_string(json, info.package_id);
        json += ",\"name\":";
        append_json_string(json, info.name);
        json += ",\"version\":";
        append_json_string(json, info.version);
        json += ",\"directory\":";
        append_json_string(json, info.directory);
        int asset_count = PortCharacters_GetPackageAssets(
                &info, assets.data(), (int)assets.size());
        if (asset_count < 0) asset_count = 0;
        json += ",\"assets_count\":";
        json += std::to_string(asset_count);
        json += ",\"assets\":[";
        for (int a = 0; a < asset_count; ++a) {
            if (a != 0) json += ',';
            json += "{\"path\":";
            append_json_string(json, assets[a].relative_path);
            json += ",\"size_bytes\":";
            json += std::to_string((unsigned long long)assets[a].size_bytes);
            json += '}';
        }
        json += "]}";
    }
    json += "]}";
    return json;
}

} // namespace

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_GameActivity_nativeRunning(JNIEnv *, jclass) {
    return Android_InputIsGameRunning() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_com_dragonlr_bt3_GameActivity_nativeTrimCaches(JNIEnv *, jclass) {
    if (Android_InputIsGameRunning()) {
        Android_GameApiTrimCaches();
    }
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_GameActivity_nativeSettingsOpen(JNIEnv *, jclass) {
    return Android_GameApiSettingsOpen() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_GameActivity_nativeToggleSettings(JNIEnv *, jclass) {
    return Android_GameApiToggleSettings() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_GameActivity_nativeMenuTouch(JNIEnv *, jclass) {
    return Android_GameApiMenuTouch() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_GameActivity_nativeMiscButton(JNIEnv *, jclass, jint click) {
    return Android_GameApiMiscButton((int)click) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_com_dragonlr_bt3_GameActivity_nativeAppPause(JNIEnv *, jclass, jboolean paused) {
    Android_GameApiAppPause(paused == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL Java_com_dragonlr_bt3_GameActivity_nativeThermal(JNIEnv *, jclass, jint status) {
    Android_GameApiThermal((int)status);
}

extern "C" JNIEXPORT void JNICALL Java_com_dragonlr_bt3_GameActivity_nativeButton(JNIEnv *, jclass, jint button, jboolean down) {
    Android_InputButton(button, down);
}

extern "C" JNIEXPORT void JNICALL Java_com_dragonlr_bt3_GameActivity_nativeAxis(JNIEnv *, jclass, jint axis, jint value) {
    Android_InputAxis(axis, value);
}

// The launcher performs the one-time extraction before adding an ISO to its library.
extern "C" JNIEXPORT jbyteArray JNICALL Java_com_dragonlr_bt3_LauncherActivity_nativeGetCharacterCatalog(
        JNIEnv *env, jclass, jstring charactersDirectory) {
    if (charactersDirectory == NULL) return NULL;
    const char *directory = env->GetStringUTFChars(charactersDirectory, NULL);
    if (directory == NULL) return NULL;

    jbyteArray result = NULL;
    try {
        std::string json = character_catalog_json(directory);
        if (json.size() <= (size_t)INT_MAX) {
            result = env->NewByteArray((jsize)json.size());
            if (result != NULL && !json.empty()) {
                env->SetByteArrayRegion(result, 0, (jsize)json.size(),
                                        reinterpret_cast<const jbyte *>(json.data()));
            }
        }
    } catch (...) {
        // Do not allow native allocation/serialization failures to unwind through JNI.
        result = NULL;
    }

    env->ReleaseStringUTFChars(charactersDirectory, directory);
    return result;
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_IsoExtractionService_nativeStartExtraction(
        JNIEnv *env, jclass, jstring root, jstring iso, jstring installName, jstring diagnosticPath) {
    if (root == NULL || iso == NULL || installName == NULL || diagnosticPath == NULL) return JNI_FALSE;
    const char *r = NULL, *i = NULL, *n = NULL, *d = NULL;
    bool started = false;
    try {
        r = env->GetStringUTFChars(root, NULL);
        if (r != NULL) i = env->GetStringUTFChars(iso, NULL);
        if (i != NULL) n = env->GetStringUTFChars(installName, NULL);
        if (n != NULL) d = env->GetStringUTFChars(diagnosticPath, NULL);
        if (r != NULL && i != NULL && n != NULL && d != NULL) {
            std::string rootPath(r);
            if (rootPath.empty() || rootPath.back() != '/') rootPath += '/';
            Native_SetDiagnosticPath(d);
            started = Native_Start(rootPath, i, "", n);
        }
    } catch (...) {
        started = false;
    }
    if (r != NULL) env->ReleaseStringUTFChars(root, r);
    if (i != NULL) env->ReleaseStringUTFChars(iso, i);
    if (n != NULL) env->ReleaseStringUTFChars(installName, n);
    if (d != NULL) env->ReleaseStringUTFChars(diagnosticPath, d);
    return started ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jstring JNICALL Java_com_dragonlr_bt3_IsoExtractionService_nativePollExtraction(
        JNIEnv *env, jclass) {
    std::string line;
    return Native_Poll(line) ? env->NewStringUTF(line.c_str()) : NULL;
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_IsoExtractionService_nativeExtractionRunning(
        JNIEnv *, jclass) {
    return Native_Running() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_IsoExtractionService_nativeJoinExtraction(
        JNIEnv *, jclass) {
    try {
        return Native_Join() ? JNI_TRUE : JNI_FALSE;
    } catch (...) {
        return JNI_FALSE;
    }
}

int main(int, char **) {
    const char *external = SDL_GetAndroidExternalStoragePath();
    if (external == NULL) {
        return fail("No se puede usar el almacenamiento de la app.");
    }
    const std::string root = std::string(external) + "/";
    if (chdir(root.c_str()) != 0) {
        return fail("No se puede abrir la carpeta de la app.");
    }
    const std::string diagnosticPath = activity_extra("dragonlr.diagnostic.path");
    const std::string logPath = diagnosticPath.empty() ? root + "bt3.log" : diagnosticPath;
    int logFd = open(logPath.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (logFd >= 0) {
        dup2(logFd, STDERR_FILENO);
        dup2(logFd, STDOUT_FILENO);
        close(logFd);
    }
    setvbuf(stderr, NULL, _IONBF, 0);
    setvbuf(stdout, NULL, _IONBF, 0);
    install_crash_handlers();
    fprintf(stderr, "\n=== MOTOR NATIVO / PROCESO :game ===\n");
    fprintf(stderr, "bt3: Android, data in %s\n", root.c_str());
    fprintf(stderr, "bt3: registro unificado: %s\n", logPath.c_str());
    fprintf(stderr, "bt3: PID=%ld\n", (long)getpid());
    if (!copy_asset("bt3.dat", root + "bt3.dat") || !copy_asset("bt3.mem", root + "bt3.mem")) {
        return fail("Faltan archivos dentro de la app (bt3.dat / bt3.mem).");
    }
    install_fonts(root);
    install_translations(root);
    install_tbo_button_art(root);
    // The creepy easter egg uses miniaudio's file decoder (fopen), not SDL's
    // APK asset stream, so make its bundled clip available in the working directory.
    {
        const int64_t want = asset_size("sys_01.mp3");
        const std::string target = root + "sys_01.mp3";
        struct stat st;
        if (want >= 0 &&
            (stat(target.c_str(), &st) != 0 || (int64_t)st.st_size != want) &&
            !copy_asset("sys_01.mp3", target)) {
            fprintf(stderr, "bt3: creepy easter egg audio could not be installed\n");
        }
    }
    const std::string selectedIso = activity_extra("dragonlr.iso.path");
    const std::string installName = activity_extra("dragonlr.iso.install");
    const char *internal = SDL_GetAndroidInternalStoragePath();
    std::string dataBase = internal != NULL ? std::string(internal) + "/" : root;
    if (!Native_Installed(dataBase, installName) && Native_Installed(root, installName)) {
        dataBase = root; // unpacked into the shared storage by an earlier version
    }
    if (!Native_Installed(dataBase, installName) && !Android_InstallGameData(dataBase, selectedIso, installName)) {
        return 0;
    }
    setenv("HOME", root.c_str(), 1);
    setenv("TMPDIR", root.c_str(), 1);
    // The launcher, Java touch overlay and native in-game settings share this file.
    setenv("BT3_SETTINGS", (root + "bt3_settings.txt").c_str(), 1);
    setenv("BT3_PROGRAM", (root + "bt3").c_str(), 1);
    const std::string dataRoot = dataBase + "gamedata/" + (installName.empty() ? "" : installName + "/");
    fprintf(stderr, "bt3: game data in %s\n", dataRoot.c_str());
    setenv("BT3_DATA", dataRoot.c_str(), 1);
    setenv("BT3_GS", "gpu", 1);
    // Keep every user-added resource in the same shared folders shown by the Launcher.
    // Lua scripts and disc-file replacements both use the shared gamedata/mods directory.
    const std::string modsDir = root + "gamedata/mods";
    setenv("BT3_MODS", modsDir.c_str(), 1);

    // Songs are always read from the shared library-level songs folder.
    const std::string songsDir = root + "songs";
    setenv("BT3_SONGS", songsDir.c_str(), 1);

    // Keep compatibility with the older shared gamedata/stages location, but prefer stages/.
    const std::string stagesDir = root + "stages";
    const std::string legacyStagesDir = root + "gamedata/stages";
    const std::string selectedStagesDir =
            !is_directory(stagesDir) && is_directory(legacyStagesDir) ? legacyStagesDir : stagesDir;
    setenv("BT3_STAGES", selectedStagesDir.c_str(), 1);
    // What the launcher downloads (Extra modules, map packs) lives in the app's private storage, where a file
    // manager does not reach. The engine reads it as a second folder after the shared one.
    if (internal != NULL) {
        const std::string privateContent = std::string(internal) + "/content/";
        setenv("BT3_MODS_PRIVATE", (privateContent + "mods/Extra").c_str(), 1);
        setenv("BT3_STAGES_PRIVATE", (privateContent + "stages").c_str(), 1);
        fprintf(stderr, "bt3: private downloads in %s\n", privateContent.c_str());
    }
    fprintf(stderr, "bt3: shared mods in %s\n", modsDir.c_str());
    fprintf(stderr, "bt3: shared songs in %s\n", songsDir.c_str());
    fprintf(stderr, "bt3: shared stages in %s\n", selectedStagesDir.c_str());

    std::string why;
    void *game = Android_LoadGame(why);
    if (game == NULL) {
        return fail(why.c_str());
    }
    if (!Android_GameApiResolve(game)) {
        return fail("La biblioteca del juego no tiene su punto de entrada.");
    }
    PortDeviceInfo deviceInfo;
    if (Android_DeviceInfoQuery(&deviceInfo)) {
        Android_GameApiSetDeviceInfo(&deviceInfo);
    }
    static char name[] = "bt3";
    static char *argv[] = {name, NULL};
    Android_InputSetGameRunning(true);
    fprintf(stderr, "bt3: entrando en Port_AndroidMain\n");
    int result = Android_GameApiRun(1, argv);
    Android_InputSetGameRunning(false);
    Android_GameApiReset();
    fprintf(stderr, "bt3: Port_AndroidMain retorno con codigo %d\n", result);
    fprintf(stderr, "=== FIN NORMAL DEL MOTOR NATIVO ===\n");
    _exit(result); // the library cannot be started a second time in the same process
}
