#version 450
// Vertex program 4 of the game (402 instructions; the stage and other static geometry), as a shader.
// What the original does per vertex of a strip (its main loop, instructions 46..66 of the disassembly):
//   screen = M * position, divided by w, to 12.4 fixed point; colour = the vertex colour as integers;
//   texture coordinates (s, t, 1) times 1/w.
// Three quarters of the program is a triangle clipper for strips that cross the edge of the guard volume: it
// rebuilds such triangles as fans. The GPU clips by itself, so none of that is needed here (and the interpreter's
// run of that clipper drew wrong triangles across the screen when the camera was close to a cliff).
// The uniform block is the one of vu0.vert; only `screen` and `misc` are used.
layout(location = 0) in vec4 inPos;
layout(location = 1) in vec4 inColor; // 0..255 as floats
layout(location = 2) in vec4 inSt;
layout(location = 3) in uint inUniformIndex; // per-draw selector, supplied as an instance-rate attribute
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vStq;
layout(location = 2) out vec4 vFogColor;
layout(location = 3) out vec4 vFogParams;
layout(location = 4) out vec3 vWorldPos;
layout(location = 5) out vec3 vWorldNormal;
layout(location = 6) out vec3 vSunDirection;
layout(location = 7) out vec4 vSunColor;
layout(location = 8) flat out int vShadowPass;
struct U {
    mat4 boneA, boneB;
    vec4 pivotA, pivotB;
    mat4 screen;         // VU memory 0..3
    vec4 light;
    vec4 color0, color1;
    vec4 misc;           // x, y: XYOFFSET in pixels, z: depth maximum
    vec4 light2;
    vec4 target;         // x: GS pixels per texel of the target (gs_draw.c target_lowres; 0 = 1)
    vec4 environment;   // rgb: ambient multiplier; w: enabled
    vec4 fogColor;       // rgb: scene fog colour
    vec4 fogRange;       // x/y: view-depth start/end; z: density; w: enabled
    vec4 sunColor;       // rgb: directional sunlight colour; w: enabled
    vec4 sunDirection;   // xyz: normalized direction from surface toward light
};
layout(set = 0, binding = 0, std430) readonly buffer VuUniformBuffer { U uniforms[]; };
void main() {
    U u = uniforms[inUniformIndex];
    vShadowPass = 0;
    vec4 s = u.screen * inPos;
    float tx = u.target.x > 0.0 ? 512.0 * u.target.x : 512.0; // (a work buffer at the PS2's resolution: its corner)
    // portrait part of a main frame buffer (gs_draw.h GS_PORTRAIT_*): u.target.yz = the x, y scale of the picture in the target; 0 = off
    float px = u.target.y > 0.0 ? u.target.y : 1.0, py = u.target.z > 0.0 ? u.target.z : 1.0;
    gl_Position = vec4((s.x - u.misc.x * s.w) * px / tx - s.w, s.w - (s.y - u.misc.y * s.w) * py / tx, s.z / abs(u.misc.z), s.w);
    // The vertex program hands the GS a whole-number depth (it converts s.z / s.w to an integer), and the GS
    // compares whole numbers at every pixel (gs.frag). Here: that whole number plus a half, so that what is
    // interpolated between vertices never sits on the edge between two whole numbers.
    if (s.w > 0.0 && u.misc.z > 0.0) gl_Position.z = (floor(s.z / s.w) + 0.5) / u.misc.z * s.w; // (misc.z < 0: BT3_DEPTH_FRAC, depth with its fractions as before)
    vColor = clamp(floor(inColor), 0.0, 255.0) / 255.0;
    if (u.environment.w > 0.5) vColor.rgb *= u.environment.rgb;
    vStq = vec3(inSt.xy, 1.0);
    vFogColor = u.fogColor;
    vFogParams = vec4(u.fogRange.xyz, u.fogRange.w * u.environment.w);
    vWorldPos = inPos.xyz;
    vWorldNormal = vec3(0.0);
    vSunDirection = u.sunDirection.xyz;
    vSunColor = vec4(u.sunColor.rgb, u.sunColor.w);
}
