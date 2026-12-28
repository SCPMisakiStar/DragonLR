#include "loader_api.h"
#include "loader_device_info.h"

#include <atomic>
#include <condition_variable>
#include <dlfcn.h>
#include <mutex>
#include <thread>

namespace {

using GameMainFunction = int (*)(int, char **);
using DeviceInfoSetFunction = void (*)(const PortDeviceInfo *);
using DeviceMemoryUpdateFunction = void (*)(uint64_t);
using UiOpenFunction = int (*)(void);
using CacheTrimFunction = void (*)(void);

std::atomic<GameMainFunction> sGameMain(nullptr);
std::atomic<DeviceInfoSetFunction> sDeviceInfoSet(nullptr);
std::atomic<DeviceMemoryUpdateFunction> sDeviceMemoryUpdate(nullptr);
std::atomic<UiOpenFunction> sUiOpen(nullptr);
std::atomic<UiOpenFunction> sToggleSettings(nullptr);
std::atomic<UiOpenFunction> sMenuTouch(nullptr);
typedef int (*MiscFunction)(int);
std::atomic<MiscFunction> sMisc(nullptr);
std::atomic<MiscFunction> sAppPause(nullptr);
std::atomic<MiscFunction> sThermal(nullptr);
std::atomic<CacheTrimFunction> sCacheTrim(nullptr);

// Keep borrowed library entry points alive until every call has returned.
std::mutex sApiCallMutex;
std::condition_variable sApiCallDone;
bool sApiCallsAccepted = false;
unsigned sActiveApiCalls = 0;

// Android can report memory pressure repeatedly. Keep at most one pending trim;
// the worker performs the expensive renderer/GPU coordination off the UI thread.
std::condition_variable sTrimWake;
std::thread sTrimWorker;
bool sTrimPending = false;
bool sTrimStop = false;

class ApiCallGuard {
public:
    ApiCallGuard() {
        std::lock_guard<std::mutex> lock(sApiCallMutex);
        if (sApiCallsAccepted) {
            ++sActiveApiCalls;
            mActive = true;
        }
    }

    ~ApiCallGuard() {
        if (!mActive) return;
        std::lock_guard<std::mutex> lock(sApiCallMutex);
        if (--sActiveApiCalls == 0) {
            sApiCallDone.notify_all();
        }
    }

    explicit operator bool() const { return mActive; }

    ApiCallGuard(const ApiCallGuard &) = delete;
    ApiCallGuard &operator=(const ApiCallGuard &) = delete;

private:
    bool mActive = false;
};

void trim_caches_now(void) {
    uint64_t availableBytes = 0;
    DeviceMemoryUpdateFunction updateMemory = sDeviceMemoryUpdate.load(std::memory_order_acquire);
    if (updateMemory != nullptr && Android_DeviceMemoryAvailableQuery(&availableBytes)) {
        updateMemory(availableBytes);
    }

    CacheTrimFunction trim = sCacheTrim.load(std::memory_order_acquire);
    if (trim != nullptr) {
        trim();
    }
}

void trim_worker_main(void) {
    std::unique_lock<std::mutex> lock(sApiCallMutex);
    for (;;) {
        sTrimWake.wait(lock, [] { return sTrimStop || sTrimPending; });
        if (sTrimStop) {
            return;
        }

        // Clearing the flag here coalesces any burst into at most one follow-up.
        sTrimPending = false;
        lock.unlock();
        {
            ApiCallGuard call;
            if (call) {
                trim_caches_now();
            }
        }
        lock.lock();
    }
}

} // namespace

bool Android_GameApiResolve(void *library) {
    if (library == nullptr) {
        Android_GameApiReset();
        return false;
    }

    GameMainFunction run = reinterpret_cast<GameMainFunction>(
            dlsym(library, "Port_AndroidMain"));
    if (run == nullptr) {
        Android_GameApiReset();
        return false;
    }

    DeviceInfoSetFunction deviceInfoSet = reinterpret_cast<DeviceInfoSetFunction>(
            dlsym(library, "Port_AndroidSetDeviceInfo"));
    DeviceMemoryUpdateFunction deviceMemoryUpdate = reinterpret_cast<DeviceMemoryUpdateFunction>(
            dlsym(library, "Port_AndroidUpdateAvailableMemory"));
    UiOpenFunction uiOpen = reinterpret_cast<UiOpenFunction>(
            dlsym(library, "Port_AndroidUiOpen"));
    UiOpenFunction toggleSettings = reinterpret_cast<UiOpenFunction>(
            dlsym(library, "Port_AndroidToggleSettings"));
    UiOpenFunction menuTouch = reinterpret_cast<UiOpenFunction>(
            dlsym(library, "Port_AndroidMenuTouch"));
    MiscFunction misc = reinterpret_cast<MiscFunction>(
            dlsym(library, "Port_AndroidMiscButton"));
    MiscFunction appPause = reinterpret_cast<MiscFunction>(
            dlsym(library, "Port_AndroidAppPause"));
    MiscFunction thermal = reinterpret_cast<MiscFunction>(
            dlsym(library, "Port_AndroidThermal"));
    CacheTrimFunction cacheTrim = reinterpret_cast<CacheTrimFunction>(
            dlsym(library, "Port_AndroidTrimCaches"));

    {
        std::lock_guard<std::mutex> lock(sApiCallMutex);
        sDeviceInfoSet.store(deviceInfoSet, std::memory_order_release);
        sDeviceMemoryUpdate.store(deviceMemoryUpdate, std::memory_order_release);
        sUiOpen.store(uiOpen, std::memory_order_release);
        sToggleSettings.store(toggleSettings, std::memory_order_release);
        sMenuTouch.store(menuTouch, std::memory_order_release);
        sMisc.store(misc, std::memory_order_release);
        sAppPause.store(appPause, std::memory_order_release);
        sThermal.store(thermal, std::memory_order_release);
        sCacheTrim.store(cacheTrim, std::memory_order_release);
        sGameMain.store(run, std::memory_order_release);
        sTrimPending = false;
        sTrimStop = false;
        sApiCallsAccepted = true;
    }
    return true;
}

int Android_GameApiRun(int argc, char **argv) {
    // The main entry point borrows code from libbt3.so just like the auxiliary
    // callbacks. Keep it inside the same lifetime barrier so reset cannot clear
    // the API or allow the library to be unloaded while the game is still running.
    ApiCallGuard call;
    if (!call) return 1;

    GameMainFunction run = sGameMain.load(std::memory_order_acquire);
    return run != nullptr ? run(argc, argv) : 1;
}

void Android_GameApiSetDeviceInfo(const PortDeviceInfo *info) {
    ApiCallGuard call;
    if (!call || info == nullptr) return;

    DeviceInfoSetFunction setInfo = sDeviceInfoSet.load(std::memory_order_acquire);
    if (setInfo != nullptr) {
        setInfo(info);
    }
}

bool Android_GameApiSettingsOpen(void) {
    ApiCallGuard call;
    if (!call) return false;

    UiOpenFunction isOpen = sUiOpen.load(std::memory_order_acquire);
    return isOpen != nullptr && isOpen() != 0;
}

bool Android_GameApiToggleSettings(void) {
    ApiCallGuard call;
    if (!call) return false;

    UiOpenFunction toggle = sToggleSettings.load(std::memory_order_acquire);
    return toggle != nullptr && toggle() != 0;
}

bool Android_GameApiMenuTouch(void) {
    ApiCallGuard call;
    if (!call) return false;

    UiOpenFunction active = sMenuTouch.load(std::memory_order_acquire);
    return active != nullptr && active() != 0;
}

bool Android_GameApiMiscButton(int click) {
    ApiCallGuard call;
    if (!call) return false;

    MiscFunction active = sMisc.load(std::memory_order_acquire);
    return active != nullptr && active(click) != 0;
}

void Android_GameApiAppPause(bool paused) {
    ApiCallGuard call;
    if (!call) return;

    MiscFunction active = sAppPause.load(std::memory_order_acquire);
    if (active != nullptr) active(paused ? 1 : 0);
}

void Android_GameApiThermal(int status) {
    ApiCallGuard call;
    if (!call) return;

    MiscFunction active = sThermal.load(std::memory_order_acquire);
    if (active != nullptr) active(status);
}

void Android_GameApiTrimCaches(void) {
    bool runSynchronously = false;
    {
        std::lock_guard<std::mutex> lock(sApiCallMutex);
        if (!sApiCallsAccepted || sTrimStop) {
            return;
        }

        if (!sTrimWorker.joinable()) {
            // Thread creation can fail on memory-constrained devices. Preserve the
            // old synchronous behavior as a safe fallback rather than dropping trim.
            try {
                sTrimWorker = std::thread(trim_worker_main);
            } catch (...) {
                runSynchronously = true;
            }
        }

        if (runSynchronously) {
            // The guard is acquired after releasing this mutex below.
        } else {
            sTrimPending = true;
            sTrimWake.notify_one();
        }
    }

    if (runSynchronously) {
        ApiCallGuard call;
        if (call) {
            trim_caches_now();
        }
    }
}

void Android_GameApiReset(void) {
    std::thread worker;
    {
        std::lock_guard<std::mutex> lock(sApiCallMutex);
        sApiCallsAccepted = false;
        sTrimStop = true;
        sTrimPending = false;
        if (sTrimWorker.joinable()) {
            worker = std::move(sTrimWorker);
        }
    }

    sTrimWake.notify_all();
    if (worker.joinable()) {
        worker.join();
    }

    std::unique_lock<std::mutex> lock(sApiCallMutex);
    sApiCallDone.wait(lock, [] { return sActiveApiCalls == 0; });

    sGameMain.store(nullptr, std::memory_order_release);
    sDeviceInfoSet.store(nullptr, std::memory_order_release);
    sDeviceMemoryUpdate.store(nullptr, std::memory_order_release);
    sUiOpen.store(nullptr, std::memory_order_release);
    sToggleSettings.store(nullptr, std::memory_order_release);
    sMenuTouch.store(nullptr, std::memory_order_release);
    sMisc.store(nullptr, std::memory_order_release);
    sAppPause.store(nullptr, std::memory_order_release);
    sThermal.store(nullptr, std::memory_order_release);
    sCacheTrim.store(nullptr, std::memory_order_release);
}
