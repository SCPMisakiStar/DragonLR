#version 450
// FXAA 1.0 post-process pass. Input is the resolved game framebuffer; the UI is drawn afterwards.
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 outColor;
layout(set = 1, binding = 0) uniform Params {
    vec2 invResolution;
    vec2 uvScale;
} u;

float luma(vec3 rgb) {
    return dot(rgb, vec3(0.299, 0.587, 0.114));
}

void main() {
    vec2 uv = vUv * u.uvScale;
    vec3 rgbM = texture(tex, uv).rgb;
    vec3 rgbN = texture(tex, uv + vec2(0.0, -u.invResolution.y)).rgb;
    vec3 rgbS = texture(tex, uv + vec2(0.0,  u.invResolution.y)).rgb;
    vec3 rgbW = texture(tex, uv + vec2(-u.invResolution.x, 0.0)).rgb;
    vec3 rgbE = texture(tex, uv + vec2( u.invResolution.x, 0.0)).rgb;

    float lumaM = luma(rgbM);
    float lumaN = luma(rgbN);
    float lumaS = luma(rgbS);
    float lumaW = luma(rgbW);
    float lumaE = luma(rgbE);
    float lumaMin = min(lumaM, min(min(lumaN, lumaS), min(lumaW, lumaE)));
    float lumaMax = max(lumaM, max(max(lumaN, lumaS), max(lumaW, lumaE)));
    float range = lumaMax - lumaMin;

    // Skip flat areas. The relative threshold keeps the filter stable across dark and bright scenes.
    if (range < max(0.0312, lumaMax * 0.125)) {
        outColor = vec4(rgbM, 1.0);
        return;
    }

    float lumaNW = luma(texture(tex, uv + vec2(-u.invResolution.x, -u.invResolution.y)).rgb);
    float lumaNE = luma(texture(tex, uv + vec2( u.invResolution.x, -u.invResolution.y)).rgb);
    float lumaSW = luma(texture(tex, uv + vec2(-u.invResolution.x,  u.invResolution.y)).rgb);
    float lumaSE = luma(texture(tex, uv + vec2( u.invResolution.x,  u.invResolution.y)).rgb);

    float edgeH = abs(-2.0 * lumaW + lumaNW + lumaSW)
                + 2.0 * abs(-2.0 * lumaM + lumaN + lumaS)
                + abs(-2.0 * lumaE + lumaNE + lumaSE);
    float edgeV = abs(-2.0 * lumaN + lumaNW + lumaNE)
                + 2.0 * abs(-2.0 * lumaM + lumaW + lumaE)
                + abs(-2.0 * lumaS + lumaSW + lumaSE);

    bool horizontal = edgeH >= edgeV;
    float luma1 = horizontal ? lumaN : lumaW;
    float luma2 = horizontal ? lumaS : lumaE;
    float gradient1 = abs(luma1 - lumaM);
    float gradient2 = abs(luma2 - lumaM);
    bool firstSide = gradient1 >= gradient2;
    float gradient = max(gradient1, gradient2);
    float localAverage = 0.5 * (lumaM + (firstSide ? luma1 : luma2));

    vec2 normal = horizontal ? vec2(0.0, u.invResolution.y) : vec2(u.invResolution.x, 0.0);
    if (firstSide) normal = -normal;
    vec2 tangent = horizontal ? vec2(u.invResolution.x, 0.0) : vec2(0.0, u.invResolution.y);
    vec2 uvEdge = uv + normal * 0.5;
    float stepLength = 1.0;
    float lumaA = 0.0;
    float lumaB = 0.0;
    bool doneA = false;
    bool doneB = false;

    for (int i = 0; i < 8; ++i) {
        if (!doneA) {
            lumaA = luma(texture(tex, uvEdge - tangent * stepLength).rgb) - localAverage;
            doneA = abs(lumaA) >= gradient * 0.25;
        }
        if (!doneB) {
            lumaB = luma(texture(tex, uvEdge + tangent * stepLength).rgb) - localAverage;
            doneB = abs(lumaB) >= gradient * 0.25;
        }
        if (doneA && doneB) break;
        stepLength *= 2.0;
    }

    float distanceA = horizontal ? abs(uv.x - (uvEdge.x - tangent.x * stepLength))
                                 : abs(uv.y - (uvEdge.y - tangent.y * stepLength));
    float distanceB = horizontal ? abs((uvEdge.x + tangent.x * stepLength) - uv.x)
                                 : abs((uvEdge.y + tangent.y * stepLength) - uv.y);
    bool useA = distanceA < distanceB;
    float nearestLuma = useA ? lumaA : lumaB;
    float shortest = min(distanceA, distanceB);
    float pixelSpan = horizontal ? u.invResolution.x : u.invResolution.y;
    float edgeOffset = 0.5 - shortest / max(distanceA + distanceB, 0.000001);
    bool centerIsDark = (lumaM - localAverage) < 0.0;
    bool goodSpan = ((nearestLuma < 0.0) != centerIsDark);
    float subpixel = clamp(abs((lumaN + lumaS + lumaW + lumaE) * 0.25 - lumaM) / max(range, 0.0001), 0.0, 1.0);
    subpixel = subpixel * subpixel * (3.0 - 2.0 * subpixel);
    float blend = goodSpan ? max(edgeOffset, subpixel * 0.5) : subpixel * 0.25;
    vec2 finalUv = uv + (horizontal ? vec2(0.0, normal.y * blend) : vec2(normal.x * blend, 0.0));
    outColor = vec4(texture(tex, finalUv).rgb, 1.0);
}
