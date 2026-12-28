#ifndef DRAGONLR_PORT_DEVICE_H
#define DRAGONLR_PORT_DEVICE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PORT_DEVICE_INFO_VERSION 1u
#define PORT_MEMORY_BUDGET_VERSION 1u

enum PortDeviceAbi {
    PORT_DEVICE_ABI_UNKNOWN = 0,
    PORT_DEVICE_ABI_ARM64 = 1
};

enum PortDeviceProfile {
    PORT_DEVICE_PROFILE_UNKNOWN = 0,
    PORT_DEVICE_PROFILE_CONSTRAINED = 1,
    PORT_DEVICE_PROFILE_STANDARD = 2,
    PORT_DEVICE_PROFILE_HIGH = 3
};

/*
 * Read-only snapshot of Android hardware/runtime properties.
 * Zero means that a field could not be queried. Append fields only;
 * consumers must check version and struct_size before using extensions.
 */
typedef struct PortDeviceInfo {
    uint32_t version;
    uint32_t struct_size;
    uint64_t total_system_memory_bytes;
    uint64_t available_system_memory_bytes;
    uint32_t page_size_bytes;
    uint32_t cpu_cores_online;
    uint32_t cpu_cores_configured;
    uint32_t android_api_level;
    uint32_t abi;
} PortDeviceInfo;

typedef struct PortMemoryBudget {
    uint32_t version;
    uint32_t struct_size;
    uint64_t recommended_total_bytes;
    uint64_t cache_bytes;
    uint64_t preload_bytes;
    uint64_t transient_bytes;
} PortMemoryBudget;

/* Returns nonzero when the Android loader supplied a valid snapshot. */
int Port_DeviceInfoGet(PortDeviceInfo *out_info);

/*
 * Coarse CPU/RAM classification only; it says nothing about GPU limits.
 * Returns UNKNOWN unless both total RAM and online CPU count are known.
 * This classification never changes user settings or renderer behavior.
 */
enum PortDeviceProfile Port_DeviceProfileGet(const PortDeviceInfo *info);

/*
 * Derives an advisory process-memory budget from the supplied snapshot.
 * The result is a planning ceiling, not a reservation or a guarantee.
 * Returns zero if total or available memory is unknown.
 */
int Port_MemoryBudgetGet(const PortDeviceInfo *info, PortMemoryBudget *out_budget);

#if defined(BT3_ANDROID)
/* Called by libmain.so before Port_AndroidMain creates engine threads. */
void Port_AndroidSetDeviceInfo(const PortDeviceInfo *info);
/* Updates only available memory; safe to call from Android's memory callback. */
void Port_AndroidUpdateAvailableMemory(uint64_t available_bytes);
#endif

#ifdef __cplusplus
}
#endif

#endif
