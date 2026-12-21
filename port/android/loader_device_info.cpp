#include "loader_device_info.h"

#include <android/api-level.h>

#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

namespace {

uint64_t pages_to_bytes(long pages, long pageSize) {
    if (pages <= 0 || pageSize <= 0) {
        return 0;
    }
    const uint64_t count = static_cast<uint64_t>(pages);
    const uint64_t size = static_cast<uint64_t>(pageSize);
    return count > UINT64_MAX / size ? UINT64_MAX : count * size;
}

uint32_t positive_count(long value) {
    return value > 0 ? static_cast<uint32_t>(value > UINT_MAX ? UINT_MAX : value) : 0;
}

} // namespace

bool Android_DeviceMemoryAvailableQuery(uint64_t *out_available_bytes) {
    if (out_available_bytes == nullptr) {
        return false;
    }
    *out_available_bytes = 0;

    FILE *meminfo = fopen("/proc/meminfo", "r");
    if (meminfo != nullptr) {
        char line[256];
        while (fgets(line, sizeof(line), meminfo) != nullptr) {
            unsigned long long availableKiB = 0;
            if (sscanf(line, "MemAvailable: %llu kB", &availableKiB) == 1) {
                *out_available_bytes = availableKiB > UINT64_MAX / 1024u
                        ? UINT64_MAX : static_cast<uint64_t>(availableKiB) * 1024u;
                break;
            }
        }
        fclose(meminfo);
    }

    if (*out_available_bytes == 0) {
#if defined(_SC_AVPHYS_PAGES)
        const long pageSize = sysconf(_SC_PAGESIZE);
        const long availablePages = sysconf(_SC_AVPHYS_PAGES);
        *out_available_bytes = pages_to_bytes(availablePages, pageSize);
#endif
    }
    return *out_available_bytes != 0;
}

bool Android_DeviceInfoQuery(PortDeviceInfo *out_info) {
    if (out_info == nullptr) {
        return false;
    }

    memset(out_info, 0, sizeof(*out_info));
    out_info->version = PORT_DEVICE_INFO_VERSION;
    out_info->struct_size = sizeof(*out_info);

    const long pageSize = sysconf(_SC_PAGESIZE);
    const long totalPages = sysconf(_SC_PHYS_PAGES);
#if defined(_SC_NPROCESSORS_ONLN)
    out_info->cpu_cores_online = positive_count(sysconf(_SC_NPROCESSORS_ONLN));
#endif
#if defined(_SC_NPROCESSORS_CONF)
    out_info->cpu_cores_configured = positive_count(sysconf(_SC_NPROCESSORS_CONF));
#endif

    out_info->page_size_bytes = pageSize > 0 ? positive_count(pageSize) : 0;
    out_info->total_system_memory_bytes = pages_to_bytes(totalPages, pageSize);
    (void)Android_DeviceMemoryAvailableQuery(&out_info->available_system_memory_bytes);

    const int apiLevel = android_get_device_api_level();
    out_info->android_api_level = apiLevel > 0 ? static_cast<uint32_t>(apiLevel) : 0;

#if defined(__aarch64__)
    out_info->abi = PORT_DEVICE_ABI_ARM64;
#endif

    return true;
}
