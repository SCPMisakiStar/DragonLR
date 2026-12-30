#pragma once

#include <cstdint>

struct SDL_Window;

struct TttVulkanPresenter {
    void* impl = nullptr;
    bool initialized = false;
    bool suspended = false;
    int scale_mode = 1; // 0 = preserve aspect ratio with bars, 1 = stretch
};

// Presents the software GE framebuffer through Vulkan transfer commands.
// The caller owns SDL video initialization and the SDL window.
bool ttt_vulkan_presenter_init(TttVulkanPresenter* presenter, SDL_Window* window);
bool ttt_vulkan_presenter_draw(TttVulkanPresenter* presenter, const uint8_t* rgba,
                               int source_width, int source_height);
void ttt_vulkan_presenter_destroy(TttVulkanPresenter* presenter);
