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
