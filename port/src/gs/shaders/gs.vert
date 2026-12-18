#version 450
// GS primitive, vertex stage: frame-buffer pixels to clip space. x, y arrive in GS pixels (0..1024 covers the
// whole render target), z already scaled to 0..1.
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec3 inStq;
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vStq;
layout(location = 2) out vec4 vFogColor;
layout(location = 3) out vec4 vFogParams;
layout(location = 4) out vec3 vWorldPos;
layout(location = 5) out vec3 vWorldNormal;
layout(location = 6) out vec3 vSunDirection;
layout(location = 7) out vec4 vSunColor;
layout(location = 8) flat out int vShadowPass; // (gs.frag reads it: a stage input nothing writes fails to link on some drivers)
void main() {
    // z is clamped to the depth range here, as depth clamping would do: the 2D pieces of the menus and the text carry
    // depth values past the buffer's largest (the pause menu's 0x0ffffff0 against a 24-bit buffer is 16 times it), and
    // without the clamp (a GPU that has no depth clamping) the clip volume cuts the whole piece away: invisible menus.
    gl_Position = vec4(inPos.x / 512.0 - 1.0, 1.0 - inPos.y / 512.0, clamp(inPos.z, 0.0, 1.0), 1.0); // SDL GPU: +Y is up in clip space
    vColor = inColor;
    vStq = inStq;
    vFogColor = vec4(0.0);
    vFogParams = vec4(0.0);
    vWorldPos = vec3(0.0);
    vWorldNormal = vec3(0.0);
    vSunDirection = vec3(0.0);
    vSunColor = vec4(0.0);
    vShadowPass = 0;
}
