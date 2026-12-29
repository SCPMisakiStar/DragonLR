#version 450
// FXAA presentation pass. Keep the same FXAA 3.11-style edge search used by the
// proven OpenGL ES presenter so both backends produce the same result.
layout(set = 2, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
layout(set = 3, binding = 0) uniform Params {
    vec2 invResolution;
    vec2 uvScale;
} u;

float luma(vec3 c) {
    return dot(c, vec3(0.299, 0.587, 0.114));
}

void main() {
    vec2 uv = vUv * u.uvScale;
    vec3 rgbM = texture(tex, uv).rgb;
    vec3 rgbNW = texture(tex, uv + vec2(-1.0, -1.0) * u.invResolution).rgb;
    vec3 rgbNE = texture(tex, uv + vec2( 1.0, -1.0) * u.invResolution).rgb;
    vec3 rgbSW = texture(tex, uv + vec2(-1.0,  1.0) * u.invResolution).rgb;
    vec3 rgbSE = texture(tex, uv + vec2( 1.0,  1.0) * u.invResolution).rgb;

    float lM = luma(rgbM);
    float lNW = luma(rgbNW);
    float lNE = luma(rgbNE);
    float lSW = luma(rgbSW);
    float lSE = luma(rgbSE);
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));

    vec2 dir;
    dir.x = -((lNW + lNE) - (lSW + lSE));
    dir.y =  ((lNW + lSW) - (lNE + lSE));
    float reduce = max((lNW + lNE + lSW + lSE) * (0.25 * 0.125), 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcpDirMin, vec2(-8.0), vec2(8.0)) * u.invResolution;

    vec3 rgbA = 0.5 * (
        texture(tex, uv + dir * (1.0 / 3.0 - 0.5)).rgb +
        texture(tex, uv + dir * (2.0 / 3.0 - 0.5)).rgb
    );
    vec3 rgbB = rgbA * 0.5 + 0.25 * (
        texture(tex, uv + dir * -0.5).rgb +
        texture(tex, uv + dir * 0.5).rgb
    );
    float lB = luma(rgbB);
    vec3 result = (lB < lMin || lB > lMax) ? rgbA : rgbB;
    outColor = vec4(result, 1.0);
}
