#pragma once
// Vulkan presenter for the PSP 480x272 software framebuffer (hito H1 del backend Vulkan).
// Draws exactly what the GLES path draws: the frame (letterbox or fill, nearest/linear), the touch controls and the OSK panel.
// The CPU rasterizer still produces the image; nothing here touches the GE state.
#include "touch_controls.h"

#include <cstdint>

struct SDL_Window;
struct TttVk;

struct TttVkFrame {
    const std::uint8_t* rgba = nullptr;       // frame, RGBA8, sw x sh
    int sw = 0, sh = 0;
    int view_w = 0, view_h = 0;               // window size in pixels (the swapchain follows it)
    int scale_mode = 1;                       // 0 keep the PSP aspect ratio (bars), 1 fill the screen
    const ttt_touch::Prim* prims = nullptr;   // touch controls (may be null / 0)
    int prim_count = 0;
    float opacity = 0.0f;
    const std::uint8_t* panel = nullptr;      // optional RGBA8 panel (OSK), panel_w x panel_h, drawn over the whole view
    int panel_w = 0, panel_h = 0;
};

// Creates the instance/device/swapchain for a window created with SDL_WINDOW_VULKAN. Returns null (and prints why) on failure.
TttVk* ttt_vk_create(SDL_Window* window);
// 1 = frame presented, 0 = nothing drawn this time (surface lost / out of date / minimized: try again next frame), -1 = unusable.
int ttt_vk_present(TttVk* vk, const TttVkFrame* frame);
// Print the end-of-session counters (frames, swapchain recreations, slow frames).
void ttt_vk_report(const TttVk* vk);
void ttt_vk_destroy(TttVk* vk);
