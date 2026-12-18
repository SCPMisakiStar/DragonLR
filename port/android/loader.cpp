// The Android app's native part (libmain.so).
//   1. The launcher imports the player's own disc image and unpacks it once (port/setup/native.cpp)
//      into the app's internal files/gamedata/iso n before it appears in the library. Tens of thousands of files
//      go in one folder, and the shared storage (Android/data) searches the whole folder for every new name.
//      Installations that earlier versions made in Android/data/com.dragonlr.bt3/files still work from there.
//   2. Reads render_mode from bt3_settings.txt, then loads exactly one isolated renderer library
//      (port/src/plat_mem.c, "Android").
//   3. Feeds the on-screen buttons (GameActivity.java) to the game as a controller.
// The game's messages go to bt3.log in the same folder.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_system.h>

#include <android/dlext.h>
#include <dlfcn.h>
#include <jni.h>
#include <stdint.h>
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

namespace {

std::atomic<bool> sGameRunning(false);
using TouchCaptureFunction = int (*)(int, float, float);
using TouchEventFunction = void (*)(int, int, float, float, unsigned long long);
using TouchOutputSetter = void (*)(void (*)(int, int, int));
std::atomic<TouchCaptureFunction> sTouchCapture(nullptr);
std::atomic<TouchEventFunction> sTouchEvent(nullptr);
void touch_output(int kind, int index, int value);

/* Route SDL's log callback into the same redirected stderr used by the session log. */
void SDLCALL session_log_output(void *, int category, SDL_LogPriority priority, const char *message) {
    fprintf(stderr, "SDL[%d][%d]: %s\\n", category, (int)priority, message != NULL ? message : "");
}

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
using UiOpenFunction = int (*)(void);
std::atomic<UiOpenFunction> sUiOpenFunction(nullptr);

bool is_directory(const std::string &path) {
    struct stat info;
    return stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

// ------------------------------------------------------------------------------------------------ the first start
std::mutex sPickLock;
std::string sPicked;
bool sPickDone = false;

void SDLCALL picked(void *, const char *const *list, int) {
    std::lock_guard<std::mutex> lock(sPickLock);
    sPicked = list != NULL && list[0] != NULL ? list[0] : "";
    sPickDone = true;
}

void draw(SDL_Renderer *r, const std::vector<std::string> &lines) {
    int w = 0, h = 0;
    SDL_GetRenderOutputSize(r, &w, &h);
    float scale = h / 240.0f < 1.0f ? 1.0f : h / 240.0f;
    SDL_SetRenderScale(r, scale, scale);
    SDL_SetRenderDrawColor(r, 12, 16, 32, 255);
    SDL_RenderClear(r);
    SDL_SetRenderDrawColor(r, 255, 255, 255, 255);
    float y = 24;
    for (const std::string &l : lines) {
        // (the built-in font is 8 x 8: long lines are cut to the screen's width)
        size_t per = (size_t)((w / scale - 24) / 8);
        for (size_t at = 0; at == 0 || at < l.size(); at += per ? per : 1) {
            SDL_RenderDebugText(r, 12, y, l.substr(at, per).c_str());
            y += 14;
        }
    }
    SDL_RenderPresent(r);
}

// true: the data is there; false: the player left.
bool install(const std::string &root, const std::string &requestedIso, const std::string &installName) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "bt3: SDL: %s\n", SDL_GetError());
        return false;
    }
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    if (!SDL_CreateWindowAndRenderer("Tenkaichi 3", 1280, 720, SDL_WINDOW_FULLSCREEN, &window, &renderer)) {
        fprintf(stderr, "bt3: window: %s\n", SDL_GetError());
        return false;
    }
    std::string status, error;
    bool picking = false, working = false, done = false, quit = false;
    if (!requestedIso.empty()) {
        working = true;
        status = "Abriendo la ISO seleccionada...";
        Native_Start(root, requestedIso, "", installName);
    }
    while (!done && !quit) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_KEY_DOWN && e.key.key == SDLK_AC_BACK)) {
                quit = true;
            } else if ((e.type == SDL_EVENT_FINGER_UP || e.type == SDL_EVENT_GAMEPAD_BUTTON_UP) && !picking && !working) {
                {
                    std::lock_guard<std::mutex> lock(sPickLock);
                    sPickDone = false;
                }
                picking = true;
                error.clear();
                SDL_ShowOpenFileDialog(picked, NULL, window, NULL, 0, NULL, false);
            }
        }
        if (picking) {
            std::lock_guard<std::mutex> lock(sPickLock);
            if (sPickDone) {
                picking = false;
                if (!sPicked.empty()) {
                    working = true;
                    status = "Abriendo la ISO...";
                    SDL_DisableScreenSaver();
                    Native_Start(root, sPicked, "", installName);
                }
            }
        }
        std::string line;
        while (Native_Poll(line)) {
            fprintf(stderr, "bt3: setup: %s\n", line.c_str());
            if (line.rfind("@done", 0) == 0) {
                done = true;
            } else if (line.rfind("@stopped ", 0) == 0) {
                error = line.substr(9);
                working = false;
            } else if (line.rfind("@note ", 0) == 0) {
                status = "Copiando: " + line.substr(6);
            } else if (line.rfind("@step ", 0) == 0) {
                status = line.substr(6);
            }
        }
        std::vector<std::string> lines = {"Dragon Ball Z Budokai Tenkaichi 3", "Port para Android (en pruebas)", ""};
        if (working) {
            lines.insert(lines.end(), {"Preparando los datos del juego.", "No cierres la app ni apagues la pantalla.", "", status});
        } else {
            lines.insert(lines.end(), {"Toca la pantalla y elige tu ISO:", "version USA (SLUS-21678), sin modificar, formato .iso", "",
                                       "Necesitas varios GB libres."});
            if (!error.empty()) {
                // the installer writes line breaks as the two characters \n
                lines.push_back("");
                for (size_t a = 0; a <= error.size();) {
                    size_t b = error.find("\\n", a);
                    lines.push_back(error.substr(a, b == std::string::npos ? b : b - a));
                    if (b == std::string::npos) {
                        break;
                    }
                    a = b + 2;
                }
            }
        }
        draw(renderer, lines);
        SDL_Delay(30);
    }
    Native_Join();
    SDL_EnableScreenSaver();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return done;
}

// ------------------------------------------------------------------------------------------------------- the game
int fail(const char *text) {
    fprintf(stderr, "bt3: %s\n", text);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tenkaichi 3", text, NULL);
    return 1;
}

int read_render_mode(void) {
    FILE *fp = fopen("bt3_settings.txt", "r");
    char line[128];
    int mode = 1; // default to Alxcs: keeps existing installs on their current implementation
    if (fp != NULL) {
        while (fgets(line, sizeof(line), fp) != NULL) {
            int value;
            if (sscanf(line, " render_mode=%d", &value) == 1) {
                mode = value;
            }
        }
        fclose(fp);
    }
    return mode == 0 ? 0 : 1;
}

void *load_game(const char *library, std::string &why) {
    const uint64_t kSize = 1ull << 32, kGameAt = 0x20000000ull, kGameMax = 0x40000000ull;
    for (uint64_t w = 0x2000000000ull; w < 0x7000000000ull; w += kSize) {
        void *p = mmap((void *)w, kSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p != (void *)w) {
            if (p != MAP_FAILED) {
                munmap(p, kSize);
            }
            continue;
        }
        fprintf(stderr, "bt3: window at %p\n", p);
        android_dlextinfo info = {};
        info.flags = ANDROID_DLEXT_RESERVED_ADDRESS;
        info.reserved_addr = (void *)(w + kGameAt);
        info.reserved_size = (size_t)kGameMax;
        void *h = android_dlopen_ext(library, RTLD_NOW, &info);
        if (h == NULL) {
            const char *e = dlerror();
            why = std::string("No se pudo cargar el juego: ") + (e != NULL ? e : "?");
        }
        return h;
    }
    why = "No hay un espacio de memoria libre de 4 GB para el juego.";
    return NULL;
}

std::string activity_extra(const char *name) {
    JNIEnv *env = (JNIEnv *)SDL_GetAndroidJNIEnv();
    jobject activity = (jobject)SDL_GetAndroidActivity();
    if (env == NULL || activity == NULL) return "";
    jclass activityClass = env->GetObjectClass(activity);
    jmethodID getIntent = activityClass != NULL
            ? env->GetMethodID(activityClass, "getIntent", "()Landroid/content/Intent;") : NULL;
    jobject intent = getIntent != NULL ? env->CallObjectMethod(activity, getIntent) : NULL;
    jclass intentClass = intent != NULL ? env->GetObjectClass(intent) : NULL;
    jmethodID getStringExtra = intentClass != NULL
            ? env->GetMethodID(intentClass, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;") : NULL;
    jstring key = env->NewStringUTF(name);
    jstring value = getStringExtra != NULL && key != NULL
            ? (jstring)env->CallObjectMethod(intent, getStringExtra, key) : NULL;
    std::string result;
    if (value != NULL) {
        const char *utf = env->GetStringUTFChars(value, NULL);
        if (utf != NULL) {
            result.assign(utf);
            env->ReleaseStringUTFChars(value, utf);
        }
        env->DeleteLocalRef(value);
    }
    if (key != NULL) env->DeleteLocalRef(key);
    if (intentClass != NULL) env->DeleteLocalRef(intentClass);
    if (intent != NULL) env->DeleteLocalRef(intent);
    if (activityClass != NULL) env->DeleteLocalRef(activityClass);
    env->DeleteLocalRef(activity);
    return result;
}

bool copy_asset(const char *name, const std::string &to) {
    size_t n = 0;
    void *p = SDL_LoadFile(name, &n); // (a plain name: found in the app's assets)
    bool ok = p != NULL && SDL_SaveFile(to.c_str(), p, n);
    SDL_free(p);
    return ok;
}

// ---------------------------------------------------------------------------------------------- on-screen buttons
std::mutex sPadLock;
SDL_Joystick *sPad = NULL;
bool sNativeButtons[SDL_GAMEPAD_BUTTON_COUNT] = {};
bool sModButtons[SDL_GAMEPAD_BUTTON_COUNT] = {};
Sint16 sNativeAxes[SDL_GAMEPAD_AXIS_COUNT] = {};
Sint16 sModAxes[SDL_GAMEPAD_AXIS_COUNT] = {};
bool sModAxisSet[SDL_GAMEPAD_AXIS_COUNT] = {};
SDL_Joystick *touch_pad(void);

void touch_output(int kind, int index, int value) {
    std::lock_guard<std::mutex> lock(sPadLock);
    if (SDL_Joystick *pad = touch_pad()) {
        if (kind == 0 && index >= 0 && index < SDL_GAMEPAD_BUTTON_COUNT) {
            sModButtons[index] = value != 0;
            SDL_SetJoystickVirtualButton(pad, index, sModButtons[index] || sNativeButtons[index]);
        } else if ((kind == 1 || kind == 2) && index >= 0 && index < SDL_GAMEPAD_AXIS_COUNT) {
            if (kind == 2) sModAxisSet[index] = false;
            else { sModAxisSet[index] = true; sModAxes[index] = (Sint16)value; }
            SDL_SetJoystickVirtualAxis(pad, index, sModAxisSet[index] ? sModAxes[index] : sNativeAxes[index]);
        }
    }
}
SDL_Joystick *touch_pad(void) {
    if (sPad == NULL && sGameRunning && SDL_WasInit(SDL_INIT_GAMEPAD)) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Touch controls";
        SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
        sPad = id != 0 ? SDL_OpenJoystick(id) : NULL;
        if (sPad != NULL) { // triggers at rest
            sNativeAxes[SDL_GAMEPAD_AXIS_LEFT_TRIGGER] = SDL_JOYSTICK_AXIS_MIN;
            sNativeAxes[SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] = SDL_JOYSTICK_AXIS_MIN;
            SDL_SetJoystickVirtualAxis(sPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
            SDL_SetJoystickVirtualAxis(sPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
        } else {
            fprintf(stderr, "bt3: no touch controller: %s\n", SDL_GetError());
        }
    }
    return sPad;
}

} // namespace

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_GameActivity_nativeRunning(JNIEnv *, jclass) {
    return sGameRunning ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_GameActivity_nativeSettingsOpen(JNIEnv *, jclass) {
    UiOpenFunction isOpen = sUiOpenFunction.load(std::memory_order_acquire);
    return isOpen != nullptr && isOpen() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_com_dragonlr_bt3_GameActivity_nativeButton(JNIEnv *, jclass, jint button, jboolean down) {
    std::lock_guard<std::mutex> lock(sPadLock);
    if (SDL_Joystick *pad = touch_pad()) {
        if (button >= 0 && button < SDL_GAMEPAD_BUTTON_COUNT) {
            sNativeButtons[button] = down == JNI_TRUE;
            SDL_SetJoystickVirtualButton(pad, button, sNativeButtons[button] || sModButtons[button]);
        }
    }
}

extern "C" JNIEXPORT void JNICALL Java_com_dragonlr_bt3_GameActivity_nativeAxis(JNIEnv *, jclass, jint axis, jint value) {
    std::lock_guard<std::mutex> lock(sPadLock);
    if (SDL_Joystick *pad = touch_pad()) {
        if (axis >= 0 && axis < SDL_GAMEPAD_AXIS_COUNT) {
            sNativeAxes[axis] = (Sint16)value;
            SDL_SetJoystickVirtualAxis(pad, axis, sModAxisSet[axis] ? sModAxes[axis] : sNativeAxes[axis]);
        }
    }
}
extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_GameActivity_nativeTouch(
        JNIEnv *, jclass, jint action, jint pointer, jfloat x, jfloat y, jlong timeMs) {
    TouchCaptureFunction capture=sTouchCapture.load(std::memory_order_acquire);
    TouchEventFunction event=sTouchEvent.load(std::memory_order_acquire);
    if(!capture || !event || !capture(pointer,x,y)) return JNI_FALSE;
    event(action,pointer,x,y,(unsigned long long)timeMs);
    return JNI_TRUE;
}

// The launcher performs the one-time extraction before adding an ISO to its library.
extern "C" JNIEXPORT void JNICALL Java_com_dragonlr_bt3_LauncherActivity_nativeStartExtraction(
        JNIEnv *env, jclass, jstring root, jstring iso, jstring installName, jstring diagnosticPath) {
    if (root == NULL || iso == NULL || installName == NULL || diagnosticPath == NULL) return;
    const char *r = env->GetStringUTFChars(root, NULL);
    const char *i = env->GetStringUTFChars(iso, NULL);
    const char *n = env->GetStringUTFChars(installName, NULL);
    const char *d = env->GetStringUTFChars(diagnosticPath, NULL);
    if (r != NULL && i != NULL && n != NULL && d != NULL) {
        std::string rootPath(r);
        if (rootPath.empty() || rootPath.back() != '/') rootPath += '/';
        Native_SetDiagnosticPath(d);
        Native_Start(rootPath, i, "", n);
    }
    if (r != NULL) env->ReleaseStringUTFChars(root, r);
    if (i != NULL) env->ReleaseStringUTFChars(iso, i);
    if (n != NULL) env->ReleaseStringUTFChars(installName, n);
    if (d != NULL) env->ReleaseStringUTFChars(diagnosticPath, d);
}

extern "C" JNIEXPORT jstring JNICALL Java_com_dragonlr_bt3_LauncherActivity_nativePollExtraction(
        JNIEnv *env, jclass) {
    std::string line;
    return Native_Poll(line) ? env->NewStringUTF(line.c_str()) : NULL;
}

extern "C" JNIEXPORT jboolean JNICALL Java_com_dragonlr_bt3_LauncherActivity_nativeExtractionRunning(
        JNIEnv *, jclass) {
    return Native_Running() ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_com_dragonlr_bt3_LauncherActivity_nativeJoinExtraction(
        JNIEnv *, jclass) {
    Native_Join();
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
    SDL_SetLogOutputFunction(session_log_output, NULL);
    SDL_Log("bt3: SDL log redirection active; SDL messages are routed to the session log");
    install_crash_handlers();
    fprintf(stderr, "\n=== MOTOR NATIVO / PROCESO :game ===\n");
    fprintf(stderr, "bt3: Android, data in %s\n", root.c_str());
    fprintf(stderr, "bt3: registro unificado: %s\n", logPath.c_str());
    fprintf(stderr, "bt3: PID=%ld\n", (long)getpid());
    const int renderMode = read_render_mode();
    const char *renderName = renderMode == 0 ? "Horizontal (main)" : "Vertical (Alxcs)";
    const char *gameLibrary = renderMode == 0 ? "libbt3_main.so" : "libbt3_alxcs.so";
    const char *dataAsset = renderMode == 0 ? "bt3_main.dat" : "bt3_alxcs.dat";
    const char *memoryAsset = renderMode == 0 ? "bt3_main.mem" : "bt3_alxcs.mem";
    fprintf(stderr, "bt3: render implementation: %s (%s)\\n", renderName, gameLibrary);
    if (!copy_asset(dataAsset, root + "bt3.dat") || !copy_asset(memoryAsset, root + "bt3.mem")) {
        return fail("Faltan los archivos de datos de la implementacion de render seleccionada.");
    }
    if (!copy_asset("sys_01.mp3", root + "sys_01.mp3")) {
        fprintf(stderr, "bt3: aviso: no se pudo copiar sys_01.mp3; el easter egg de audio no estará disponible.\n");
    }
    const std::string selectedIso = activity_extra("dragonlr.iso.path");
    const std::string installName = activity_extra("dragonlr.iso.install");
    const char *internal = SDL_GetAndroidInternalStoragePath();
    std::string dataBase = internal != NULL ? std::string(internal) + "/" : root;
    if (!Native_Installed(dataBase, installName) && Native_Installed(root, installName)) {
        dataBase = root; // unpacked into the shared storage by an earlier version
    }
    if (!Native_Installed(dataBase, installName) && !install(dataBase, selectedIso, installName)) {
        return 0;
    }
    setenv("HOME", root.c_str(), 1);
    setenv("TMPDIR", root.c_str(), 1);
    setenv("BT3_PROGRAM", (root + "bt3").c_str(), 1);
    const std::string dataRoot = dataBase + "gamedata/" + (installName.empty() ? "" : installName + "/");
    fprintf(stderr, "bt3: game data in %s\n", dataRoot.c_str());
    setenv("BT3_DATA", dataRoot.c_str(), 1);
    setenv("BT3_GS", "gpu", 1);
    setenv("BT3_STAGE_HD_DEBUG", "1", 1); // temporary full-screen ImGui diagnostics for embedded stage textures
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
    fprintf(stderr, "bt3: shared mods in %s\n", modsDir.c_str());
    fprintf(stderr, "bt3: shared songs in %s\n", songsDir.c_str());
    fprintf(stderr, "bt3: shared stages in %s\n", selectedStagesDir.c_str());

    std::string why;
    void *game = load_game(gameLibrary, why);
    if (game == NULL) {
        return fail(why.c_str());
    }
    sUiOpenFunction.store((UiOpenFunction)dlsym(game, "Port_AndroidUiOpen"), std::memory_order_release);
    sTouchCapture.store((TouchCaptureFunction)dlsym(game, "Mods_TouchShouldCapture"), std::memory_order_release);
    sTouchEvent.store((TouchEventFunction)dlsym(game, "Mods_TouchEvent"), std::memory_order_release);
    TouchOutputSetter setTouchOutput=(TouchOutputSetter)dlsym(game,"Mods_TouchSetOutput");
    if(setTouchOutput) setTouchOutput(touch_output);
    if(!sTouchCapture.load() || !sTouchEvent.load() || !setTouchOutput)
        fprintf(stderr,"bt3: Lua touch bridge unavailable; touch zones disabled.\n");
    int (*run)(int, char **) = (int (*)(int, char **))dlsym(game, "Port_AndroidMain");
    if (run == NULL) {
        return fail("La biblioteca del juego no tiene su punto de entrada.");
    }
    static char name[] = "bt3";
    static char *argv[] = {name, NULL};
    sGameRunning = true;
    fprintf(stderr, "bt3: entrando en Port_AndroidMain\n");
    int result = run(1, argv);
    sGameRunning = false;
    sUiOpenFunction.store(nullptr, std::memory_order_release);
    sTouchCapture.store(nullptr, std::memory_order_release);
    sTouchEvent.store(nullptr, std::memory_order_release);
    fprintf(stderr, "bt3: Port_AndroidMain retorno con codigo %d\n", result);
    fprintf(stderr, "=== FIN NORMAL DEL MOTOR NATIVO ===\n");
    _exit(result); // the library cannot be started a second time in the same process
}
