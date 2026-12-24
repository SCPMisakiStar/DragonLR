#ifndef DRAGONLR_ANDROID_LOADER_API_H
#define DRAGONLR_ANDROID_LOADER_API_H

#include "plat_device.h"

bool Android_GameApiResolve(void *library);
int Android_GameApiRun(int argc, char **argv);
void Android_GameApiSetDeviceInfo(const PortDeviceInfo *info);
bool Android_GameApiSettingsOpen(void);
void Android_GameApiToggleSettings(void);
bool Android_GameApiMenuTouch(void);
bool Android_GameApiMiscButton(int click);
void Android_GameApiAppPause(bool paused);
void Android_GameApiThermal(int status);
void Android_GameApiTrimCaches(void);
void Android_GameApiReset(void);

#endif
