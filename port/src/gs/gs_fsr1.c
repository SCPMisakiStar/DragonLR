#define A_CPU 1
#define A_GCC 1
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "fsr1/ffx_a.h"
#include "fsr1/ffx_fsr1.h"

/* AMD FidelityFX FSR 1 CPU-side constant setup, shared by both renderers. */
void GsFsr1_Constants(float viewportW, float viewportH,
                      float inputW, float inputH,
                      float outputW, float outputH,
                      float sharpness,
                      uint32_t easu[16], uint32_t rcas[4]) {
    uint32_t c0[4], c1[4], c2[4], c3[4], cr[4];
    FsrEasuCon(c0, c1, c2, c3, viewportW, viewportH,
               inputW, inputH, outputW, outputH);
    FsrRcasCon(cr, sharpness);
    memcpy(easu, c0, 16); memcpy(easu + 4, c1, 16);
    memcpy(easu + 8, c2, 16); memcpy(easu + 12, c3, 16);
    memcpy(rcas, cr, 16);
}
