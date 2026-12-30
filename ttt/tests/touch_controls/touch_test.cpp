#include "../../android/touch_controls.h"
#include <cmath>
#include <cstdio>
using namespace ttt_touch;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "FALLO linea %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main() {
    for (int pass = 0; pass < 2; ++pass) {
        // Infinix X692 (1640x720) and a 16:9 phone (1920x1080)
        const int W = pass ? 1920 : 1640, H = pass ? 1080 : 720;
        Controller c; c.set_view(W, H, 1.0f);
        const Layout l = c.layout();
        CHECK(c.buttons() == 0 && c.stick_x() == 128 && c.stick_y() == 128);
        // all controls inside the screen and not overlapping each other's capture centres
        CHECK(l.stick_cx - l.stick_r >= 0 && l.stick_cy + l.stick_r <= H);
        CHECK(l.face_cx + l.face_off + l.face_r <= W && l.face_cy + l.face_off + l.face_r <= H);
        CHECK(l.dpad_cy + l.dpad_r < l.stick_cy - l.stick_r);
        CHECK(l.l_y + l.l_h < l.dpad_cy - l.dpad_r);
        CHECK(l.sel_x + l.pill_w < l.start_x);

        // face buttons
        c.down(1, l.face_cx, l.face_cy + l.face_off); CHECK(c.buttons() == kCross);
        c.up(1); CHECK(c.buttons() == 0);
        c.down(2, l.face_cx + l.face_off, l.face_cy); CHECK(c.buttons() == kCircle);
        c.down(3, l.face_cx - l.face_off, l.face_cy); CHECK(c.buttons() == (kCircle | kSquare));  // two fingers
        c.move(2, l.face_cx, l.face_cy - l.face_off); CHECK(c.buttons() == (kTriangle | kSquare)); // slide ○ -> △
        c.cancel_all(); CHECK(c.buttons() == 0);

        // stick: full right, full up-left, dead zone, clamped outside
        c.down(10, l.stick_cx + l.stick_r, l.stick_cy); CHECK(c.stick_x() == 255 && c.stick_y() == 128);
        c.move(10, l.stick_cx - l.stick_r * 3, l.stick_cy - l.stick_r * 3);
        CHECK(c.stick_x() < 128 && c.stick_y() < 128 && c.stick_x() >= 128 - 127 - 1);
        const float d = std::sqrt((128.0f - c.stick_x()) * (128.0f - c.stick_x()) + (128.0f - c.stick_y()) * (128.0f - c.stick_y()));
        CHECK(d <= 127.5f);                                   // clamped to the circle
        c.move(10, l.stick_cx + l.stick_r * 0.05f, l.stick_cy); CHECK(c.stick_x() == 128);
        c.move(10, l.stick_cx + l.stick_r * 0.30f, l.stick_cy); CHECK(c.stick_x() == 128 + 38);   // analogue: partial deflection
        c.move(10, l.stick_cx, l.stick_cy - l.stick_r * 0.6f); CHECK(c.stick_x() == 128 && c.stick_y() == 52);
        c.move(10, l.stick_cx + l.stick_r * 5.0f, l.stick_cy + 5);  // finger leaves the base: stays captured
        CHECK(c.stick_x() == 255);
        c.up(10); CHECK(c.stick_x() == 128 && c.stick_y() == 128);

        // d-pad: 4 directions and a diagonal
        c.down(20, l.dpad_cx, l.dpad_cy - l.dpad_r); CHECK(c.buttons() == kUp);
        c.move(20, l.dpad_cx + l.dpad_r, l.dpad_cy); CHECK(c.buttons() == kRight);
        c.move(20, l.dpad_cx, l.dpad_cy + l.dpad_r); CHECK(c.buttons() == kDown);
        c.move(20, l.dpad_cx - l.dpad_r, l.dpad_cy); CHECK(c.buttons() == kLeft);
        c.move(20, l.dpad_cx + l.dpad_r * 0.7f, l.dpad_cy - l.dpad_r * 0.7f); CHECK(c.buttons() == (kUp | kRight));
        c.move(20, l.dpad_cx, l.dpad_cy); CHECK(c.buttons() == 0);   // centre: neutral
        c.up(20);

        // shoulders, start, select
        c.down(30, l.l_x + 5, l.l_y + 5); c.down(31, l.r_x + l.r_w - 5, l.r_y + 5);
        CHECK(c.buttons() == (kL | kR)); c.up(30); c.up(31);
        c.down(32, l.start_x + 5, l.start_y + 5); CHECK(c.buttons() == kStart); c.up(32);
        c.down(33, l.sel_x + 5, l.sel_y + 5); CHECK(c.buttons() == kSelect); c.up(33);

        // move + attack at once (stick finger and face finger), and a tap on empty screen does nothing
        c.down(40, l.stick_cx + l.stick_r, l.stick_cy); c.down(41, l.face_cx, l.face_cy + l.face_off);
        CHECK(c.stick_x() == 255 && c.buttons() == kCross);
        c.down(42, W * 0.5f, H * 0.5f); CHECK(c.buttons() == kCross);
        c.cancel_all(); CHECK(c.buttons() == 0 && c.stick_x() == 128 && !c.any_touch());

        // primitives are produced and a pressed control is lit
        c.down(50, l.face_cx, l.face_cy + l.face_off);
        std::vector<Prim> prims; c.primitives(&prims);
        CHECK(prims.size() > 20);
        int lit = 0; for (const Prim& p : prims) if (p.kind == kFaceDisc && p.lit > 0.5f) ++lit;
        CHECK(lit == 1);
        // a user scale change keeps everything on screen
        c.set_view(W, H, 1.4f); const Layout big = c.layout();
        CHECK(big.stick_cx - big.stick_r >= 0 && big.face_cx + big.face_off + big.face_r <= W);
        CHECK(!c.any_touch());   // a layout change cancels the touches in progress
    }
    std::puts("controles tactiles: distribucion, multitoque, stick, cruceta, botones y primitivas OK");
    return 0;
}
