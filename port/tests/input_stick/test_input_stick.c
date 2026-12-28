#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "gs_input_stick.h"

static float magnitude(const float v[2]) {
    return sqrtf(v[0] * v[0] + v[1] * v[1]);
}

static void convert(int deadzone, int x, int y, float out[2], int *dir,
                    unsigned char bytes[2]) {
    PortInput_StickBytes(deadzone, x, y, &bytes[0], &bytes[1]);
    PortInput_GameStick(bytes, out, dir);
}

int main(void) {
    unsigned char bytes[2];
    float out[2];
    int dir;

    /* At rest and exactly on the circular deadzone boundary, output is neutral. */
    convert(25, 0, 0, out, &dir, bytes);
    assert(bytes[0] == 0x80 && bytes[1] == 0x80);
    assert(fabsf(out[0]) < 0.001f && fabsf(out[1]) < 0.001f);

    convert(25, 8192, 0, out, &dir, bytes); /* 25%: deadzone edge */
    assert(bytes[0] == 0x80 && bytes[1] == 0x80);
    assert(magnitude(out) < 0.001f);

    /* Partial deflection must survive the deadzone; this catches a deadzone
       accidentally widened so far that the useful stick range disappears. */
    convert(25, 16384, 0, out, &dir, bytes); /* 50% raw -> about 33% output */
    assert(out[0] > 0.25f && out[0] < 0.42f);
    assert(fabsf(out[1]) < 0.001f);
    assert(dir == 0);

    /* Output grows monotonically between partial and full deflection. */
    {
        float partial = magnitude(out);
        convert(25, 24575, 0, out, &dir, bytes);
        assert(magnitude(out) > partial + 0.20f);
        assert(out[0] > 0.65f && out[0] < 0.82f);
        convert(25, 32767, 0, out, &dir, bytes);
        assert(out[0] > 0.98f && out[0] <= 1.0f);
    }

    /* Radial response preserves direction for diagonals and caps the corner. */
    convert(25, 16384, 16384, out, &dir, bytes);
    assert(out[0] > 0.35f && out[1] > 0.35f);
    assert(fabsf(out[0] - out[1]) < 0.02f);
    convert(25, 32767, 32767, out, &dir, bytes);
    assert(magnitude(out) > 0.98f && magnitude(out) <= 1.001f);

    /* Negative direction is symmetric with positive direction. */
    convert(25, -16384, 0, out, &dir, bytes);
    assert(out[0] < -0.25f && out[0] > -0.42f);
    assert(fabsf(out[1]) < 0.001f);

    /* Original mode must keep passing the raw controller bytes through. */
    PortInput_StickBytes(-1, 0, 0, &bytes[0], &bytes[1]);
    assert(bytes[0] == 0x80 && bytes[1] == 0x80);
    PortInput_StickBytes(-1, 32767, -32768, &bytes[0], &bytes[1]);
    assert(bytes[0] == 0xff && bytes[1] == 0x00);

    puts("input stick tests: ok");
    return 0;
}
