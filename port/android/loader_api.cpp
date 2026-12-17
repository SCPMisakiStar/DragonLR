#include "loader_api.h"
#include "loader_device_info.h"

#include <atomic>
#include <condition_variable>
#include <dlfcn.h>
#include <mutex>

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
std::atomic<CacheTrimFunction> sCacheTrim(nullptr);

// A callback may arrive on Android's main thread while the game library is
// returning. Keep every borrowed function pointer alive until its call ends.
std::mutex sApiCallMutex;
std::condition_variable sApiCallDone;
bool sApiCallsAccepted = false;
unsigned sActiveApiCalls = 0;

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
    CacheTrimFunction cacheTrim = reinterpret_cast<CacheTrimFunction>(
            dlsym(library, "Port_AndroidTrimCaches"));

    {
        std::lock_guard<std::mutex> lock(sApiCallMutex);
        sDeviceInfoSet.store(deviceInfoSet, std::memory_order_release);
        sDeviceMemoryUpdate.store(deviceMemoryUpdate, std::memory_order_release);
        sUiOpen.store(uiOpen, std::memory_order_release);
        sCacheTrim.store(cacheTrim, std::memory_order_release);
        sGameMain.store(run, std::memory_order_release);
        sApiCallsAccepted = true;
    }
    return true;
}

int Android_GameApiRun(int argc, char **argv) {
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

void Android_GameApiTrimCaches(void) {
    ApiCallGuard call;
    if (!call) return;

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

void Android_GameApiReset(void) {
    std::unique_lock<std::mutex> lock(sApiCallMutex);
    sApiCallsAccepted = false;
    sApiCallDone.wait(lock, [] { return sActiveApiCalls == 0; });

    sGameMain.store(nullptr, std::memory_order_release);
    sDeviceInfoSet.store(nullptr, std::memory_order_release);
    sDeviceMemoryUpdate.store(nullptr, std::memory_order_release);
    sUiOpen.store(nullptr, std::memory_order_release);
    sCacheTrim.store(nullptr, std::memory_order_release);
}
