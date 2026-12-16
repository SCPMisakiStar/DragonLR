#include "plat_device.h"

#include <stddef.h>
#include <string.h>

static PortDeviceInfo sPortDeviceInfo;
static int sPortDeviceInfoReady;

int Port_DeviceInfoGet(PortDeviceInfo *out_info) {
    if (out_info == NULL || !sPortDeviceInfoReady) {
        return 0;
    }
    *out_info = sPortDeviceInfo;
    return 1;
}

enum PortDeviceProfile Port_DeviceProfileGet(const PortDeviceInfo *info) {
    const uint64_t fourGiB = UINT64_C(4) * 1024 * 1024 * 1024;
    const uint64_t eightGiB = UINT64_C(8) * 1024 * 1024 * 1024;

    if (info == NULL || info->total_system_memory_bytes == 0 ||
            info->cpu_cores_online == 0) {
        return PORT_DEVICE_PROFILE_UNKNOWN;
    }

    /*
     * Deliberately conservative, coarse CPU/RAM bands. They are descriptive
     * only: GPU capability is not inferred and no graphics setting is changed.
     */
    if (info->total_system_memory_bytes <= fourGiB || info->cpu_cores_online <= 4) {
        return PORT_DEVICE_PROFILE_CONSTRAINED;
    }
    if (info->total_system_memory_bytes <= eightGiB || info->cpu_cores_online <= 6) {
        return PORT_DEVICE_PROFILE_STANDARD;
    }
    return PORT_DEVICE_PROFILE_HIGH;
}

int Port_MemoryBudgetGet(const PortDeviceInfo *info, PortMemoryBudget *out_budget) {
    const uint64_t maxBudget = UINT64_C(64) * 1024 * 1024;
    uint64_t available, totalLimit, availableLimit, budget;

    if (info == NULL || out_budget == NULL ||
            info->version != PORT_DEVICE_INFO_VERSION ||
            info->struct_size < offsetof(PortDeviceInfo, available_system_memory_bytes) +
                                sizeof(info->available_system_memory_bytes) ||
            info->total_system_memory_bytes == 0 ||
            info->available_system_memory_bytes == 0) {
        return 0;
    }

    available = info->available_system_memory_bytes;
    if (available > info->total_system_memory_bytes) {
        available = info->total_system_memory_bytes;
    }

    /*
     * Keep the advisory pool small relative to both currently available and
     * physical memory. This is not an OS guarantee; callers must still handle
     * allocation failure and refresh the device snapshot before later policy
     * decisions. The fixed ceiling prevents high-RAM phones from inflating it.
     */
    availableLimit = available / 8u;
    totalLimit = info->total_system_memory_bytes / 32u;
    budget = availableLimit < totalLimit ? availableLimit : totalLimit;
    if (budget > maxBudget) {
        budget = maxBudget;
    }
    if (budget == 0) {
        return 0;
    }

    memset(out_budget, 0, sizeof(*out_budget));
    out_budget->version = PORT_MEMORY_BUDGET_VERSION;
    out_budget->struct_size = sizeof(*out_budget);
    out_budget->recommended_total_bytes = budget;
    out_budget->cache_bytes = budget / 2u;
    out_budget->preload_bytes = budget / 4u;
    out_budget->transient_bytes = budget - out_budget->cache_bytes - out_budget->preload_bytes;
    return 1;
}

#if defined(BT3_ANDROID)
void Port_AndroidSetDeviceInfo(const PortDeviceInfo *info) {
    if (info == NULL || info->version != PORT_DEVICE_INFO_VERSION ||
            info->struct_size < offsetof(PortDeviceInfo, abi) + sizeof(info->abi)) {
        return;
    }

    /*
     * The loader calls this once, before entering Port_AndroidMain.
     * Engine worker threads are created only after that call, so the
     * immutable snapshot is safely published through thread creation.
     */
    memcpy(&sPortDeviceInfo, info,
            info->struct_size < sizeof(sPortDeviceInfo) ? info->struct_size : sizeof(sPortDeviceInfo));
    sPortDeviceInfo.version = PORT_DEVICE_INFO_VERSION;
    sPortDeviceInfo.struct_size = sizeof(sPortDeviceInfo);
    sPortDeviceInfoReady = 1;
}
#endif
