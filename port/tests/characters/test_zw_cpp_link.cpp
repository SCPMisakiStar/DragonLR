#include "plat_zw_runtime.h"
#include "plat_zw_provider.h"

void *zwarriors_jni_link_check(void) {
    return reinterpret_cast<void *>(&PortZwRuntime_InstallRecipePackageFromAndroidEx);
}

void *zwarriors_provider_link_check(void) {
    return reinterpret_cast<void *>(&PortZwProvider_ResolveResource);
}
