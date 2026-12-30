#pragma once

#include <cstdint>
#include <vector>

struct SDL_Window;

struct TttVulkanPresenter {
    void* loader = nullptr;
    void* gipa = nullptr;
    void* instance = nullptr;
    void* physical = nullptr;
    void* device = nullptr;
    void* surface = nullptr;
    void* queue = nullptr;
    void* swapchain = nullptr;
    void* command_pool = nullptr;
    void* command_buffer = nullptr;
    void* image_available = nullptr;
    void* render_finished = nullptr;
    void* fence = nullptr;
    void* staging = nullptr;
    void* staging_memory = nullptr;
    void* mapped = nullptr;
    uint32_t queue_family = UINT32_MAX;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t format = 0;
    uint32_t memory_type = UINT32_MAX;
    size_t staging_size = 0;
    bool initialized = false;
    bool suspended = false;
};

// Presents the software GE framebuffer through Vulkan transfer commands.
// The caller owns SDL video initialization and the SDL window.
bool ttt_vulkan_presenter_init(TttVulkanPresenter* presenter, SDL_Window* window);
bool ttt_vulkan_presenter_draw(TttVulkanPresenter* presenter, const uint8_t* rgba,
                               int source_width, int source_height);
void ttt_vulkan_presenter_destroy(TttVulkanPresenter* presenter);
