#include "gles_presenter.h"

#include <GLES3/gl3.h>

#include <cstdlib>
#include <cstring>

namespace {
static const char* kVertexShader =
    "#version 300 es\n"
    "out vec2 uv;\n"
    "void main() {\n"
    "  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "  uv = vec2(p.x, 1.0 - p.y);\n"
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char* kFragmentShader =
    "#version 300 es\n"
    "precision mediump float;\n"
    "in vec2 uv;\n"
    "uniform sampler2D frame_texture;\n"
    "out vec4 color;\n"
    "void main() { color = texture(frame_texture, uv); }\n";

static GLuint compile_shader(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    if (!shader) return 0;
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) { glDeleteShader(shader); return 0; }
    return shader;
}
}

bool ttt_gles_presenter_init(TttGlesPresenter* p) {
    if (!p) return false;
    ttt_gles_presenter_destroy(p);
    const GLuint vs = compile_shader(GL_VERTEX_SHADER, kVertexShader);
    const GLuint fs = compile_shader(GL_FRAGMENT_SHADER, kFragmentShader);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }
    p->program = glCreateProgram();
    glAttachShader(p->program, vs);
    glAttachShader(p->program, fs);
    glLinkProgram(p->program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint linked = GL_FALSE;
    glGetProgramiv(p->program, GL_LINK_STATUS, &linked);
    if (!linked) { ttt_gles_presenter_destroy(p); return false; }

    p->sampler_location = glGetUniformLocation(p->program, "frame_texture");
    glGenTextures(1, &p->texture);
    glBindTexture(GL_TEXTURE_2D, p->texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenVertexArrays(1, &p->vao);
    if (!p->texture || !p->vao || p->sampler_location < 0) {
        ttt_gles_presenter_destroy(p);
        return false;
    }
    return true;
}

bool ttt_gles_presenter_draw(TttGlesPresenter* p, const std::uint8_t* rgba,
                             int sw, int sh, int vw, int vh) {
    if (!p || !p->program || !p->texture || !p->vao || !rgba ||
        sw <= 0 || sh <= 0 || vw <= 0 || vh <= 0) return false;
    // scale_mode 1 (default) fills the whole surface; 0 keeps the PSP aspect ratio with bars.
    // Clear the full surface first so the bars (mode 0) are black.
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glViewport(0, 0, vw, vh);
    glClearColor(0.f, 0.f, 0.f, 1.f);
    glClear(GL_COLOR_BUFFER_BIT);

    int draw_width = vw;
    int draw_height = vh;
    if (p->scale_mode == 0) {
        const double source_aspect = static_cast<double>(sw) / static_cast<double>(sh);
        const double view_aspect = static_cast<double>(vw) / static_cast<double>(vh);
        if (view_aspect > source_aspect) {
            draw_width = static_cast<int>(static_cast<double>(vh) * source_aspect);
        } else {
            draw_height = static_cast<int>(static_cast<double>(vw) / source_aspect);
        }
    }
    if (draw_width <= 0 || draw_height <= 0) return false;
    glViewport((vw - draw_width) / 2, (vh - draw_height) / 2,
               draw_width, draw_height);
    glUseProgram(p->program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, p->texture);
    // Nearest keeps pixels crisp only when the scale is an integer; stretched to a phone screen it is not,
    // so filter linearly when the output is not a whole multiple of the source.
    const bool whole = (draw_width % sw == 0) && (draw_height % sh == 0);
    static int forced = -2;   // TTT_PRESENT_FILTER (launcher): "linear" / "nearest" force the filter, anything else keeps the rule above
    if (forced == -2) { const char* e = getenv("TTT_PRESENT_FILTER"); forced = e && !strcmp(e, "linear") ? 1 : e && !strcmp(e, "nearest") ? 0 : -1; }
    const int want_filter = forced >= 0 ? forced : (whole ? 0 : 1);
    if (p->filter_mode != want_filter) {
        const GLint f = want_filter ? GL_LINEAR : GL_NEAREST;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
        p->filter_mode = want_filter;
    }
    if (p->texture_width != sw || p->texture_height != sh) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sw, sh, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, rgba);
        p->texture_width = sw;
        p->texture_height = sh;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, sw, sh, GL_RGBA,
                        GL_UNSIGNED_BYTE, rgba);
    }
    glUniform1i(p->sampler_location, 0);
    glBindVertexArray(p->vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    return glGetError() == GL_NO_ERROR;
}

void ttt_gles_presenter_destroy(TttGlesPresenter* p) {
    if (!p) return;
    if (p->vao) glDeleteVertexArrays(1, &p->vao);
    if (p->texture) glDeleteTextures(1, &p->texture);
    if (p->program) glDeleteProgram(p->program);
    p->program = p->texture = p->vao = 0;
    p->texture_width = p->texture_height = 0;
    p->sampler_location = -1;
    p->filter_mode = -1;
}
