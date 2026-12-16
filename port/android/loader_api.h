#ifndef DRAGONLR_ANDROID_LOADER_API_H
#define DRAGONLR_ANDROID_LOADER_API_H

bool Android_GameApiResolve(void *library);
int Android_GameApiRun(int argc, char **argv);
bool Android_GameApiSettingsOpen(void);
void Android_GameApiTrimCaches(void);
void Android_GameApiReset(void);

#endif
