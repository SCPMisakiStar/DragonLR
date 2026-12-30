#include "vulkan_presenter.h"

#if defined(__ANDROID__)
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
struct State {
    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    VkSemaphore complete = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    VkBuffer staging = VK_NULL_HANDLE;
    VkDeviceMemory staging_memory = VK_NULL_HANDLE;
    uint8_t* mapped = nullptr;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{};
    uint32_t family = UINT32_MAX;
    size_t bytes = 0;
    std::vector<VkImage> images;
    std::vector<VkImageLayout> layouts;
};

template<class T> bool load_instance(PFN_vkGetInstanceProcAddr gipa, VkInstance i, T& out, const char* name) {
    out = reinterpret_cast<T>(gipa(i, name));
    if (!out) std::fprintf(stderr, "vulkan: falta %s\n", name);
    return out != nullptr;
}
template<class T> bool load_device(PFN_vkGetDeviceProcAddr gdpa, VkDevice d, T& out, const char* name) {
    out = reinterpret_cast<T>(gdpa(d, name));
    if (!out) std::fprintf(stderr, "vulkan: falta %s\n", name);
    return out != nullptr;
}

bool memory_type(State& s, uint32_t bits, VkMemoryPropertyFlags flags, uint32_t* out,
                 PFN_vkGetPhysicalDeviceMemoryProperties get_mem) {
    VkPhysicalDeviceMemoryProperties p{};
    get_mem(s.physical, &p);
    for (uint32_t i = 0; i < p.memoryTypeCount; ++i) {
        if ((bits & (1u << i)) && (p.memoryTypes[i].propertyFlags & flags) == flags) {
            *out = i; return true;
        }
    }
    return false;
}

void cleanup(State* s) {
    if (!s) return;
    if (s->device) {
        // Device functions are retrieved through the loader's exported proc-address entrypoint.
        auto get_proc = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
        auto device_proc = get_proc ? reinterpret_cast<PFN_vkGetDeviceProcAddr>(get_proc(s->instance, "vkGetDeviceProcAddr")) : nullptr;
        if (device_proc) {
            auto wait_idle = reinterpret_cast<PFN_vkDeviceWaitIdle>(device_proc(s->device, "vkDeviceWaitIdle"));
            if (wait_idle) wait_idle(s->device);
            auto destroy_buffer = reinterpret_cast<PFN_vkDestroyBuffer>(device_proc(s->device, "vkDestroyBuffer"));
            auto free_memory = reinterpret_cast<PFN_vkFreeMemory>(device_proc(s->device, "vkFreeMemory"));
            auto destroy_fence = reinterpret_cast<PFN_vkDestroyFence>(device_proc(s->device, "vkDestroyFence"));
            auto destroy_sem = reinterpret_cast<PFN_vkDestroySemaphore>(device_proc(s->device, "vkDestroySemaphore"));
            auto destroy_pool = reinterpret_cast<PFN_vkDestroyCommandPool>(device_proc(s->device, "vkDestroyCommandPool"));
            auto destroy_swap = reinterpret_cast<PFN_vkDestroySwapchainKHR>(device_proc(s->device, "vkDestroySwapchainKHR"));
            auto destroy_device = reinterpret_cast<PFN_vkDestroyDevice>(device_proc(s->device, "vkDestroyDevice"));
            auto unmap = reinterpret_cast<PFN_vkUnmapMemory>(device_proc(s->device, "vkUnmapMemory"));
            if (s->mapped && unmap && s->staging_memory) unmap(s->device, s->staging_memory);
            if (s->staging && destroy_buffer) destroy_buffer(s->device, s->staging, nullptr);
            if (s->staging_memory && free_memory) free_memory(s->device, s->staging_memory, nullptr);
            if (s->fence && destroy_fence) destroy_fence(s->device, s->fence, nullptr);
            if (s->acquired && destroy_sem) destroy_sem(s->device, s->acquired, nullptr);
            if (s->complete && destroy_sem) destroy_sem(s->device, s->complete, nullptr);
            if (s->pool && destroy_pool) destroy_pool(s->device, s->pool, nullptr);
            if (s->swapchain && destroy_swap) destroy_swap(s->device, s->swapchain, nullptr);
            if (destroy_device) destroy_device(s->device, nullptr);
        }
    }
    if (s->instance) {
        auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
        auto destroy_surface = gipa ? reinterpret_cast<PFN_vkDestroySurfaceKHR>(gipa(s->instance, "vkDestroySurfaceKHR")) : nullptr;
        auto destroy_instance = gipa ? reinterpret_cast<PFN_vkDestroyInstance>(gipa(s->instance, "vkDestroyInstance")) : nullptr;
        if (s->surface && destroy_surface) destroy_surface(s->instance, s->surface, nullptr);
        if (destroy_instance) destroy_instance(s->instance, nullptr);
    }
    delete s;
}
} // namespace

bool ttt_vulkan_presenter_init(TttVulkanPresenter* presenter, SDL_Window* window) {
    if (!presenter || !window) return false;
    ttt_vulkan_presenter_destroy(presenter);
    if (!SDL_Vulkan_LoadLibrary(nullptr)) {
        std::fprintf(stderr, "vulkan: SDL no pudo cargar Vulkan: %s\n", SDL_GetError());
        return false;
    }
    auto gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
    if (!gipa) { std::fprintf(stderr, "vulkan: vkGetInstanceProcAddr no disponible\n"); SDL_Vulkan_UnloadLibrary(); return false; }

    State* s = new State();
    uint32_t ext_count = 0;
    const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&ext_count);
    if (!extensions || !ext_count) { std::fprintf(stderr, "vulkan: SDL no devolvio extensiones de superficie\n"); cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "TTTRecomp"; app.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app.pEngineName = "TTTRecomp"; app.engineVersion = VK_MAKE_VERSION(1, 0, 0); app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app; ici.enabledExtensionCount = ext_count;
    ici.ppEnabledExtensionNames = extensions;
    auto create_instance = reinterpret_cast<PFN_vkCreateInstance>(gipa(nullptr, "vkCreateInstance"));
    if (!create_instance || create_instance(&ici, nullptr, &s->instance) != VK_SUCCESS) {
        std::fprintf(stderr, "vulkan: no se pudo crear VkInstance\n"); cleanup(s); SDL_Vulkan_UnloadLibrary(); return false;
    }
    if (!SDL_Vulkan_CreateSurface(window, s->instance, nullptr, &s->surface)) {
        std::fprintf(stderr, "vulkan: no se pudo crear VkSurfaceKHR: %s\n", SDL_GetError()); cleanup(s); SDL_Vulkan_UnloadLibrary(); return false;
    }

    PFN_vkDestroyInstance destroy_instance = nullptr;
    PFN_vkEnumeratePhysicalDevices enumerate = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties get_queues = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR surface_support = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR surface_caps = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR surface_formats = nullptr;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR present_modes = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties get_memory = nullptr;
    PFN_vkGetPhysicalDeviceProperties get_properties = nullptr;
    if (!load_instance(gipa,s->instance,destroy_instance,"vkDestroyInstance") ||
        !load_instance(gipa,s->instance,enumerate,"vkEnumeratePhysicalDevices") ||
        !load_instance(gipa,s->instance,get_queues,"vkGetPhysicalDeviceQueueFamilyProperties") ||
        !load_instance(gipa,s->instance,surface_support,"vkGetPhysicalDeviceSurfaceSupportKHR") ||
        !load_instance(gipa,s->instance,surface_caps,"vkGetPhysicalDeviceSurfaceCapabilitiesKHR") ||
        !load_instance(gipa,s->instance,surface_formats,"vkGetPhysicalDeviceSurfaceFormatsKHR") ||
        !load_instance(gipa,s->instance,present_modes,"vkGetPhysicalDeviceSurfacePresentModesKHR") ||
        !load_instance(gipa,s->instance,get_memory,"vkGetPhysicalDeviceMemoryProperties") ||
        !load_instance(gipa,s->instance,get_properties,"vkGetPhysicalDeviceProperties")) {
        cleanup(s); SDL_Vulkan_UnloadLibrary(); return false;
    }
    uint32_t count = 0;
    if (enumerate(s->instance, &count, nullptr) != VK_SUCCESS || !count) { cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    std::vector<VkPhysicalDevice> devices(count); enumerate(s->instance, &count, devices.data());
    for (VkPhysicalDevice candidate : devices) {
        uint32_t qn = 0; get_queues(candidate, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> q(qn); get_queues(candidate, &qn, q.data());
        for (uint32_t i = 0; i < qn; ++i) {
            VkBool32 can_present = VK_FALSE;
            if ((q[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
                surface_support(candidate, i, s->surface, &can_present) == VK_SUCCESS && can_present) {
                s->physical = candidate; s->family = i; break;
            }
        }
        if (s->physical) break;
    }
    if (!s->physical) { std::fprintf(stderr, "vulkan: ninguna cola soporta graficos y presentacion Android\n"); cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    VkSurfaceCapabilitiesKHR caps{};
    if (surface_caps(s->physical, s->surface, &caps) != VK_SUCCESS ||
        !(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        std::fprintf(stderr, "vulkan: la superficie no permite transferir al swapchain\n"); cleanup(s); SDL_Vulkan_UnloadLibrary(); return false;
    }
    uint32_t fn = 0; surface_formats(s->physical, s->surface, &fn, nullptr);
    if (!fn) { cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    std::vector<VkSurfaceFormatKHR> formats(fn); surface_formats(s->physical, s->surface, &fn, formats.data());
    VkSurfaceFormatKHR chosen{};
    bool format_supported = false;
    // The staging path below writes exactly four 8-bit channels. Never accept
    // an arbitrary first surface format: doing so can corrupt the image or
    // make vkCmdCopyBufferToImage invalid on devices with other formats.
    for (const auto& f : formats) {
        if (f.format == VK_FORMAT_R8G8B8A8_UNORM ||
            f.format == VK_FORMAT_B8G8R8A8_UNORM) {
            chosen = f;
            format_supported = true;
            break;
        }
    }
    if (!format_supported) {
        std::fprintf(stderr, "vulkan: formato de swapchain incompatible; se requiere RGBA8/BGRA8 de 8 bits\n");
        cleanup(s); SDL_Vulkan_UnloadLibrary(); return false;
    }
    s->format = chosen.format;
    int ww = 0, wh = 0; SDL_GetWindowSizeInPixels(window, &ww, &wh);
    if (caps.currentExtent.width != UINT32_MAX) s->extent = caps.currentExtent;
    else {
        s->extent.width = std::clamp((uint32_t)std::max(ww,1), caps.minImageExtent.width, caps.maxImageExtent.width);
        s->extent.height = std::clamp((uint32_t)std::max(wh,1), caps.minImageExtent.height, caps.maxImageExtent.height);
    }
    if (!s->extent.width || !s->extent.height) { cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    uint32_t mode_count = 0; present_modes(s->physical, s->surface, &mode_count, nullptr);
    std::vector<VkPresentModeKHR> modes(mode_count); if (mode_count) present_modes(s->physical,s->surface,&mode_count,modes.data());
    uint32_t image_count = std::max(caps.minImageCount + 1, 2u);
    if (caps.maxImageCount && image_count > caps.maxImageCount) image_count = caps.maxImageCount;
    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if (!(caps.supportedCompositeAlpha & alpha)) {
        const VkCompositeAlphaFlagBitsKHR options[] = {VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR};
        for (auto a : options) if (caps.supportedCompositeAlpha & a) { alpha = a; break; }
    }
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    const float priority = 1.0f; qci.queueFamilyIndex = s->family; qci.queueCount = 1; qci.pQueuePriorities = &priority;
    const char* dev_ext[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci; dci.enabledExtensionCount = 1; dci.ppEnabledExtensionNames = dev_ext;
    auto create_device = reinterpret_cast<PFN_vkCreateDevice>(gipa(s->instance,"vkCreateDevice"));
    auto gdpa = reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(s->instance,"vkGetDeviceProcAddr"));
    if (!create_device || !gdpa || create_device(s->physical,&dci,nullptr,&s->device) != VK_SUCCESS) {
        std::fprintf(stderr,"vulkan: no se pudo crear VkDevice\n"); cleanup(s); SDL_Vulkan_UnloadLibrary(); return false;
    }
    PFN_vkGetDeviceQueue get_queue=nullptr; PFN_vkCreateSwapchainKHR create_swap=nullptr;
    PFN_vkGetSwapchainImagesKHR get_images=nullptr; PFN_vkCreateCommandPool create_pool=nullptr;
    PFN_vkAllocateCommandBuffers alloc_cmd=nullptr; PFN_vkCreateSemaphore create_sem=nullptr;
    PFN_vkCreateFence create_fence=nullptr; PFN_vkCreateBuffer create_buffer=nullptr;
    PFN_vkGetBufferMemoryRequirements get_req=nullptr; PFN_vkAllocateMemory alloc_mem=nullptr;
    PFN_vkBindBufferMemory bind_mem=nullptr; PFN_vkMapMemory map_mem=nullptr;
    if (!load_device(gdpa,s->device,get_queue,"vkGetDeviceQueue") ||
        !load_device(gdpa,s->device,create_swap,"vkCreateSwapchainKHR") ||
        !load_device(gdpa,s->device,get_images,"vkGetSwapchainImagesKHR") ||
        !load_device(gdpa,s->device,create_pool,"vkCreateCommandPool") ||
        !load_device(gdpa,s->device,alloc_cmd,"vkAllocateCommandBuffers") ||
        !load_device(gdpa,s->device,create_sem,"vkCreateSemaphore") ||
        !load_device(gdpa,s->device,create_fence,"vkCreateFence") ||
        !load_device(gdpa,s->device,create_buffer,"vkCreateBuffer") ||
        !load_device(gdpa,s->device,get_req,"vkGetBufferMemoryRequirements") ||
        !load_device(gdpa,s->device,alloc_mem,"vkAllocateMemory") ||
        !load_device(gdpa,s->device,bind_mem,"vkBindBufferMemory") ||
        !load_device(gdpa,s->device,map_mem,"vkMapMemory")) {
        cleanup(s); SDL_Vulkan_UnloadLibrary(); return false;
    }
    get_queue(s->device,s->family,0,&s->queue);
    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface=s->surface; sci.minImageCount=image_count; sci.imageFormat=chosen.format; sci.imageColorSpace=chosen.colorSpace;
    sci.imageExtent=s->extent; sci.imageArrayLayers=1; sci.imageUsage=VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    sci.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE; sci.preTransform=caps.currentTransform; sci.compositeAlpha=alpha;
    sci.presentMode=VK_PRESENT_MODE_FIFO_KHR; sci.clipped=VK_TRUE;
    if (create_swap(s->device,&sci,nullptr,&s->swapchain)!=VK_SUCCESS) { std::fprintf(stderr,"vulkan: fallo al crear swapchain\n"); cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    uint32_t ni=0;
    if (get_images(s->device,s->swapchain,&ni,nullptr)!=VK_SUCCESS || ni==0) {
        std::fprintf(stderr,"vulkan: no se pudieron consultar las imagenes del swapchain\\n");
        cleanup(s); SDL_Vulkan_UnloadLibrary(); return false;
    }
    s->images.resize(ni);
    if (get_images(s->device,s->swapchain,&ni,s->images.data())!=VK_SUCCESS || ni==0) {
        std::fprintf(stderr,"vulkan: no se pudieron obtener las imagenes del swapchain\\n");
        cleanup(s); SDL_Vulkan_UnloadLibrary(); return false;
    }
    s->images.resize(ni);
    s->layouts.assign(ni,VK_IMAGE_LAYOUT_UNDEFINED);
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}; pci.queueFamilyIndex=s->family; pci.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (create_pool(s->device,&pci,nullptr,&s->pool)!=VK_SUCCESS) { cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO}; cai.commandPool=s->pool; cai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; cai.commandBufferCount=1;
    if (alloc_cmd(s->device,&cai,&s->command)!=VK_SUCCESS) { cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    if (create_sem(s->device,&sem,nullptr,&s->acquired)!=VK_SUCCESS || create_sem(s->device,&sem,nullptr,&s->complete)!=VK_SUCCESS) { cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; fci.flags=VK_FENCE_CREATE_SIGNALED_BIT;
    if (create_fence(s->device,&fci,nullptr,&s->fence)!=VK_SUCCESS) { cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    s->bytes=(size_t)s->extent.width*s->extent.height*4;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO}; bci.size=s->bytes; bci.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT; bci.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
    if (create_buffer(s->device,&bci,nullptr,&s->staging)!=VK_SUCCESS) { cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    VkMemoryRequirements req{}; get_req(s->device,s->staging,&req);
    uint32_t mt=UINT32_MAX;
    if (!memory_type(*s,req.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,&mt,get_memory)) { std::fprintf(stderr,"vulkan: sin memoria staging host-visible/coherent\n"); cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; mai.allocationSize=req.size; mai.memoryTypeIndex=mt;
    if (alloc_mem(s->device,&mai,nullptr,&s->staging_memory)!=VK_SUCCESS || bind_mem(s->device,s->staging,s->staging_memory,0)!=VK_SUCCESS ||
        map_mem(s->device,s->staging_memory,0,s->bytes,0,(void**)&s->mapped)!=VK_SUCCESS) { cleanup(s); SDL_Vulkan_UnloadLibrary(); return false; }
    presenter->impl=s; presenter->initialized=true; presenter->suspended=false;
    std::fprintf(stderr,"vulkan: H1 presenter inicializado: %ux%u formato=%d swapchain=%u\n",s->extent.width,s->extent.height,(int)s->format,(unsigned)s->images.size());
    return true;
}

bool ttt_vulkan_presenter_draw(TttVulkanPresenter* presenter,const uint8_t* rgba,int sw,int sh) {
    if (!presenter || !presenter->initialized || !presenter->impl || presenter->suspended || !rgba || sw<=0 || sh<=0) return false;
    State* s=static_cast<State*>(presenter->impl);
    auto gipa=reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
    auto gdpa=reinterpret_cast<PFN_vkGetDeviceProcAddr>(gipa(s->instance,"vkGetDeviceProcAddr"));
    auto fn=[&](const char* n){ return gdpa(s->device,n); };
    auto wait= reinterpret_cast<PFN_vkWaitForFences>(fn("vkWaitForFences"));
    auto reset= reinterpret_cast<PFN_vkResetFences>(fn("vkResetFences"));
    auto acquire=reinterpret_cast<PFN_vkAcquireNextImageKHR>(fn("vkAcquireNextImageKHR"));
    auto begin=reinterpret_cast<PFN_vkBeginCommandBuffer>(fn("vkBeginCommandBuffer"));
    auto end=reinterpret_cast<PFN_vkEndCommandBuffer>(fn("vkEndCommandBuffer"));
    auto barrier=reinterpret_cast<PFN_vkCmdPipelineBarrier>(fn("vkCmdPipelineBarrier"));
    auto copy=reinterpret_cast<PFN_vkCmdCopyBufferToImage>(fn("vkCmdCopyBufferToImage"));
    auto submit=reinterpret_cast<PFN_vkQueueSubmit>(fn("vkQueueSubmit"));
    auto present=reinterpret_cast<PFN_vkQueuePresentKHR>(fn("vkQueuePresentKHR"));
    auto queue_wait=reinterpret_cast<PFN_vkQueueWaitIdle>(fn("vkQueueWaitIdle"));
    if(!wait||!reset||!acquire||!begin||!end||!barrier||!copy||!submit||!present||!queue_wait) return false;
    if(wait(s->device,1,&s->fence,VK_TRUE,UINT64_MAX)!=VK_SUCCESS) { presenter->suspended=true; return false; }
    const uint32_t w=s->extent.width,h=s->extent.height;
    const bool bgra=s->format==VK_FORMAT_B8G8R8A8_UNORM || s->format==VK_FORMAT_B8G8R8A8_SRGB;
    std::memset(s->mapped,0,s->bytes);
    uint32_t dw=w,dh=h,ox=0,oy=0;
    if(presenter->scale_mode==0) {
        const double src_aspect=(double)sw/(double)sh, dst_aspect=(double)w/(double)h;
        if(dst_aspect>src_aspect) { dw=(uint32_t)((double)h*src_aspect); ox=(w-dw)/2; }
        else { dh=(uint32_t)((double)w/src_aspect); oy=(h-dh)/2; }
    }
    if(!dw||!dh) return false;
    for(uint32_t y=0;y<dh;++y) {
        const int sy=std::min(sh-1,(int)((uint64_t)y*(uint32_t)sh/dh));
        for(uint32_t x=0;x<dw;++x) {
            const int sx=std::min(sw-1,(int)((uint64_t)x*(uint32_t)sw/dw));
            const uint8_t* p=rgba+((size_t)sy*sw+sx)*4; uint8_t* d=s->mapped+((size_t)(y+oy)*w+(x+ox))*4;
            d[0]=p[bgra?2:0]; d[1]=p[1]; d[2]=p[bgra?0:2]; d[3]=255;
        }
    }
    uint32_t index=0; VkResult ar=acquire(s->device,s->swapchain,UINT64_MAX,s->acquired,VK_NULL_HANDLE,&index);
    if(ar==VK_ERROR_OUT_OF_DATE_KHR) { presenter->suspended=true; return false; }
    if(ar!=VK_SUCCESS && ar!=VK_SUBOPTIMAL_KHR) { presenter->suspended=true; return false; }
    const bool acquired_suboptimal=(ar==VK_SUBOPTIMAL_KHR);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}; bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if(begin(s->command,&bi)!=VK_SUCCESS) { presenter->suspended=true; return false; }
    VkImageMemoryBarrier to_copy{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    to_copy.srcAccessMask=0; to_copy.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    to_copy.oldLayout=s->layouts[index]; to_copy.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_copy.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED; to_copy.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    to_copy.image=s->images[index]; to_copy.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    barrier(s->command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&to_copy);
    VkBufferImageCopy region{}; region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; region.imageExtent={w,h,1};
    copy(s->command,s->staging,s->images[index],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    VkImageMemoryBarrier to_present{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    to_present.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; to_present.dstAccessMask=0;
    to_present.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; to_present.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    to_present.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED; to_present.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    to_present.image=s->images[index]; to_present.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    barrier(s->command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,nullptr,0,nullptr,1,&to_present);
    if(end(s->command)!=VK_SUCCESS) { presenter->suspended=true; return false; }
    if(reset(s->device,1,&s->fence)!=VK_SUCCESS) { presenter->suspended=true; return false; }
    const VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.waitSemaphoreCount=1; si.pWaitSemaphores=&s->acquired; si.pWaitDstStageMask=&stage;
    si.commandBufferCount=1; si.pCommandBuffers=&s->command; si.signalSemaphoreCount=1; si.pSignalSemaphores=&s->complete;
    if(submit(s->queue,1,&si,s->fence)!=VK_SUCCESS) { presenter->suspended=true; return false; }
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR}; pi.waitSemaphoreCount=1; pi.pWaitSemaphores=&s->complete;
    pi.swapchainCount=1; pi.pSwapchains=&s->swapchain; pi.pImageIndices=&index;
    VkResult pr=present(s->queue,&pi);
    s->layouts[index]=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    if(pr==VK_ERROR_OUT_OF_DATE_KHR || pr==VK_SUBOPTIMAL_KHR) { presenter->suspended=true; return false; }
    if(pr!=VK_SUCCESS) { presenter->suspended=true; return false; }
    if(queue_wait(s->queue)!=VK_SUCCESS) { presenter->suspended=true; return false; }
    if(acquired_suboptimal) { presenter->suspended=true; return false; }
    return true;
}

void ttt_vulkan_presenter_destroy(TttVulkanPresenter* presenter) {
    if(!presenter) return;
    if(presenter->impl) {
        cleanup(static_cast<State*>(presenter->impl));
        SDL_Vulkan_UnloadLibrary();
    }
    presenter->impl=nullptr; presenter->initialized=false; presenter->suspended=false;
}
#else
bool ttt_vulkan_presenter_init(TttVulkanPresenter*, SDL_Window*) { return false; }
bool ttt_vulkan_presenter_draw(TttVulkanPresenter*,const uint8_t*,int,int) { return false; }
void ttt_vulkan_presenter_destroy(TttVulkanPresenter*) {}
#endif
