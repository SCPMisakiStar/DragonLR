#include "touch_overlay_gl.h"

#include <GLES3/gl3.h>

namespace {
const char* kVs =
    "#version 300 es\n"
    "uniform vec2 u_view;\n"
    "uniform vec4 u_rect;\n"      // centre x,y and half size x,y in pixels
    "out vec2 p;\n"
    "void main() {\n"
    "  vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1)) * 2.0 - 1.0;\n"
    "  p = c;\n"
    "  vec2 px = u_rect.xy + c * u_rect.zw;\n"
    "  gl_Position = vec4(px.x / u_view.x * 2.0 - 1.0, 1.0 - px.y / u_view.y * 2.0, 0.0, 1.0);\n"
    "}\n";

// kinds follow ttt_touch::PrimKind
const char* kFs =
    "#version 300 es\n"
    "precision mediump float;\n"
    "in vec2 p;\n"
    "uniform int u_kind;\n"
    "uniform vec4 u_color;\n"      // rgb tint, a = global opacity
    "uniform float u_lit;\n"
    "uniform float u_param;\n"
    "out vec4 o;\n"
    "float seg(vec2 q, vec2 a, vec2 b) { vec2 pa = q - a, ba = b - a; float h = clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0); return length(pa - ba * h); }\n"
    "float stroke(float d, float w) { float aa = fwidth(d) + 0.002; return 1.0 - smoothstep(w - aa, w + aa, d); }\n"
    "float fill(float d) { float aa = fwidth(d) + 0.002; return 1.0 - smoothstep(-aa, aa, d); }\n"
    "float rbox(vec2 q, vec2 h, float r) { vec2 d = abs(q) - h + r; return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - r; }\n"
    "void main() {\n"
    "  vec3 col = u_color.rgb; float a = 0.0;\n"
    "  float lit = u_lit;\n"
    "  if (u_kind == 0) { float d = length(p) - 1.0; a = fill(d) * 0.16 + stroke(abs(d + 0.03), 0.035) * 0.8; }\n"                  // stick base
    "  else if (u_kind == 1) { float d = length(p) - 1.0; a = fill(d) * (0.35 + 0.35 * lit) + stroke(abs(d + 0.05), 0.07) * 0.6; }\n"   // knob
    "  else if (u_kind == 2) { float d = min(rbox(p, vec2(1.0, 0.36), 0.2), rbox(p, vec2(0.36, 1.0), 0.2)); a = fill(d) * 0.18 + stroke(abs(d + 0.03), 0.04) * 0.7; }\n" // dpad base
    "  else if (u_kind == 3) {\n"                                                                                                  // dpad arrow
    "    vec2 q = p; if (u_param > 0.5 && u_param < 1.5) q = vec2(p.y, -p.x); else if (u_param > 1.5 && u_param < 2.5) q = vec2(p.x, -p.y); else if (u_param > 2.5) q = vec2(-p.y, p.x);\n"
    "    float d = max(max(-q.y - 0.8, abs(q.x) * 0.9 + q.y * 0.6 - 0.45), -1.0); a = fill(d) * (0.35 + 0.55 * lit); }\n"
    "  else if (u_kind == 4) { float d = length(p) - 1.0; a = fill(d) * (0.22 + 0.5 * lit) + stroke(abs(d + 0.04), 0.06) * 0.75; }\n"       // face disc
    "  else if (u_kind == 5) { float d = min(seg(p, vec2(0.0, -0.55), vec2(0.5, 0.35)), min(seg(p, vec2(0.5, 0.35), vec2(-0.5, 0.35)), seg(p, vec2(-0.5, 0.35), vec2(0.0, -0.55)))); a = stroke(d, 0.085) * 0.95; }\n"
    "  else if (u_kind == 6) { a = stroke(abs(length(p) - 0.5), 0.085) * 0.95; }\n"
    "  else if (u_kind == 7) { float d = min(seg(p, vec2(-0.45, -0.45), vec2(0.45, 0.45)), seg(p, vec2(-0.45, 0.45), vec2(0.45, -0.45))); a = stroke(d, 0.095) * 0.95; }\n"
    "  else if (u_kind == 8) { a = stroke(abs(max(abs(p.x), abs(p.y)) - 0.46), 0.085) * 0.95; }\n"
    "  else if (u_kind == 9) { float d = rbox(p, vec2(1.0, 1.0), 0.45); a = fill(d) * (0.2 + 0.45 * lit) + stroke(abs(d + 0.05), 0.07) * 0.7; }\n"   // shoulder
    "  else if (u_kind == 10) { float d = min(seg(p, vec2(-0.5, -0.8), vec2(-0.5, 0.8)), seg(p, vec2(-0.5, 0.8), vec2(0.6, 0.8))); a = stroke(d, 0.17) * 0.95; }\n" // L
    "  else if (u_kind == 11) { float d = min(min(seg(p, vec2(-0.5, -0.8), vec2(-0.5, 0.8)), seg(p, vec2(-0.5, -0.8), vec2(0.3, -0.8))), min(seg(p, vec2(0.3, -0.8), vec2(0.55, -0.45)), min(seg(p, vec2(0.55, -0.45), vec2(0.3, -0.05)), min(seg(p, vec2(0.3, -0.05), vec2(-0.5, -0.05)), seg(p, vec2(0.0, -0.05), vec2(0.6, 0.8)))))); a = stroke(d, 0.15) * 0.95; }\n" // R
    "  else if (u_kind == 12) { float d = rbox(p, vec2(1.0, 1.0), 0.95); a = fill(d) * (0.22 + 0.5 * lit) + stroke(abs(d + 0.05), 0.07) * 0.7; }\n"       // pill
    "  else if (u_kind == 13) { float d = max(max(-p.x - 0.5, p.x * 0.9 + p.y * 0.5 - 0.5), p.x * 0.9 - p.y * 0.5 - 0.5); a = fill(d) * 0.9; }\n"           // start
    "  else if (u_kind == 14) { float d = min(seg(p, vec2(-0.7, -0.35), vec2(0.7, -0.35)), seg(p, vec2(-0.7, 0.35), vec2(0.7, 0.35))); a = stroke(d, 0.17) * 0.9; }\n" // select
    "  col = mix(col, vec3(1.0), 0.25 * lit);\n"
    "  o = vec4(col, a * u_color.a);\n"
    "  if (o.a < 0.003) discard;\n"
    "}\n";

GLuint compile(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    if (!s) return 0;
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = GL_FALSE;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { glDeleteShader(s); return 0; }
    return s;
}
}  // namespace

bool ttt_touch_overlay_init(TttTouchOverlayGl* o) {
    if (!o) return false;
    ttt_touch_overlay_destroy(o);
    const GLuint vs = compile(GL_VERTEX_SHADER, kVs), fs = compile(GL_FRAGMENT_SHADER, kFs);
    if (!vs || !fs) { if (vs) glDeleteShader(vs); if (fs) glDeleteShader(fs); return false; }
    o->program = glCreateProgram();
    glAttachShader(o->program, vs); glAttachShader(o->program, fs);
    glLinkProgram(o->program);
    glDeleteShader(vs); glDeleteShader(fs);
    GLint linked = GL_FALSE;
    glGetProgramiv(o->program, GL_LINK_STATUS, &linked);
    if (!linked) { ttt_touch_overlay_destroy(o); return false; }
    o->u_view = glGetUniformLocation(o->program, "u_view");
    o->u_rect = glGetUniformLocation(o->program, "u_rect");
    o->u_kind = glGetUniformLocation(o->program, "u_kind");
    o->u_color = glGetUniformLocation(o->program, "u_color");
    o->u_lit = glGetUniformLocation(o->program, "u_lit");
    o->u_param = glGetUniformLocation(o->program, "u_param");
    glGenVertexArrays(1, &o->vao);
    return o->vao != 0;
}

void ttt_touch_overlay_draw(const TttTouchOverlayGl* o, const std::vector<ttt_touch::Prim>& prims,
                            int vw, int vh, float opacity) {
    if (!o || !o->program || !o->vao || vw <= 0 || vh <= 0 || opacity <= 0.0f) return;
    glViewport(0, 0, vw, vh);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(o->program);
    glBindVertexArray(o->vao);
    glUniform2f(o->u_view, (float)vw, (float)vh);
    for (const ttt_touch::Prim& p : prims) {
        const uint32_t t = p.tint ? p.tint : 0xFFFFFFu;
        glUniform4f(o->u_rect, p.cx, p.cy, p.rx, p.ry);
        glUniform1i(o->u_kind, (int)p.kind);
        glUniform4f(o->u_color, ((t >> 16) & 255) / 255.0f, ((t >> 8) & 255) / 255.0f, (t & 255) / 255.0f, opacity);
        glUniform1f(o->u_lit, p.lit);
        glUniform1f(o->u_param, p.param);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glDisable(GL_BLEND);
}

void ttt_touch_overlay_destroy(TttTouchOverlayGl* o) {
    if (!o) return;
    if (o->vao) glDeleteVertexArrays(1, &o->vao);
    if (o->program) glDeleteProgram(o->program);
    o->vao = o->program = 0;
    o->u_view = o->u_rect = o->u_kind = o->u_color = o->u_lit = o->u_param = -1;
}
