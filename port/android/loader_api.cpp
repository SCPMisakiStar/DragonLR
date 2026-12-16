#include "loader_api.h"

#include <atomic>
#include <dlfcn.h>

namespace {

using GameMainFunction = int (*)(int, char **);
using DeviceInfoSetFunction = void (*)(const PortDeviceInfo *);
using UiOpenFunction = int (*)(void);
using CacheTrimFunction = void (*)(void);

std::atomic<GameMainFunction> sGameMain(nullptr);
std::atomic<DeviceInfoSetFunction> sDeviceInfoSet(nullptr);
std::atomic<UiOpenFunction> sUiOpen(nullptr);
std::atomic<CacheTrimFunction> sCacheTrim(nullptr);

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
    UiOpenFunction uiOpen = reinterpret_cast<UiOpenFunction>(
            dlsym(library, "Port_AndroidUiOpen"));
    CacheTrimFunction cacheTrim = reinterpret_cast<CacheTrimFunction>(
            dlsym(library, "Port_AndroidTrimCaches"));

    sDeviceInfoSet.store(deviceInfoSet, std::memory_order_release);
    sUiOpen.store(uiOpen, std::memory_order_release);
    sCacheTrim.store(cacheTrim, std::memory_order_release);
    sGameMain.store(run, std::memory_order_release);
    return true;
}

int Android_GameApiRun(int argc, char **argv) {
    GameMainFunction run = sGameMain.load(std::memory_order_acquire);
    return run != nullptr ? run(argc, argv) : 1;
}

void Android_GameApiSetDeviceInfo(const PortDeviceInfo *info) {
    DeviceInfoSetFunction setInfo = sDeviceInfoSet.load(std::memory_order_acquire);
    if (setInfo != nullptr && info != nullptr) {
        setInfo(info);
    }
}

bool Android_GameApiSettingsOpen(void) {
    UiOpenFunction isOpen = sUiOpen.load(std::memory_order_acquire);
    return isOpen != nullptr && isOpen() != 0;
}

void Android_GameApiTrimCaches(void) {
    CacheTrimFunction trim = sCacheTrim.load(std::memory_order_acquire);
    if (trim != nullptr) {
        trim();
    }
}

void Android_GameApiReset(void) {
    sGameMain.store(nullptr, std::memory_order_release);
    sDeviceInfoSet.store(nullptr, std::memory_order_release);
    sUiOpen.store(nullptr, std::memory_order_release);
    sCacheTrim.store(nullptr, std::memory_order_release);
}
