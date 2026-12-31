#include "vk_present.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// Shaders: GLSL 450 under android/shaders/, compiled to SPIR-V by the NDK's glslc at build time (-mfmt=c writes "{0x...}").
static const uint32_t kBlitVert[] =
#include "blit.vert.inc"
;
static const uint32_t kBlitFrag[] =
#include "blit.frag.inc"
;
static const uint32_t kTouchVert[] =
#include "touch.vert.inc"
;
static const uint32_t kTouchFrag[] =
#include "touch.frag.inc"
;

namespace {

#define VK_GLOBAL_FUNCS(X) X(CreateInstance) X(EnumerateInstanceExtensionProperties)
#define VK_INSTANCE_FUNCS(X) \
    X(DestroyInstance) X(EnumeratePhysicalDevices) X(GetPhysicalDeviceProperties) X(GetPhysicalDeviceQueueFamilyProperties) \
    X(GetPhysicalDeviceMemoryProperties) X(GetPhysicalDeviceSurfaceSupportKHR) X(GetPhysicalDeviceSurfaceCapabilitiesKHR) \
    X(GetPhysicalDeviceSurfaceFormatsKHR) X(GetPhysicalDeviceSurfacePresentModesKHR) X(CreateDevice) X(GetDeviceProcAddr) \
    X(EnumerateDeviceExtensionProperties)
#define VK_DEVICE_FUNCS(X) \
    X(DestroyDevice) X(GetDeviceQueue) X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) \
    X(AcquireNextImageKHR) X(QueuePresentKHR) X(QueueSubmit) X(DeviceWaitIdle) X(CreateImageView) X(DestroyImageView) \
    X(CreateRenderPass) X(DestroyRenderPass) X(CreateFramebuffer) X(DestroyFramebuffer) X(CreateCommandPool) \
    X(DestroyCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) X(ResetCommandBuffer) \
    X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdSetViewport) \
    X(CmdSetScissor) X(CmdDraw) X(CmdPushConstants) X(CmdPipelineBarrier) X(CmdCopyBufferToImage) X(CreateBuffer) \
    X(DestroyBuffer) X(GetBufferMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindBufferMemory) X(MapMemory) \
    X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(BindImageMemory) X(CreateSampler) X(DestroySampler) \
    X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreateDescriptorPool) X(DestroyDescriptorPool) \
    X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreateGraphicsPipelines) X(DestroyPipeline) X(CreateSemaphore) \
    X(DestroySemaphore) X(CreateFence) X(DestroyFence) X(WaitForFences) X(ResetFences)

struct Fn {
#define VK_DECL(n) PFN_vk##n n = nullptr;
    VK_GLOBAL_FUNCS(VK_DECL) VK_INSTANCE_FUNCS(VK_DECL) VK_DEVICE_FUNCS(VK_DECL)
#undef VK_DECL
    PFN_vkGetInstanceProcAddr gipa = nullptr;
    PFN_vkDestroySurfaceKHR DestroySurfaceKHR = nullptr;
};

constexpr int kFrames = 2;   // frames in flight

struct Tex {
    VkImage img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    int w = 0, h = 0;
    bool shader_layout = false;   // image is in SHADER_READ_ONLY_OPTIMAL (false: UNDEFINED)
    VkBuffer stg[kFrames] = {};
    VkDeviceMemory stg_mem[kFrames] = {};
    void* stg_map[kFrames] = {};
    VkDeviceSize stg_size[kFrames] = {};
    VkDescriptorSet set[2] = {};  // 0 nearest, 1 linear
};

struct PushConst {   // identical block in touch.vert / touch.frag
    float rect[4];
    float color[4];
    float view[2];
    float lit;
    float param;
    int32_t kind;
};

}  // namespace

struct TttVk {
    Fn f;
    SDL_Window* window = nullptr;
    VkInstance inst = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties mem{};
    VkDevice dev = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t qfam = 0;
    bool dev_ok = false;        // device-level functions loaded

    VkSwapchainKHR sc = VK_NULL_HANDLE;
    VkFormat fmt = VK_FORMAT_UNDEFINED;
    VkExtent2D ext{};
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    std::vector<VkFramebuffer> fbs;
    std::vector<VkSemaphore> render_done;   // one per swapchain image
    VkRenderPass rp = VK_NULL_HANDLE;
    VkFormat rp_fmt = VK_FORMAT_UNDEFINED;

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd[kFrames] = {};
    VkFence fence[kFrames] = {};
    VkSemaphore acquire[kFrames] = {};
    uint64_t frame = 0;

    VkSampler samp[2] = {};
    VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
    VkDescriptorPool dpool = VK_NULL_HANDLE;
    VkPipelineLayout blit_layout = VK_NULL_HANDLE, touch_layout = VK_NULL_HANDLE;
    VkShaderModule m_bv = VK_NULL_HANDLE, m_bf = VK_NULL_HANDLE, m_tv = VK_NULL_HANDLE, m_tf = VK_NULL_HANDLE;
    VkPipeline p_blit = VK_NULL_HANDLE, p_blit_blend = VK_NULL_HANDLE, p_touch = VK_NULL_HANDLE;
    Tex frame_tex, panel_tex;

    bool lost = false;          // the surface is gone (Android background): rebuilt on the next present
    bool rebuild = false;       // swapchain out of date or window size changed (SUBOPTIMAL is only counted: Android reports it on every
                                // present while preTransform differs from the display rotation, and rebuilding then would loop)
    int last_view_w = 0, last_view_h = 0;

    // counters for the log
    uint64_t n_present = 0, n_rebuild = 0, n_lost = 0, n_skipped = 0, n_slow = 0, n_subopt = 0;
    uint64_t slow_ns = 0;
};

namespace {

#define VKC(call, what) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { std::printf("vulkan: %s fallo (%d)\n", what, (int)r_); return false; } } while (0)

bool load_global(TttVk* v) {
    v->f.gipa = reinterpret_cast<PFN_vkGetInstanceProcAddr>(SDL_Vulkan_GetVkGetInstanceProcAddr());
    if (!v->f.gipa) { std::printf("vulkan: SDL no entrega vkGetInstanceProcAddr (%s)\n", SDL_GetError()); return false; }
#define VK_LOAD(n) v->f.n = reinterpret_cast<PFN_vk##n>(v->f.gipa(VK_NULL_HANDLE, "vk" #n)); if (!v->f.n) { std::printf("vulkan: falta vk" #n "\n"); return false; }
    VK_GLOBAL_FUNCS(VK_LOAD)
#undef VK_LOAD
    return true;
}
bool load_instance(TttVk* v) {
#define VK_LOAD(n) v->f.n = reinterpret_cast<PFN_vk##n>(v->f.gipa(v->inst, "vk" #n)); if (!v->f.n) { std::printf("vulkan: falta vk" #n "\n"); return false; }
    VK_INSTANCE_FUNCS(VK_LOAD)
#undef VK_LOAD
    v->f.DestroySurfaceKHR = reinterpret_cast<PFN_vkDestroySurfaceKHR>(v->f.gipa(v->inst, "vkDestroySurfaceKHR"));
    return true;
}
bool load_device(TttVk* v) {
#define VK_LOAD(n) v->f.n = reinterpret_cast<PFN_vk##n>(v->f.GetDeviceProcAddr(v->dev, "vk" #n)); if (!v->f.n) { std::printf("vulkan: falta vk" #n "\n"); return false; }
    VK_DEVICE_FUNCS(VK_LOAD)
#undef VK_LOAD
    return true;
}

bool has_ext(const std::vector<VkExtensionProperties>& e, const char* name) {
    for (const auto& x : e) if (!std::strcmp(x.extensionName, name)) return true;
    return false;
}

int find_mem(const TttVk* v, uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < v->mem.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (v->mem.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}

VkShaderModule make_module(TttVk* v, const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = bytes;
    ci.pCode = code;
    VkShaderModule m = VK_NULL_HANDLE;
    if (v->f.CreateShaderModule(v->dev, &ci, nullptr, &m) != VK_SUCCESS) return VK_NULL_HANDLE;
    return m;
}

void destroy_tex_image(TttVk* v, Tex& t) {
    if (t.view) v->f.DestroyImageView(v->dev, t.view, nullptr);
    if (t.img) v->f.DestroyImage(v->dev, t.img, nullptr);
    if (t.mem) v->f.FreeMemory(v->dev, t.mem, nullptr);
    t.view = VK_NULL_HANDLE; t.img = VK_NULL_HANDLE; t.mem = VK_NULL_HANDLE;
    t.w = t.h = 0; t.shader_layout = false;
}
void destroy_tex(TttVk* v, Tex& t) {
    destroy_tex_image(v, t);
    for (int i = 0; i < kFrames; i++) {
        if (t.stg[i]) v->f.DestroyBuffer(v->dev, t.stg[i], nullptr);
        if (t.stg_mem[i]) v->f.FreeMemory(v->dev, t.stg_mem[i], nullptr);   // freeing also unmaps
        t.stg[i] = VK_NULL_HANDLE; t.stg_mem[i] = VK_NULL_HANDLE; t.stg_map[i] = nullptr; t.stg_size[i] = 0;
    }
}

void update_tex_sets(TttVk* v, Tex& t) {
    for (int s = 0; s < 2; s++) {
        VkDescriptorImageInfo ii{v->samp[s], t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = t.set[s];
        w.dstBinding = 0;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &ii;
        v->f.UpdateDescriptorSets(v->dev, 1, &w, 0, nullptr);
    }
}

// (Re)creates the device-local image when the size changes. The GPU is idle first: the old image may still be sampled.
bool ensure_tex(TttVk* v, Tex& t, int w, int h) {
    if (t.img && t.w == w && t.h == h) return true;
    if (t.img) { v->f.DeviceWaitIdle(v->dev); destroy_tex_image(v, t); }
    VkImageCreateInfo ic{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ic.imageType = VK_IMAGE_TYPE_2D;
    ic.format = VK_FORMAT_R8G8B8A8_UNORM;
    ic.extent = {(uint32_t)w, (uint32_t)h, 1};
    ic.mipLevels = 1; ic.arrayLayers = 1;
    ic.samples = VK_SAMPLE_COUNT_1_BIT;
    ic.tiling = VK_IMAGE_TILING_OPTIMAL;
    ic.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ic.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ic.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VKC(v->f.CreateImage(v->dev, &ic, nullptr, &t.img), "CreateImage");
    VkMemoryRequirements mr{};
    v->f.GetImageMemoryRequirements(v->dev, t.img, &mr);
    int mt = find_mem(v, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mt < 0) mt = find_mem(v, mr.memoryTypeBits, 0);
    if (mt < 0) { std::printf("vulkan: sin tipo de memoria para la imagen\n"); return false; }
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = mr.size; ai.memoryTypeIndex = (uint32_t)mt;
    VKC(v->f.AllocateMemory(v->dev, &ai, nullptr, &t.mem), "AllocateMemory(imagen)");
    VKC(v->f.BindImageMemory(v->dev, t.img, t.mem, 0), "BindImageMemory");
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = t.img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = ic.format;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VKC(v->f.CreateImageView(v->dev, &vi, nullptr, &t.view), "CreateImageView(textura)");
    t.w = w; t.h = h; t.shader_layout = false;
    update_tex_sets(v, t);
    return true;
}

bool ensure_staging(TttVk* v, Tex& t, int f, VkDeviceSize size) {
    if (t.stg[f] && t.stg_size[f] >= size) return true;
    if (t.stg[f]) {   // the previous copy from this slot finished (the frame fence was waited on)
        v->f.DestroyBuffer(v->dev, t.stg[f], nullptr);
        v->f.FreeMemory(v->dev, t.stg_mem[f], nullptr);
        t.stg[f] = VK_NULL_HANDLE; t.stg_mem[f] = VK_NULL_HANDLE; t.stg_map[f] = nullptr;
    }
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size; bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VKC(v->f.CreateBuffer(v->dev, &bi, nullptr, &t.stg[f]), "CreateBuffer(staging)");
    VkMemoryRequirements mr{};
    v->f.GetBufferMemoryRequirements(v->dev, t.stg[f], &mr);
    int mt = find_mem(v, mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (mt < 0) { std::printf("vulkan: sin memoria visible y coherente para el staging\n"); return false; }
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = mr.size; ai.memoryTypeIndex = (uint32_t)mt;
    VKC(v->f.AllocateMemory(v->dev, &ai, nullptr, &t.stg_mem[f]), "AllocateMemory(staging)");
    VKC(v->f.BindBufferMemory(v->dev, t.stg[f], t.stg_mem[f], 0), "BindBufferMemory");
    VKC(v->f.MapMemory(v->dev, t.stg_mem[f], 0, VK_WHOLE_SIZE, 0, &t.stg_map[f]), "MapMemory");
    t.stg_size[f] = size;
    return true;
}

void barrier_image(TttVk* v, VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to,
                   VkAccessFlags sa, VkAccessFlags da, VkPipelineStageFlags ss, VkPipelineStageFlags ds) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = sa; b.dstAccessMask = da; b.oldLayout = from; b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    v->f.CmdPipelineBarrier(cb, ss, ds, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// Records the upload of an RGBA8 image into `t` (outside the render pass).
bool upload(TttVk* v, VkCommandBuffer cb, Tex& t, int f, const uint8_t* rgba, int w, int h) {
    if (!ensure_tex(v, t, w, h)) return false;
    const VkDeviceSize size = (VkDeviceSize)w * (VkDeviceSize)h * 4;
    if (!ensure_staging(v, t, f, size)) return false;
    std::memcpy(t.stg_map[f], rgba, (size_t)size);
    barrier_image(v, cb, t.img, t.shader_layout ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
                  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, t.shader_layout ? VK_ACCESS_SHADER_READ_BIT : 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                  t.shader_layout ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy c{};
    c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    c.imageExtent = {(uint32_t)w, (uint32_t)h, 1};
    v->f.CmdCopyBufferToImage(cb, t.stg[f], t.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    barrier_image(v, cb, t.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                  VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    t.shader_layout = true;
    return true;
}

VkPipeline make_pipeline(TttVk* v, VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout, VkPrimitiveTopology topo, bool blend) {
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT; st[0].module = vs; st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; st[1].module = fs; st[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = topo;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE; rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable = blend ? VK_TRUE : VK_FALSE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA; cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA; cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    const VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2; ds.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pi.stageCount = 2; pi.pStages = st; pi.pVertexInputState = &vin; pi.pInputAssemblyState = &ia; pi.pViewportState = &vp;
    pi.pRasterizationState = &rs; pi.pMultisampleState = &ms; pi.pColorBlendState = &cb; pi.pDynamicState = &ds;
    pi.layout = layout; pi.renderPass = v->rp; pi.subpass = 0;
    VkPipeline p = VK_NULL_HANDLE;
    if (v->f.CreateGraphicsPipelines(v->dev, VK_NULL_HANDLE, 1, &pi, nullptr, &p) != VK_SUCCESS) return VK_NULL_HANDLE;
    return p;
}

void destroy_pass_and_pipes(TttVk* v) {
    if (v->p_blit) v->f.DestroyPipeline(v->dev, v->p_blit, nullptr);
    if (v->p_blit_blend) v->f.DestroyPipeline(v->dev, v->p_blit_blend, nullptr);
    if (v->p_touch) v->f.DestroyPipeline(v->dev, v->p_touch, nullptr);
    v->p_blit = v->p_blit_blend = v->p_touch = VK_NULL_HANDLE;
    if (v->rp) v->f.DestroyRenderPass(v->dev, v->rp, nullptr);
    v->rp = VK_NULL_HANDLE; v->rp_fmt = VK_FORMAT_UNDEFINED;
}

bool build_pass_and_pipes(TttVk* v) {
    if (v->rp && v->rp_fmt == v->fmt) return true;
    destroy_pass_and_pipes(v);
    VkAttachmentDescription at{};
    at.format = v->fmt; at.samples = VK_SAMPLE_COUNT_1_BIT;
    at.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    at.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; at.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    at.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; at.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS; sp.colorAttachmentCount = 1; sp.pColorAttachments = &ref;
    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL; dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT; dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.srcAccessMask = 0; dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo ri{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ri.attachmentCount = 1; ri.pAttachments = &at; ri.subpassCount = 1; ri.pSubpasses = &sp; ri.dependencyCount = 1; ri.pDependencies = &dep;
    VKC(v->f.CreateRenderPass(v->dev, &ri, nullptr, &v->rp), "CreateRenderPass");
    v->rp_fmt = v->fmt;
    v->p_blit = make_pipeline(v, v->m_bv, v->m_bf, v->blit_layout, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, false);
    v->p_blit_blend = make_pipeline(v, v->m_bv, v->m_bf, v->blit_layout, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, true);
    v->p_touch = make_pipeline(v, v->m_tv, v->m_tf, v->touch_layout, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, true);
    if (!v->p_blit || !v->p_blit_blend || !v->p_touch) { std::printf("vulkan: no se pudieron crear los pipelines\n"); return false; }
    return true;
}

void destroy_swapchain(TttVk* v) {
    for (VkFramebuffer fb : v->fbs) v->f.DestroyFramebuffer(v->dev, fb, nullptr);
    for (VkImageView iv : v->views) v->f.DestroyImageView(v->dev, iv, nullptr);
    for (VkSemaphore s : v->render_done) v->f.DestroySemaphore(v->dev, s, nullptr);
    v->fbs.clear(); v->views.clear(); v->render_done.clear(); v->images.clear();
    if (v->sc) v->f.DestroySwapchainKHR(v->dev, v->sc, nullptr);
    v->sc = VK_NULL_HANDLE;
}

bool build_swapchain(TttVk* v, int want_w, int want_h, bool verbose) {
    VkSurfaceCapabilitiesKHR caps{};
    VkResult cr = v->f.GetPhysicalDeviceSurfaceCapabilitiesKHR(v->phys, v->surface, &caps);
    if (cr != VK_SUCCESS) { std::printf("vulkan: capacidades de la superficie fallo (%d)\n", (int)cr); return false; }
    VkExtent2D ext = caps.currentExtent;
    if (ext.width == 0xFFFFFFFFu) {
        ext.width = std::min(std::max((uint32_t)std::max(want_w, 1), caps.minImageExtent.width), caps.maxImageExtent.width);
        ext.height = std::min(std::max((uint32_t)std::max(want_h, 1), caps.minImageExtent.height), caps.maxImageExtent.height);
    }
    if (ext.width == 0 || ext.height == 0) return false;   // minimized
    if (!(caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)) {
        std::printf("vulkan: la superficie no admite preTransform identidad (soportados 0x%X, actual 0x%X)\n", caps.supportedTransforms, caps.currentTransform);
        return false;
    }
    uint32_t nf = 0;
    v->f.GetPhysicalDeviceSurfaceFormatsKHR(v->phys, v->surface, &nf, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(nf);
    if (nf) v->f.GetPhysicalDeviceSurfaceFormatsKHR(v->phys, v->surface, &nf, formats.data());
    VkSurfaceFormatKHR chosen{};
    bool found = false;
    for (const auto& f : formats) {
        if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { chosen = f; found = true; break; }
    }
    if (!found) { std::printf("vulkan: sin formato UNORM de 8 bits en la superficie (%u formatos)\n", nf); return false; }
    VkCompositeAlphaFlagBitsKHR alpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
    uint32_t images = caps.minImageCount + 1;
    if (caps.maxImageCount && images > caps.maxImageCount) images = caps.maxImageCount;

    VkSwapchainKHR old = v->sc;
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = v->surface; ci.minImageCount = images; ci.imageFormat = chosen.format; ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = ext; ci.imageArrayLayers = 1; ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; ci.preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    ci.compositeAlpha = alpha; ci.presentMode = VK_PRESENT_MODE_FIFO_KHR; ci.clipped = VK_TRUE; ci.oldSwapchain = old;
    VkSwapchainKHR sc = VK_NULL_HANDLE;
    VkResult r = v->f.CreateSwapchainKHR(v->dev, &ci, nullptr, &sc);
    // the old swapchain is retired either way; drop its views/framebuffers before the handle
    for (VkFramebuffer fb : v->fbs) v->f.DestroyFramebuffer(v->dev, fb, nullptr);
    for (VkImageView iv : v->views) v->f.DestroyImageView(v->dev, iv, nullptr);
    for (VkSemaphore s : v->render_done) v->f.DestroySemaphore(v->dev, s, nullptr);
    v->fbs.clear(); v->views.clear(); v->render_done.clear(); v->images.clear();
    if (old) v->f.DestroySwapchainKHR(v->dev, old, nullptr);
    v->sc = VK_NULL_HANDLE;
    if (r != VK_SUCCESS) { std::printf("vulkan: CreateSwapchainKHR fallo (%d)\n", (int)r); return false; }
    v->sc = sc; v->fmt = chosen.format; v->ext = ext;

    uint32_t n = 0;
    v->f.GetSwapchainImagesKHR(v->dev, sc, &n, nullptr);
    v->images.resize(n);
    v->f.GetSwapchainImagesKHR(v->dev, sc, &n, v->images.data());
    if (!build_pass_and_pipes(v)) return false;
    for (uint32_t i = 0; i < n; i++) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = v->images[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = v->fmt;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VkImageView iv = VK_NULL_HANDLE;
        VKC(v->f.CreateImageView(v->dev, &vi, nullptr, &iv), "CreateImageView(swapchain)");
        v->views.push_back(iv);
        VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fi.renderPass = v->rp; fi.attachmentCount = 1; fi.pAttachments = &iv; fi.width = ext.width; fi.height = ext.height; fi.layers = 1;
        VkFramebuffer fb = VK_NULL_HANDLE;
        VKC(v->f.CreateFramebuffer(v->dev, &fi, nullptr, &fb), "CreateFramebuffer");
        v->fbs.push_back(fb);
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkSemaphore sem = VK_NULL_HANDLE;
        VKC(v->f.CreateSemaphore(v->dev, &si, nullptr, &sem), "CreateSemaphore");
        v->render_done.push_back(sem);
    }
    if (verbose)
        std::printf("vulkan: swapchain %ux%u, %u imagenes, formato %d, FIFO, preTransform identidad (actual 0x%X)\n", ext.width, ext.height, n, (int)v->fmt, caps.currentTransform);
    return true;
}

void drop_surface(TttVk* v) {
    v->f.DeviceWaitIdle(v->dev);
    destroy_swapchain(v);
    if (v->surface) SDL_Vulkan_DestroySurface(v->inst, v->surface, nullptr);
    v->surface = VK_NULL_HANDLE;
}

// After a lost surface (Android background): a new surface + swapchain, if the window is back.
bool revive(TttVk* v, int w, int h) {
    if (!v->surface) {
        if (!SDL_Vulkan_CreateSurface(v->window, v->inst, nullptr, &v->surface)) { v->surface = VK_NULL_HANDLE; return false; }
    }
    if (!build_swapchain(v, w, h, true)) { drop_surface(v); return false; }
    v->lost = false; v->rebuild = false;
    std::printf("vulkan: superficie recuperada\n");
    return true;
}

}  // namespace

TttVk* ttt_vk_create(SDL_Window* window) {
    TttVk* v = new TttVk();
    v->window = window;
    auto fail = [&](const char* why) -> TttVk* {
        std::printf("vulkan: presentacion desactivada: %s\n", why);
        ttt_vk_destroy(v);
        return nullptr;
    };
    if (!load_global(v)) return fail("sin funciones globales");

    uint32_t next = 0;
    const char* const* sdl_ext = SDL_Vulkan_GetInstanceExtensions(&next);
    if (!sdl_ext || !next) return fail("SDL no da extensiones de instancia");
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "TTT"; app.apiVersion = VK_API_VERSION_1_0;
    VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ic.pApplicationInfo = &app; ic.enabledExtensionCount = next; ic.ppEnabledExtensionNames = sdl_ext;
    VkResult r = v->f.CreateInstance(&ic, nullptr, &v->inst);
    if (r != VK_SUCCESS) { std::printf("vulkan: CreateInstance fallo (%d)\n", (int)r); return fail("sin instancia"); }
    if (!load_instance(v)) return fail("faltan funciones de instancia");
    if (!SDL_Vulkan_CreateSurface(window, v->inst, nullptr, &v->surface)) {
        std::printf("vulkan: SDL_Vulkan_CreateSurface: %s\n", SDL_GetError());
        v->surface = VK_NULL_HANDLE;
        return fail("sin superficie");
    }

    uint32_t nd = 0;
    v->f.EnumeratePhysicalDevices(v->inst, &nd, nullptr);
    std::vector<VkPhysicalDevice> devs(nd);
    if (nd) v->f.EnumeratePhysicalDevices(v->inst, &nd, devs.data());
    int best = -1;
    for (uint32_t i = 0; i < nd; i++) {
        uint32_t nq = 0;
        v->f.GetPhysicalDeviceQueueFamilyProperties(devs[i], &nq, nullptr);
        std::vector<VkQueueFamilyProperties> qp(nq);
        if (nq) v->f.GetPhysicalDeviceQueueFamilyProperties(devs[i], &nq, qp.data());
        uint32_t ne = 0;
        v->f.EnumerateDeviceExtensionProperties(devs[i], nullptr, &ne, nullptr);
        std::vector<VkExtensionProperties> ex(ne);
        if (ne) v->f.EnumerateDeviceExtensionProperties(devs[i], nullptr, &ne, ex.data());
        if (!has_ext(ex, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;
        for (uint32_t q = 0; q < nq; q++) {
            VkBool32 ok = VK_FALSE;
            v->f.GetPhysicalDeviceSurfaceSupportKHR(devs[i], q, v->surface, &ok);
            if ((qp[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) && ok) { v->phys = devs[i]; v->qfam = q; best = (int)i; break; }
        }
        if (best >= 0) break;
    }
    if (best < 0) return fail("ningun dispositivo con cola grafica y presentacion");
    VkPhysicalDeviceProperties props{};
    v->f.GetPhysicalDeviceProperties(v->phys, &props);
    v->f.GetPhysicalDeviceMemoryProperties(v->phys, &v->mem);
    std::printf("vulkan: presentacion en %s | API %u.%u.%u | controlador 0x%X | cola %u\n", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
                VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion), props.driverVersion, v->qfam);

    const float prio = 1.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = v->qfam; qi.queueCount = 1; qi.pQueuePriorities = &prio;
    const char* dext[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
    VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi; di.enabledExtensionCount = 1; di.ppEnabledExtensionNames = dext;
    r = v->f.CreateDevice(v->phys, &di, nullptr, &v->dev);
    if (r != VK_SUCCESS) { std::printf("vulkan: CreateDevice fallo (%d)\n", (int)r); return fail("sin dispositivo logico"); }
    if (!load_device(v)) return fail("faltan funciones de dispositivo");
    v->dev_ok = true;
    v->f.GetDeviceQueue(v->dev, v->qfam, 0, &v->queue);

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pci.queueFamilyIndex = v->qfam;
    if (v->f.CreateCommandPool(v->dev, &pci, nullptr, &v->pool) != VK_SUCCESS) return fail("sin pool de comandos");
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = v->pool; cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cai.commandBufferCount = kFrames;
    if (v->f.AllocateCommandBuffers(v->dev, &cai, v->cmd) != VK_SUCCESS) return fail("sin buffers de comandos");
    for (int i = 0; i < kFrames; i++) {
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        if (v->f.CreateFence(v->dev, &fi, nullptr, &v->fence[i]) != VK_SUCCESS || v->f.CreateSemaphore(v->dev, &si, nullptr, &v->acquire[i]) != VK_SUCCESS)
            return fail("sin vallas/semaforos");
    }

    for (int s = 0; s < 2; s++) {
        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sci.magFilter = sci.minFilter = s ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
        sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.maxLod = 0.0f;
        if (v->f.CreateSampler(v->dev, &sci, nullptr, &v->samp[s]) != VK_SUCCESS) return fail("sin sampler");
    }
    VkDescriptorSetLayoutBinding b{};
    b.binding = 0; b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; b.descriptorCount = 1; b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.bindingCount = 1; dli.pBindings = &b;
    if (v->f.CreateDescriptorSetLayout(v->dev, &dli, nullptr, &v->dsl) != VK_SUCCESS) return fail("sin layout de descriptores");
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4};
    VkDescriptorPoolCreateInfo dpi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    dpi.maxSets = 4; dpi.poolSizeCount = 1; dpi.pPoolSizes = &ps;
    if (v->f.CreateDescriptorPool(v->dev, &dpi, nullptr, &v->dpool) != VK_SUCCESS) return fail("sin pool de descriptores");
    VkDescriptorSetLayout lays[4] = {v->dsl, v->dsl, v->dsl, v->dsl};
    VkDescriptorSet sets[4] = {};
    VkDescriptorSetAllocateInfo dai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    dai.descriptorPool = v->dpool; dai.descriptorSetCount = 4; dai.pSetLayouts = lays;
    if (v->f.AllocateDescriptorSets(v->dev, &dai, sets) != VK_SUCCESS) return fail("sin sets de descriptores");
    v->frame_tex.set[0] = sets[0]; v->frame_tex.set[1] = sets[1];
    v->panel_tex.set[0] = sets[2]; v->panel_tex.set[1] = sets[3];

    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1; pli.pSetLayouts = &v->dsl;
    if (v->f.CreatePipelineLayout(v->dev, &pli, nullptr, &v->blit_layout) != VK_SUCCESS) return fail("sin layout de pipeline (blit)");
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, (uint32_t)sizeof(PushConst)};
    VkPipelineLayoutCreateInfo tli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    tli.pushConstantRangeCount = 1; tli.pPushConstantRanges = &pcr;
    if (v->f.CreatePipelineLayout(v->dev, &tli, nullptr, &v->touch_layout) != VK_SUCCESS) return fail("sin layout de pipeline (tactil)");
    v->m_bv = make_module(v, kBlitVert, sizeof kBlitVert);
    v->m_bf = make_module(v, kBlitFrag, sizeof kBlitFrag);
    v->m_tv = make_module(v, kTouchVert, sizeof kTouchVert);
    v->m_tf = make_module(v, kTouchFrag, sizeof kTouchFrag);
    if (!v->m_bv || !v->m_bf || !v->m_tv || !v->m_tf) return fail("el controlador rechazo un shader SPIR-V");

    int ww = 0, wh = 0;
    SDL_GetWindowSizeInPixels(window, &ww, &wh);
    if (!build_swapchain(v, ww, wh, true)) return fail("sin swapchain");
    v->last_view_w = ww; v->last_view_h = wh;
    return v;
}

int ttt_vk_present(TttVk* v, const TttVkFrame* fr) {
    if (!v || !fr || !fr->rgba || fr->sw <= 0 || fr->sh <= 0 || fr->view_w <= 0 || fr->view_h <= 0) return -1;
    if (v->lost && !revive(v, fr->view_w, fr->view_h)) { v->n_skipped++; return 0; }
    if (fr->view_w != v->last_view_w || fr->view_h != v->last_view_h) { v->rebuild = true; v->last_view_w = fr->view_w; v->last_view_h = fr->view_h; }
    if (v->rebuild) {
        v->f.DeviceWaitIdle(v->dev);
        if (!build_swapchain(v, fr->view_w, fr->view_h, v->n_rebuild < 4)) {
            v->lost = true; drop_surface(v); v->n_lost++; return 0;
        }
        v->rebuild = false; v->n_rebuild++;
    }
    if (!v->sc) { v->lost = true; return 0; }

    const uint64_t t0 = SDL_GetTicksNS();
    const int f = (int)(v->frame % kFrames);
    v->f.WaitForFences(v->dev, 1, &v->fence[f], VK_TRUE, UINT64_MAX);
    uint32_t idx = 0;
    VkResult r = v->f.AcquireNextImageKHR(v->dev, v->sc, UINT64_MAX, v->acquire[f], VK_NULL_HANDLE, &idx);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) { v->rebuild = true; v->n_skipped++; return 0; }
    if (r == VK_ERROR_SURFACE_LOST_KHR) { v->lost = true; drop_surface(v); v->n_lost++; v->n_skipped++; return 0; }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) { std::printf("vulkan: AcquireNextImageKHR fallo (%d)\n", (int)r); v->n_skipped++; return 0; }
    if (r == VK_SUBOPTIMAL_KHR) v->n_subopt++;
    v->f.ResetFences(v->dev, 1, &v->fence[f]);

    VkCommandBuffer cb = v->cmd[f];
    v->f.ResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    v->f.BeginCommandBuffer(cb, &bi);

    bool ok = upload(v, cb, v->frame_tex, f, fr->rgba, fr->sw, fr->sh);
    const bool has_panel = fr->panel && fr->panel_w > 0 && fr->panel_h > 0;
    if (ok && has_panel) ok = upload(v, cb, v->panel_tex, f, fr->panel, fr->panel_w, fr->panel_h);
    if (!ok) {
        // keep the fence signalled/usable: submit the empty buffer so the frame slot stays consistent
        v->f.EndCommandBuffer(cb);
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        VkPipelineStageFlags ws = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        si.waitSemaphoreCount = 1; si.pWaitSemaphores = &v->acquire[f]; si.pWaitDstStageMask = &ws; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
        v->f.QueueSubmit(v->queue, 1, &si, v->fence[f]);
        v->frame++;
        return -1;
    }

    VkClearValue clear{};
    clear.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    VkRenderPassBeginInfo rb{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rb.renderPass = v->rp; rb.framebuffer = v->fbs[idx]; rb.renderArea = {{0, 0}, v->ext}; rb.clearValueCount = 1; rb.pClearValues = &clear;
    v->f.CmdBeginRenderPass(cb, &rb, VK_SUBPASS_CONTENTS_INLINE);

    const float ew = (float)v->ext.width, eh = (float)v->ext.height;
    const VkRect2D full{{0, 0}, v->ext};
    v->f.CmdSetScissor(cb, 0, 1, &full);

    // 1) the frame: fill the surface or keep the PSP aspect (bars are the black clear colour)
    float dw = ew, dh = eh;
    if (fr->scale_mode == 0) {
        const double sa = (double)fr->sw / (double)fr->sh, va = (double)ew / (double)eh;
        if (va > sa) dw = (float)((double)eh * sa); else dh = (float)((double)ew / sa);
    }
    dw = std::floor(dw); dh = std::floor(dh);
    if (dw >= 1.0f && dh >= 1.0f) {
        VkViewport vp{std::floor((ew - dw) * 0.5f), std::floor((eh - dh) * 0.5f), dw, dh, 0.0f, 1.0f};
        v->f.CmdSetViewport(cb, 0, 1, &vp);
        // nearest keeps pixels crisp only for whole multiples of the source; otherwise linear (same rule as the GLES presenter)
        static int forced = -2;   // TTT_PRESENT_FILTER (launcher): "linear" / "nearest" force the filter, anything else keeps the rule above
        if (forced == -2) { const char* e = getenv("TTT_PRESENT_FILTER"); forced = e && !strcmp(e, "linear") ? 1 : e && !strcmp(e, "nearest") ? 0 : -1; }
        const bool whole = forced >= 0 ? forced == 0 : (((int)dw % fr->sw == 0) && ((int)dh % fr->sh == 0));
        v->f.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, v->p_blit);
        v->f.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, v->blit_layout, 0, 1, &v->frame_tex.set[whole ? 0 : 1], 0, nullptr);
        v->f.CmdDraw(cb, 3, 1, 0, 0);
    }

    VkViewport fullvp{0.0f, 0.0f, ew, eh, 0.0f, 1.0f};
    // 2) touch controls (one SDF quad per primitive)
    if (fr->prims && fr->prim_count > 0 && fr->opacity > 0.0f) {
        v->f.CmdSetViewport(cb, 0, 1, &fullvp);
        v->f.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, v->p_touch);
        for (int i = 0; i < fr->prim_count; i++) {
            const ttt_touch::Prim& p = fr->prims[i];
            const uint32_t t = p.tint ? p.tint : 0xFFFFFFu;
            PushConst pc{};
            pc.rect[0] = p.cx; pc.rect[1] = p.cy; pc.rect[2] = p.rx; pc.rect[3] = p.ry;
            pc.color[0] = ((t >> 16) & 255) / 255.0f; pc.color[1] = ((t >> 8) & 255) / 255.0f; pc.color[2] = (t & 255) / 255.0f; pc.color[3] = fr->opacity;
            pc.view[0] = (float)fr->view_w; pc.view[1] = (float)fr->view_h;   // prims are in window pixels; the swapchain has the same size
            pc.lit = p.lit; pc.param = p.param; pc.kind = (int32_t)p.kind;
            v->f.CmdPushConstants(cb, v->touch_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
            v->f.CmdDraw(cb, 4, 1, 0, 0);
        }
    }
    // 3) OSK panel over the whole view
    if (has_panel) {
        v->f.CmdSetViewport(cb, 0, 1, &fullvp);
        v->f.CmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, v->p_blit_blend);
        v->f.CmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, v->blit_layout, 0, 1, &v->panel_tex.set[1], 0, nullptr);
        v->f.CmdDraw(cb, 3, 1, 0, 0);
    }
    v->f.CmdEndRenderPass(cb);
    v->f.EndCommandBuffer(cb);

    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkPipelineStageFlags ws = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    si.waitSemaphoreCount = 1; si.pWaitSemaphores = &v->acquire[f]; si.pWaitDstStageMask = &ws;
    si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1; si.pSignalSemaphores = &v->render_done[idx];
    r = v->f.QueueSubmit(v->queue, 1, &si, v->fence[f]);
    v->frame++;
    if (r != VK_SUCCESS) { std::printf("vulkan: QueueSubmit fallo (%d)\n", (int)r); return -1; }

    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &v->render_done[idx]; pi.swapchainCount = 1; pi.pSwapchains = &v->sc; pi.pImageIndices = &idx;
    r = v->f.QueuePresentKHR(v->queue, &pi);
    if (r == VK_SUBOPTIMAL_KHR) v->n_subopt++;
    else if (r == VK_ERROR_OUT_OF_DATE_KHR) v->rebuild = true;
    else if (r == VK_ERROR_SURFACE_LOST_KHR) { v->lost = true; drop_surface(v); v->n_lost++; return 0; }
    else if (r != VK_SUCCESS) { std::printf("vulkan: QueuePresentKHR fallo (%d)\n", (int)r); return 0; }
    v->n_present++;
    const uint64_t dt = SDL_GetTicksNS() - t0;
    v->slow_ns = std::max(v->slow_ns, dt);
    if (dt > 50000000ull) v->n_slow++;
    if (v->n_present % 1800 == 0) { ttt_vk_report(v); v->slow_ns = 0; }   // the process may be killed without a clean shutdown
    return 1;
}

void ttt_vk_report(const TttVk* v) {
    if (!v) return;
    std::printf("vulkan: %llu cuadros presentados, %llu omitidos, %llu swapchains reconstruidas, %llu perdidas de superficie, %llu avisos subopt., %llu cuadros de mas de 50 ms (peor %.1f ms)\n",
                (unsigned long long)v->n_present, (unsigned long long)v->n_skipped, (unsigned long long)v->n_rebuild, (unsigned long long)v->n_lost,
                (unsigned long long)v->n_subopt, (unsigned long long)v->n_slow, (double)v->slow_ns / 1e6);
}

void ttt_vk_destroy(TttVk* v) {
    if (!v) return;
    if (v->dev && v->dev_ok) {
        v->f.DeviceWaitIdle(v->dev);
        destroy_swapchain(v);
        destroy_pass_and_pipes(v);
        destroy_tex(v, v->frame_tex);
        destroy_tex(v, v->panel_tex);
        if (v->m_bv) v->f.DestroyShaderModule(v->dev, v->m_bv, nullptr);
        if (v->m_bf) v->f.DestroyShaderModule(v->dev, v->m_bf, nullptr);
        if (v->m_tv) v->f.DestroyShaderModule(v->dev, v->m_tv, nullptr);
        if (v->m_tf) v->f.DestroyShaderModule(v->dev, v->m_tf, nullptr);
        if (v->blit_layout) v->f.DestroyPipelineLayout(v->dev, v->blit_layout, nullptr);
        if (v->touch_layout) v->f.DestroyPipelineLayout(v->dev, v->touch_layout, nullptr);
        if (v->dpool) v->f.DestroyDescriptorPool(v->dev, v->dpool, nullptr);
        if (v->dsl) v->f.DestroyDescriptorSetLayout(v->dev, v->dsl, nullptr);
        for (int s = 0; s < 2; s++) if (v->samp[s]) v->f.DestroySampler(v->dev, v->samp[s], nullptr);
        for (int i = 0; i < kFrames; i++) {
            if (v->fence[i]) v->f.DestroyFence(v->dev, v->fence[i], nullptr);
            if (v->acquire[i]) v->f.DestroySemaphore(v->dev, v->acquire[i], nullptr);
        }
        if (v->pool) v->f.DestroyCommandPool(v->dev, v->pool, nullptr);
        v->f.DestroyDevice(v->dev, nullptr);
    }
    if (v->inst) {
        if (v->surface) SDL_Vulkan_DestroySurface(v->inst, v->surface, nullptr);
        v->f.DestroyInstance(v->inst, nullptr);
    }
    delete v;
}
