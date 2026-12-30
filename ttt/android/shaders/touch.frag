#version 450
// Touch controls overlay (port of touch_overlay_gl.cpp kFs): shape SDFs, one quad per primitive.
layout(location = 0) in vec2 p;
layout(push_constant) uniform PC { vec4 rect; vec4 color; vec2 view; float lit; float param; int kind; } pc;
layout(location = 0) out vec4 o;
float seg(vec2 q, vec2 a, vec2 b) { vec2 pa = q - a, ba = b - a; float h = clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0); return length(pa - ba * h); }
float stroke(float d, float w) { float aa = fwidth(d) + 0.002; return 1.0 - smoothstep(w - aa, w + aa, d); }
float fill(float d) { float aa = fwidth(d) + 0.002; return 1.0 - smoothstep(-aa, aa, d); }
float rbox(vec2 q, vec2 h, float r) { vec2 d = abs(q) - h + r; return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - r; }
void main() {
  vec3 col = pc.color.rgb; float a = 0.0;
  float lit = pc.lit;
  if (pc.kind == 0) { float d = length(p) - 1.0; a = fill(d) * 0.16 + stroke(abs(d + 0.03), 0.035) * 0.8; }
  else if (pc.kind == 1) { float d = length(p) - 1.0; a = fill(d) * (0.35 + 0.35 * lit) + stroke(abs(d + 0.05), 0.07) * 0.6; }
  else if (pc.kind == 2) { float d = min(rbox(p, vec2(1.0, 0.36), 0.2), rbox(p, vec2(0.36, 1.0), 0.2)); a = fill(d) * 0.18 + stroke(abs(d + 0.03), 0.04) * 0.7; }
  else if (pc.kind == 3) {
    vec2 q = p; if (pc.param > 0.5 && pc.param < 1.5) q = vec2(p.y, -p.x); else if (pc.param > 1.5 && pc.param < 2.5) q = vec2(p.x, -p.y); else if (pc.param > 2.5) q = vec2(-p.y, p.x);
    float d = max(max(-q.y - 0.8, abs(q.x) * 0.9 + q.y * 0.6 - 0.45), -1.0); a = fill(d) * (0.35 + 0.55 * lit); }
  else if (pc.kind == 4) { float d = length(p) - 1.0; a = fill(d) * (0.22 + 0.5 * lit) + stroke(abs(d + 0.04), 0.06) * 0.75; }
  else if (pc.kind == 5) { float d = min(seg(p, vec2(0.0, -0.55), vec2(0.5, 0.35)), min(seg(p, vec2(0.5, 0.35), vec2(-0.5, 0.35)), seg(p, vec2(-0.5, 0.35), vec2(0.0, -0.55)))); a = stroke(d, 0.085) * 0.95; }
  else if (pc.kind == 6) { a = stroke(abs(length(p) - 0.5), 0.085) * 0.95; }
  else if (pc.kind == 7) { float d = min(seg(p, vec2(-0.45, -0.45), vec2(0.45, 0.45)), seg(p, vec2(-0.45, 0.45), vec2(0.45, -0.45))); a = stroke(d, 0.095) * 0.95; }
  else if (pc.kind == 8) { a = stroke(abs(max(abs(p.x), abs(p.y)) - 0.46), 0.085) * 0.95; }
  else if (pc.kind == 9) { float d = rbox(p, vec2(1.0, 1.0), 0.45); a = fill(d) * (0.2 + 0.45 * lit) + stroke(abs(d + 0.05), 0.07) * 0.7; }
  else if (pc.kind == 10) { float d = min(seg(p, vec2(-0.5, -0.8), vec2(-0.5, 0.8)), seg(p, vec2(-0.5, 0.8), vec2(0.6, 0.8))); a = stroke(d, 0.17) * 0.95; }
  else if (pc.kind == 11) { float d = min(min(seg(p, vec2(-0.5, -0.8), vec2(-0.5, 0.8)), seg(p, vec2(-0.5, -0.8), vec2(0.3, -0.8))), min(seg(p, vec2(0.3, -0.8), vec2(0.55, -0.45)), min(seg(p, vec2(0.55, -0.45), vec2(0.3, -0.05)), min(seg(p, vec2(0.3, -0.05), vec2(-0.5, -0.05)), seg(p, vec2(0.0, -0.05), vec2(0.6, 0.8)))))); a = stroke(d, 0.15) * 0.95; }
  else if (pc.kind == 12) { float d = rbox(p, vec2(1.0, 1.0), 0.95); a = fill(d) * (0.22 + 0.5 * lit) + stroke(abs(d + 0.05), 0.07) * 0.7; }
  else if (pc.kind == 13) { float d = max(max(-p.x - 0.5, p.x * 0.9 + p.y * 0.5 - 0.5), p.x * 0.9 - p.y * 0.5 - 0.5); a = fill(d) * 0.9; }
  else if (pc.kind == 14) { float d = min(seg(p, vec2(-0.7, -0.35), vec2(0.7, -0.35)), seg(p, vec2(-0.7, 0.35), vec2(0.7, 0.35))); a = stroke(d, 0.17) * 0.9; }
  col = mix(col, vec3(1.0), 0.25 * lit);
  o = vec4(col, a * pc.color.a);
  if (o.a < 0.003) discard;
}
