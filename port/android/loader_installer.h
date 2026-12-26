#ifndef DRAGONLR_ANDROID_LOADER_INSTALLER_H
#define DRAGONLR_ANDROID_LOADER_INSTALLER_H

#include <string>

bool Android_InstallGameData(const std::string &root, const std::string &requestedIso,
        const std::string &installName);

#endif
