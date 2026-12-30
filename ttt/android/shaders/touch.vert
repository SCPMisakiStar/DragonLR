#version 450
layout(push_constant) uniform PC { vec4 rect; vec4 color; vec2 view; float lit; float param; int kind; } pc;
layout(location = 0) out vec2 p;
void main() {
  vec2 c = vec2(float(gl_VertexIndex & 1), float((gl_VertexIndex >> 1) & 1)) * 2.0 - 1.0;
  p = c;
  vec2 px = pc.rect.xy + c * pc.rect.zw;
  gl_Position = vec4(px.x / pc.view.x * 2.0 - 1.0, px.y / pc.view.y * 2.0 - 1.0, 0.0, 1.0);
}
