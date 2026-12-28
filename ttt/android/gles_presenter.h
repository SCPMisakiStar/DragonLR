#pragma once

#include <cstdint>

// Minimal GLES 3.0 presenter for the PSP 480x272 software framebuffer.
// The caller must own a current EGL/GLES context and pass RGBA8 pixel data.
struct TttGlesPresenter {
    unsigned int program = 0;
    unsigned int texture = 0;
    unsigned int vao = 0;
    int texture_width = 0;
    int texture_height = 0;
    int sampler_location = -1;
    int scale_mode = 1;        // 0 = keep the PSP aspect ratio (bars), 1 = fill the whole screen
    int filter_mode = -1;      // current texture filter: 0 nearest, 1 linear
};

bool ttt_gles_presenter_init(TttGlesPresenter* presenter);
bool ttt_gles_presenter_draw(TttGlesPresenter* presenter,
                             const std::uint8_t* rgba,
                             int source_width, int source_height,
                             int viewport_width, int viewport_height);
void ttt_gles_presenter_destroy(TttGlesPresenter* presenter);
