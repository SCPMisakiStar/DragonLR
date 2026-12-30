#include "touch_controls.h"

#include <algorithm>
#include <cmath>

namespace ttt_touch {
namespace {
float dist(float ax, float ay, float bx, float by) { return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by)); }
bool in_rect(float x, float y, float rx, float ry, float rw, float rh, float grow) {
    return x >= rx - grow && x <= rx + rw + grow && y >= ry - grow && y <= ry + rh + grow;
}
}  // namespace

void Controller::set_view(int width, int height, float scale) {
    width_ = width; height_ = height;
    scale = std::min(std::max(scale, 0.6f), 1.6f);
    const float u = (float)height * scale;       // one unit = view height (times the user scale)
    const float m = 0.035f * (float)height;       // margin to the screen edges
    Layout& l = layout_;
    l.stick_r = 0.17f * u;
    l.stick_cx = m + l.stick_r * 1.25f;
    l.stick_cy = (float)height - m - l.stick_r * 1.15f;
    l.dpad_r = 0.125f * u;
    l.dpad_cx = m + l.dpad_r * 1.45f;
    l.dpad_cy = l.stick_cy - l.stick_r - l.dpad_r * 1.35f;
    l.face_r = 0.078f * u;
    l.face_off = 0.135f * u;
    l.face_cx = (float)width - m - l.face_off - l.face_r * 1.3f;
    l.face_cy = (float)height - m - l.face_off - l.face_r * 1.1f;
    l.l_w = l.r_w = 0.34f * u; l.l_h = l.r_h = 0.12f * u;
    l.l_x = m; l.l_y = m;
    l.r_x = (float)width - m - l.r_w; l.r_y = m;
    l.pill_w = 0.15f * u; l.pill_h = 0.065f * u;
    l.sel_x = (float)width * 0.5f - l.pill_w - 0.02f * u;
    l.start_x = (float)width * 0.5f + 0.02f * u;
    l.sel_y = l.start_y = (float)height - m - l.pill_h;
    cancel_all();
}

Controller::Owner Controller::classify(float x, float y) const {
    const Layout& l = layout_;
    const float grow = 0.03f * (float)height_;
    if (in_rect(x, y, l.l_x, l.l_y, l.l_w, l.l_h, grow)) return kLeftShoulder;
    if (in_rect(x, y, l.r_x, l.r_y, l.r_w, l.r_h, grow)) return kRightShoulder;
    if (in_rect(x, y, l.sel_x, l.sel_y, l.pill_w, l.pill_h, grow)) return kSelectBtn;
    if (in_rect(x, y, l.start_x, l.start_y, l.pill_w, l.pill_h, grow)) return kStartBtn;
    if (dist(x, y, l.stick_cx, l.stick_cy) <= l.stick_r * 1.7f) return kStick;
    if (dist(x, y, l.dpad_cx, l.dpad_cy) <= l.dpad_r * 1.5f) return kDpad;
    if (dist(x, y, l.face_cx, l.face_cy) <= l.face_off + l.face_r * 1.7f) return kFace;
    return kNone;
}

void Controller::down(int64_t id, float x, float y) {
    for (Finger& f : fingers_) if (f.id == id) { f.x = x; f.y = y; return; }
    fingers_.push_back({id, x, y, classify(x, y)});
}
void Controller::move(int64_t id, float x, float y) {
    for (Finger& f : fingers_) if (f.id == id) { f.x = x; f.y = y; return; }
    down(id, x, y);   // a move for an unknown finger (a missed down) starts it
}
void Controller::up(int64_t id) {
    fingers_.erase(std::remove_if(fingers_.begin(), fingers_.end(), [&](const Finger& f) { return f.id == id; }), fingers_.end());
}
void Controller::cancel_all() { fingers_.clear(); }

void Controller::stick_vector(float* vx, float* vy) const {
    *vx = *vy = 0.0f;
    for (const Finger& f : fingers_) {
        if (f.owner != kStick) continue;
        float dx = (f.x - layout_.stick_cx) / layout_.stick_r, dy = (f.y - layout_.stick_cy) / layout_.stick_r;
        const float len = std::sqrt(dx * dx + dy * dy);
        if (len > 1.0f) { dx /= len; dy /= len; }
        if (len < 0.10f) { dx = dy = 0.0f; }
        *vx = dx; *vy = dy;
        return;
    }
}
uint8_t Controller::stick_x() const { float x, y; stick_vector(&x, &y); return (uint8_t)std::min(255, std::max(0, (int)std::lround(128.0f + x * 127.0f))); }
uint8_t Controller::stick_y() const { float x, y; stick_vector(&x, &y); return (uint8_t)std::min(255, std::max(0, (int)std::lround(128.0f + y * 127.0f))); }

uint32_t Controller::buttons() const {
    uint32_t b = 0;
    const Layout& l = layout_;
    for (const Finger& f : fingers_) {
        switch (f.owner) {
            case kLeftShoulder: b |= kL; break;
            case kRightShoulder: b |= kR; break;
            case kSelectBtn: b |= kSelect; break;
            case kStartBtn: b |= kStart; break;
            case kDpad: {
                const float dx = f.x - l.dpad_cx, dy = f.y - l.dpad_cy;
                const float len = std::sqrt(dx * dx + dy * dy);
                if (len < l.dpad_r * 0.22f) break;
                if (dy < -0.38f * len) b |= kUp;
                if (dy > 0.38f * len) b |= kDown;
                if (dx < -0.38f * len) b |= kLeft;
                if (dx > 0.38f * len) b |= kRight;
                break;
            }
            case kFace: {
                const struct { float ox, oy; uint32_t bit; } btn[4] = {
                    {0.0f, -1.0f, kTriangle}, {1.0f, 0.0f, kCircle}, {0.0f, 1.0f, kCross}, {-1.0f, 0.0f, kSquare}};
                float d[4];
                for (int i = 0; i < 4; ++i) d[i] = dist(f.x, f.y, l.face_cx + btn[i].ox * l.face_off, l.face_cy + btn[i].oy * l.face_off);
                int best = 0;
                for (int i = 1; i < 4; ++i) if (d[i] < d[best]) best = i;
                if (d[best] <= l.face_r * 1.45f) b |= btn[best].bit;
                for (int i = 0; i < 4; ++i)   // a finger between two buttons presses both (rolling combos)
                    if (i != best && d[i] <= l.face_r * 1.0f) b |= btn[i].bit;
                break;
            }
            default: break;
        }
    }
    return b;
}

void Controller::primitives(std::vector<Prim>* out) const {
    if (!out) return;
    const Layout& l = layout_;
    const uint32_t b = buttons();
    float vx, vy;
    stick_vector(&vx, &vy);
    out->push_back({kStickBase, l.stick_cx, l.stick_cy, l.stick_r, l.stick_r, 0.0f, 0.0f, 0});
    out->push_back({kStickKnob, l.stick_cx + vx * l.stick_r * 0.75f, l.stick_cy + vy * l.stick_r * 0.75f,
                    l.stick_r * 0.42f, l.stick_r * 0.42f, (vx != 0.0f || vy != 0.0f) ? 1.0f : 0.0f, 0.0f, 0});
    out->push_back({kDpadBase, l.dpad_cx, l.dpad_cy, l.dpad_r, l.dpad_r, 0.0f, 0.0f, 0});
    const struct { uint32_t bit; float ox, oy; } arrows[4] = {{kUp, 0, -1}, {kRight, 1, 0}, {kDown, 0, 1}, {kLeft, -1, 0}};
    for (int i = 0; i < 4; ++i)
        out->push_back({kDpadArrow, l.dpad_cx + arrows[i].ox * l.dpad_r * 0.66f, l.dpad_cy + arrows[i].oy * l.dpad_r * 0.66f,
                        l.dpad_r * 0.30f, l.dpad_r * 0.30f, (b & arrows[i].bit) ? 1.0f : 0.0f, (float)i, 0});
    const struct { PrimKind glyph; uint32_t bit; float ox, oy; uint32_t tint; } face[4] = {
        {kGlyphTriangle, kTriangle, 0, -1, 0x59D9B4}, {kGlyphCircle, kCircle, 1, 0, 0xFF6B6B},
        {kGlyphCross, kCross, 0, 1, 0x6BA8FF}, {kGlyphSquare, kSquare, -1, 0, 0xF28BD0}};
    for (int i = 0; i < 4; ++i) {
        const float cx = l.face_cx + face[i].ox * l.face_off, cy = l.face_cy + face[i].oy * l.face_off;
        const float lit = (b & face[i].bit) ? 1.0f : 0.0f;
        out->push_back({kFaceDisc, cx, cy, l.face_r, l.face_r, lit, 0.0f, face[i].tint});
        out->push_back({face[i].glyph, cx, cy, l.face_r, l.face_r, lit, 0.0f, face[i].tint});
    }
    out->push_back({kShoulder, l.l_x + l.l_w * 0.5f, l.l_y + l.l_h * 0.5f, l.l_w * 0.5f, l.l_h * 0.5f, (b & kL) ? 1.0f : 0.0f, 0.0f, 0});
    out->push_back({kGlyphL, l.l_x + l.l_w * 0.5f, l.l_y + l.l_h * 0.5f, l.l_h * 0.32f, l.l_h * 0.32f, (b & kL) ? 1.0f : 0.0f, 0.0f, 0});
    out->push_back({kShoulder, l.r_x + l.r_w * 0.5f, l.r_y + l.r_h * 0.5f, l.r_w * 0.5f, l.r_h * 0.5f, (b & kR) ? 1.0f : 0.0f, 0.0f, 0});
    out->push_back({kGlyphR, l.r_x + l.r_w * 0.5f, l.r_y + l.r_h * 0.5f, l.r_h * 0.32f, l.r_h * 0.32f, (b & kR) ? 1.0f : 0.0f, 0.0f, 0});
    out->push_back({kPill, l.sel_x + l.pill_w * 0.5f, l.sel_y + l.pill_h * 0.5f, l.pill_w * 0.5f, l.pill_h * 0.5f, (b & kSelect) ? 1.0f : 0.0f, 0.0f, 0});
    out->push_back({kIconSelect, l.sel_x + l.pill_w * 0.5f, l.sel_y + l.pill_h * 0.5f, l.pill_h * 0.3f, l.pill_h * 0.3f, (b & kSelect) ? 1.0f : 0.0f, 0.0f, 0});
    out->push_back({kPill, l.start_x + l.pill_w * 0.5f, l.start_y + l.pill_h * 0.5f, l.pill_w * 0.5f, l.pill_h * 0.5f, (b & kStart) ? 1.0f : 0.0f, 0.0f, 0});
    out->push_back({kIconStart, l.start_x + l.pill_w * 0.5f, l.start_y + l.pill_h * 0.5f, l.pill_h * 0.3f, l.pill_h * 0.3f, (b & kStart) ? 1.0f : 0.0f, 0.0f, 0});
}

}  // namespace ttt_touch
