#include <math.h>
#include "gs_input_stick.h"

static int stick_range(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static unsigned char game_byte(double v) {
    double a = fabs(v) * 77.5;
    int k;

    if (a < 0.25) { /* (nearer to nothing than to the first step, 0.5) */
        return 0x80;
    }
    k = stick_range((int)a, 0, 77); /* the steps are at k + 0.5 */
    return (unsigned char)(v > 0.0 ? 178 + k : 77 - k);
}

void PortInput_StickBytes(int deadzone, int x, int y, unsigned char *bx, unsigned char *by) {
    double fx = x < -32767 ? -1.0 : x / 32767.0, fy = y < -32767 ? -1.0 : y / 32767.0;
    double m = sqrt(fx * fx + fy * fy), d = deadzone / 100.0, out;

    if (deadzone < 0) {
        *bx = (unsigned char)((x + 32768) >> 8);
        *by = (unsigned char)((y + 32768) >> 8);
        return;
    }
    if (m <= d || m <= 0.0) {
        *bx = *by = 0x80;
        return;
    }
    out = ((m > 1.0 ? 1.0 : m) - d) / (1.0 - d);
    *bx = game_byte(fx / m * out);
    *by = game_byte(fy / m * out);
}

/* What the game makes of a stick's two bytes: Pad_StickToFloat and Pad_Update's steps (src/sys/pad.c), done again
   here in the same single-precision arithmetic. (The game's own function cannot be called from this side: its
   floats are not passed as the host's are. BT3_STICK_TEST prints this beside what the game itself then has.) */
static float game_axis(unsigned char raw) {
    float value = (float)raw - 127.5f;

    if (0.0f < value) {
        value -= 50.0f;
        if (value < 0.0f) {
            value = 0.0f;
        }
    } else {
        value += 50.0f;
        if (0.0f < value) {
            value = 0.0f;
        }
    }
    return value / (127.5f - 50.0f);
}

void PortInput_GameStick(const unsigned char b[2], float out[2], int *dir) {
    float len;

    out[0] = game_axis(b[0]);
    out[1] = game_axis(b[1]);
    len = out[0] * out[0] + out[1] * out[1];
    if (len > 1.0f) {
        len = 1.0f / sqrtf(len);
        out[0] *= len;
        out[1] *= len;
    }
    if (fabsf(out[0]) > fabsf(out[1])) {
        *dir = out[0] > 0.5f ? 4 : out[0] < -0.5f ? 3 : 0;
    } else {
        *dir = out[1] > 0.5f ? 2 : out[1] < -0.5f ? 1 : 0;
    }
}

