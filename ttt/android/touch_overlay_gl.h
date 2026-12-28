#pragma once
#include "touch_controls.h"
#include <vector>

// Draws the on-screen controls (shape SDFs in one small shader) on top of the already presented frame.
struct TttTouchOverlayGl {
    unsigned int program = 0;
    unsigned int vao = 0;
    int u_view = -1, u_rect = -1, u_kind = -1, u_color = -1, u_lit = -1, u_param = -1;
};
bool ttt_touch_overlay_init(TttTouchOverlayGl* overlay);
// opacity 0..1 is the user's setting; the surface must be current and the default framebuffer bound.
void ttt_touch_overlay_draw(const TttTouchOverlayGl* overlay, const std::vector<ttt_touch::Prim>& prims,
                            int view_w, int view_h, float opacity);
void ttt_touch_overlay_destroy(TttTouchOverlayGl* overlay);
