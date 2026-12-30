#include "vulkan_probe.h"

#include <cstdio>
#include <cstring>
#include <vector>

#if defined(__ANDROID__)
#include <dlfcn.h>
#define VK_USE_PLATFORM_ANDROID_KHR 1
#include <vulkan/vulkan.h>

namespace {
const char* device_type_name(VkPhysicalDeviceType t) {
    switch (t) {
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrada";
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discreta";
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual";
        case VK_PHYSICAL_DEVICE_TYPE_CPU: return "cpu";
        default: return "otra";
    }
}
bool has_ext(const std::vector<VkExtensionProperties>& v, const char* name) {
    for (const auto& e : v) if (!std::strcmp(e.extensionName, name)) return true;
    return false;
}
}  // namespace

extern "C" int ttt_vulkan_probe(void) {
    void* lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { std::printf("vulkan: libvulkan.so no disponible en este dispositivo\n"); return 0; }
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
    if (!gipa) { std::printf("vulkan: falta vkGetInstanceProcAddr\n"); dlclose(lib); return 0; }
    auto enumVer = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(gipa(nullptr, "vkEnumerateInstanceVersion"));
    uint32_t instVer = VK_API_VERSION_1_0;
    if (enumVer) enumVer(&instVer);
    std::printf("vulkan: version de instancia %u.%u.%u\n", VK_API_VERSION_MAJOR(instVer), VK_API_VERSION_MINOR(instVer), VK_API_VERSION_PATCH(instVer));

    auto createInst = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
    if (!createInst) { std::printf("vulkan: falta vkCreateInstance\n"); dlclose(lib); return 0; }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "TTTRecomp";
    app.apiVersion = instVer >= VK_API_VERSION_1_1 ? VK_API_VERSION_1_1 : VK_API_VERSION_1_0;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    VkResult r = createInst(&ci, nullptr, &inst);
    if (r != VK_SUCCESS || !inst) { std::printf("vulkan: vkCreateInstance fallo (%d)\n", (int)r); dlclose(lib); return 0; }

    auto destroyInst = reinterpret_cast<PFN_vkDestroyInstance>(gipa(inst, "vkDestroyInstance"));
    auto enumPd = reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(gipa(inst, "vkEnumeratePhysicalDevices"));
    auto getProps = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(gipa(inst, "vkGetPhysicalDeviceProperties"));
    auto getFeat = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures>(gipa(inst, "vkGetPhysicalDeviceFeatures"));
    auto getQf = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(gipa(inst, "vkGetPhysicalDeviceQueueFamilyProperties"));
    auto getMem = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(gipa(inst, "vkGetPhysicalDeviceMemoryProperties"));
    auto enumExt = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(gipa(inst, "vkEnumerateDeviceExtensionProperties"));
    int usable = 0;
    if (enumPd && getProps && getFeat && getQf && getMem && enumExt && destroyInst) {
        uint32_t n = 0;
        enumPd(inst, &n, nullptr);
        std::vector<VkPhysicalDevice> devs(n);
        if (n) enumPd(inst, &n, devs.data());
        std::printf("vulkan: %u dispositivo(s)\n", n);
        for (uint32_t i = 0; i < n; i++) {
            VkPhysicalDeviceProperties p;
            getProps(devs[i], &p);
            VkPhysicalDeviceFeatures f;
            getFeat(devs[i], &f);
            std::printf("vulkan: [%u] %s | %s | API %u.%u.%u | controlador 0x%08X | vendor 0x%04X device 0x%04X\n", i, p.deviceName,
                        device_type_name(p.deviceType), VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
                        VK_API_VERSION_PATCH(p.apiVersion), p.driverVersion, p.vendorID, p.deviceID);
            std::printf("vulkan: [%u] textura max %u, uniform max %u B, push constants %u B, anisotropia %d, dualSrcBlend %d, independentBlend %d\n", i,
                        p.limits.maxImageDimension2D, p.limits.maxUniformBufferRange, p.limits.maxPushConstantsSize,
                        (int)f.samplerAnisotropy, (int)f.dualSrcBlend, (int)f.independentBlend);
            uint32_t nq = 0;
            getQf(devs[i], &nq, nullptr);
            std::vector<VkQueueFamilyProperties> qf(nq);
            if (nq) getQf(devs[i], &nq, qf.data());
            bool gfx = false;
            for (uint32_t q = 0; q < nq; q++) {
                std::printf("vulkan: [%u] cola %u: %u, graficos %d computo %d transferencia %d\n", i, q, qf[q].queueCount,
                            (int)!!(qf[q].queueFlags & VK_QUEUE_GRAPHICS_BIT), (int)!!(qf[q].queueFlags & VK_QUEUE_COMPUTE_BIT),
                            (int)!!(qf[q].queueFlags & VK_QUEUE_TRANSFER_BIT));
                if (qf[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) gfx = true;
            }
            VkPhysicalDeviceMemoryProperties mp;
            getMem(devs[i], &mp);
            unsigned long long local_mb = 0;
            for (uint32_t h = 0; h < mp.memoryHeapCount; h++)
                if (mp.memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) local_mb += mp.memoryHeaps[h].size >> 20;
            uint32_t ne = 0;
            enumExt(devs[i], nullptr, &ne, nullptr);
            std::vector<VkExtensionProperties> ext(ne);
            if (ne) enumExt(devs[i], nullptr, &ne, ext.data());
            std::printf("vulkan: [%u] memoria local %llu MB | swapchain %d, maintenance1 %d\n", i, local_mb,
                        (int)has_ext(ext, "VK_KHR_swapchain"), (int)has_ext(ext, "VK_KHR_maintenance1"));
            if (gfx && p.apiVersion >= VK_API_VERSION_1_1 && has_ext(ext, "VK_KHR_swapchain")) usable = 1;
        }
        destroyInst(inst, nullptr);
    }
    std::printf("vulkan: sonda H0 %s (solo informativa, el dibujado sigue siendo por software)\n", usable ? "OK (Vulkan 1.1+ con swapchain)" : "SIN dispositivo util");
    std::fflush(stdout);
    dlclose(lib);
    return usable;
}
#else
extern "C" int ttt_vulkan_probe(void) { return 0; }
#endif
