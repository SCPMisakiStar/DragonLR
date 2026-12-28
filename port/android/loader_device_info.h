#ifndef DRAGONLR_ANDROID_LOADER_DEVICE_INFO_H
#define DRAGONLR_ANDROID_LOADER_DEVICE_INFO_H

#include "plat_device.h"

bool Android_DeviceInfoQuery(PortDeviceInfo *out_info);
bool Android_DeviceMemoryAvailableQuery(uint64_t *out_available_bytes);

#endif
