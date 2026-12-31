#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 2, binding = 0) uniform sampler2D tex;
layout(set = 3, binding = 0) uniform Params {
    uvec4 con0; uvec4 con1; uvec4 con2; uvec4 con3;
    uvec4 rcas;
    uvec4 control; // x: 0=EASU, 1=RCAS; y/z: output width/height
} u;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
#define A_GPU 1
#define A_GLSL 1
#include "fsr1/ffx_a.h"
/* Vulkan's framebuffer/texture Y axis grows downward. AMD EASU's gather
   callbacks are laid out for the opposite vertical orientation, so reverse
   the four gathered lanes without changing the GL shader or EASU constants. */
AF4 FsrEasuRF(AF2 p) { return textureGather(tex, p, 0).wzyx; }
AF4 FsrEasuGF(AF2 p) { return textureGather(tex, p, 1).wzyx; }
AF4 FsrEasuBF(AF2 p) { return textureGather(tex, p, 2).wzyx; }
AF4 FsrRcasLoadF(ASU2 p) {
    ivec2 size = ivec2(u.control.yz);
    return texelFetch(tex, clamp(p, ivec2(0), size - ivec2(1)), 0);
}
void FsrRcasInputF(inout AF1 r, inout AF1 g, inout AF1 b) {}
#define FSR_EASU_F 1
#define FSR_RCAS_F 1
#include "fsr1/ffx_fsr1.h"
void main() {
    uvec2 size = u.control.yz;
    /* Derive the output pixel from the same interpolated full-screen UVs used by
       the working Vulkan post pass. This avoids backend-specific gl_FragCoord origin
       and viewport conventions leaking into FSR's integer pixel coordinates. */
    uvec2 ip = min(uvec2(vUv * vec2(size)), size - uvec2(1));
    if (u.control.x == 0u) {
        AF3 colour;
        FsrEasuF(colour, ip, u.con0, u.con1, u.con2, u.con3);
        outColor = vec4(colour, 1.0);
    } else {
        AF1 r, g, b;
        FsrRcasF(r, g, b, ip, u.rcas);
        outColor = vec4(r, g, b, 1.0);
    }
}
