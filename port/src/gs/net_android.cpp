#include "net_android.h"

#if defined(__ANDROID__)
#include <SDL3/SDL_system.h>
#include <jni.h>
#include <string.h>

/* GameActivity.httpRequest, from the matchmaking thread. The class is taken from the activity: FindClass on a
   native thread does not see the app's classes. */
static int request(JNIEnv *env, const char *url, const char *json, const char *const *headers, char *out, size_t size) {
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (activity == NULL) return 0;
    jmethodID method = env->GetMethodID(env->GetObjectClass(activity), "httpRequest",
                                        "(Ljava/lang/String;[B[Ljava/lang/String;)[B");
    if (method == NULL) return 0;

    jsize count = 0;
    while (headers != NULL && headers[count] != NULL) count++;
    jobjectArray lines = env->NewObjectArray(count, env->FindClass("java/lang/String"), NULL);
    if (lines == NULL) return 0;
    for (jsize i = 0; i < count; i++) {
        jstring line = env->NewStringUTF(headers[i]);
        if (line == NULL) return 0;
        env->SetObjectArrayElement(lines, i, line);
    }

    /* The body goes as bytes, exactly as it was signed. */
    jbyteArray body = NULL;
    if (json != NULL) {
        jsize length = (jsize)strlen(json);
        body = env->NewByteArray(length);
        if (body == NULL) return 0;
        env->SetByteArrayRegion(body, 0, length, (const jbyte *)json);
    }

    jstring address = env->NewStringUTF(url);
    if (address == NULL) return 0;
    jbyteArray answer = (jbyteArray)env->CallObjectMethod(activity, method, address, body, lines);
    if (env->ExceptionCheck() || answer == NULL) return 0;

    size_t length = (size_t)env->GetArrayLength(answer);
    if (length > size - 1) length = size - 1;
    env->GetByteArrayRegion(answer, 0, (jsize)length, (jbyte *)out);
    out[length] = '\0';
    return length > 0;
}

extern "C" int PortAndroidNet_Http(const char *url, const char *json, const char *const *headers, char *out, size_t size) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    if (env == NULL || url == NULL || out == NULL || size == 0 || env->PushLocalFrame(16) != 0) return 0;
    int ok = request(env, url, json, headers, out, size);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    env->PopLocalFrame(NULL);
    return ok;
}
#endif
