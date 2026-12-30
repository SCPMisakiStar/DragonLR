#pragma once
// On-screen PSP controls for Android: layout, multi-touch capture and the resulting pad state.
// Platform neutral (no SDL/GL) so it can be unit-tested on the host. Coordinates are view pixels, y down.
#include <cstdint>
#include <vector>

namespace ttt_touch {

enum Button : uint32_t {  // PSP sceCtrl bits
    kSelect = 0x0001, kStart = 0x0008, kUp = 0x0010, kRight = 0x0020, kDown = 0x0040, kLeft = 0x0080,
    kL = 0x0100, kR = 0x0200, kTriangle = 0x1000, kCircle = 0x2000, kCross = 0x4000, kSquare = 0x8000,
};

enum PrimKind { kStickBase, kStickKnob, kDpadBase, kDpadArrow, kFaceDisc, kGlyphTriangle, kGlyphCircle, kGlyphCross,
                kGlyphSquare, kShoulder, kGlyphL, kGlyphR, kPill, kIconStart, kIconSelect };

struct Prim {
    PrimKind kind;
    float cx, cy, rx, ry;   // centre and half size in pixels
    float lit;              // 0..1 (pressed)
    float param;            // arrow direction 0 up, 1 right, 2 down, 3 left
    uint32_t tint;          // 0xRRGGBB, 0 = default
};

struct Layout {
    float stick_cx, stick_cy, stick_r;
    float dpad_cx, dpad_cy, dpad_r;
    float face_cx, face_cy, face_off, face_r;
    float l_x, l_y, l_w, l_h, r_x, r_y, r_w, r_h;
    float sel_x, sel_y, start_x, start_y, pill_w, pill_h;
};

class Controller {
public:
    void set_view(int width, int height, float scale = 1.0f);
    Layout layout() const { return layout_; }
    void down(int64_t id, float x, float y);
    void move(int64_t id, float x, float y);
    void up(int64_t id);
    void cancel_all();
    bool any_touch() const { return !fingers_.empty(); }
    uint32_t buttons() const;
    uint8_t stick_x() const;
    uint8_t stick_y() const;
    void primitives(std::vector<Prim>* out) const;

private:
    enum Owner { kNone, kStick, kDpad, kFace, kLeftShoulder, kRightShoulder, kSelectBtn, kStartBtn };
    struct Finger { int64_t id; float x, y; Owner owner; };
    Owner classify(float x, float y) const;
    void stick_vector(float* vx, float* vy) const;
    Layout layout_{};
    std::vector<Finger> fingers_;
    int width_ = 0, height_ = 0;
};

}  // namespace ttt_touch
