/*
 * Graphics Synthesizer, OpenGL back end (OpenGL ES 3.1: SDL3 window + ES context).
 *
 * gs_draw.c records the frame (every primitive as a GsDraw, the vertices, the decoded textures) and installs
 * this file as the sGlBackend. It owns the GL objects (programs translated from the Vulkan GLSL at run time,
 * vertex buffers, textures, sampler objects, one framebuffer per GS frame-buffer address) and replays the list.
 *
 * Written from the ground up against the canonical OpenGL ES 3.1 patterns (learnopengl.com):
 *   - one VAO per vertex layout, configured once with the VBO bound;
 *   - a framebuffer per target: colour (GL_RGBA8) + aux (GL_R8) + depth/stencil (GL_DEPTH32F_STENCIL8), complete, and
 *     used through GL_FRAMEBUFFER;
 *   - depth/colour state set explicitly before every draw, exactly like a pipeline object would be.
 * The GL floor is OpenGL ES 3.1.
 */
#include <SDL3/SDL.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include "gs_internal.h"
#include "gs_draw.h"
#include "shaders.h"
#include "ui.h"

#define GS_VERBOSE_ENABLED 1

extern int Port_AspectMilli(void);

/* glReadPixels is synchronous here. Keep independent reusable CPU buffers for
   renderer-thread screenshots and target reads, which may be requested elsewhere. */
static uint8_t *sGlShotPixels, *sGlReadPixels;
static size_t sGlShotPixelsSize, sGlReadPixelsSize;
/* Framebuffer/movie conversion is synchronous in GL; reuse one renderer-thread buffer. */
static uint8_t *sGlFbPixels;
static size_t sGlFbPixelsSize;
/* Target readback can be requested outside the renderer thread. The Android
   trim runs on the renderer thread, so protect only this shared CPU buffer. */
static pthread_mutex_t sGlReadPixelsLock = PTHREAD_MUTEX_INITIALIZER;

/* Called on the renderer thread after the render queue is idle. Screenshot
   storage is renderer-thread-only; target-read storage has its own lock. */
void GsGl_AndroidTrimTransientMemory(void) {
    free(sGlShotPixels);
    sGlShotPixels = NULL;
    sGlShotPixelsSize = 0;
    free(sGlFbPixels);
    sGlFbPixels = NULL;
    sGlFbPixelsSize = 0;
    pthread_mutex_lock(&sGlReadPixelsLock);
    free(sGlReadPixels);
    sGlReadPixels = NULL;
    sGlReadPixelsSize = 0;
    pthread_mutex_unlock(&sGlReadPixelsLock);
}

static int gl_pixels_ensure(uint8_t **pixels, size_t *capacity, size_t required) {
    uint8_t *next;
    if (pixels == NULL || capacity == NULL || required == 0) return 0;
    if (*pixels != NULL && *capacity >= required) return 1;
    next = (uint8_t *)realloc(*pixels, required);
    if (next == NULL) return 0;
    *pixels = next;
    *capacity = required;
    return 1;
}

/* ---- OpenGL ES 3.1 entry points (loaded through SDL_GL_GetProcAddress) ------------------------------ */
typedef unsigned int GLenum; typedef unsigned int GLuint; typedef int GLint; typedef int GLsizei;
typedef unsigned char GLboolean; typedef char GLchar; typedef float GLfloat; typedef unsigned int GLbitfield;
typedef void GLvoid; typedef ptrdiff_t GLsizeiptr; typedef ptrdiff_t GLintptr; typedef unsigned char GLubyte;

#define GL_FUNCS(X) \
    X(glGetError, GLenum, (void), ()) \
    X(glEnable, void, (GLenum), (GLenum)) \
    X(glDisable, void, (GLenum), (GLenum)) \
    X(glViewport, void, (GLint, GLint, GLsizei, GLsizei), (GLint, GLint, GLsizei, GLsizei)) \
    X(glScissor, void, (GLint, GLint, GLsizei, GLsizei), (GLint, GLint, GLsizei, GLsizei)) \
    X(glClearColor, void, (GLfloat, GLfloat, GLfloat, GLfloat), (GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(glClear, void, (GLbitfield), (GLbitfield)) \
    X(glClearBufferfv, void, (GLenum, GLint, const GLfloat *), (GLenum, GLint, const GLfloat *)) \
    X(glGetString, const GLubyte *, (GLenum), (GLenum)) \
    X(glGetIntegerv, void, (GLenum, GLint *), (GLenum, GLint *)) \
    X(glFinish, void, (void), ()) \
    X(glPixelStorei, void, (GLenum, GLint), (GLenum, GLint)) \
    X(glBlendFuncSeparate, void, (GLenum, GLenum, GLenum, GLenum), (GLenum, GLenum, GLenum, GLenum)) \
    X(glBlendEquationSeparate, void, (GLenum, GLenum), (GLenum, GLenum)) \
    X(glBlendColor, void, (GLfloat, GLfloat, GLfloat, GLfloat), (GLfloat, GLfloat, GLfloat, GLfloat)) \
    X(glColorMask, void, (GLboolean, GLboolean, GLboolean, GLboolean), (GLboolean, GLboolean, GLboolean, GLboolean)) \
    X(glDepthFunc, void, (GLenum), (GLenum)) \
    X(glStencilFunc, void, (GLenum, GLint, GLuint), (GLenum, GLint, GLuint)) \
    X(glStencilOp, void, (GLenum, GLenum, GLenum), (GLenum, GLenum, GLenum)) \
    X(glStencilMask, void, (GLuint), (GLuint)) \
    X(glClearStencil, void, (GLint), (GLint)) \
    X(glDepthMask, void, (GLboolean), (GLboolean)) \
    X(glCreateShader, GLuint, (GLenum), (GLenum)) \
    X(glShaderSource, void, (GLuint, GLsizei, const GLchar *const *, const GLint *), (GLuint, GLsizei, const GLchar *const *, const GLint *)) \
    X(glCompileShader, void, (GLuint), (GLuint)) \
    X(glGetShaderiv, void, (GLuint, GLenum, GLint *), (GLuint, GLenum, GLint *)) \
    X(glGetShaderInfoLog, void, (GLuint, GLsizei, GLsizei *, GLchar *), (GLuint, GLsizei, GLsizei *, GLchar *)) \
    X(glDeleteShader, void, (GLuint), (GLuint)) \
    X(glCreateProgram, GLuint, (void), ()) \
    X(glAttachShader, void, (GLuint, GLuint), (GLuint, GLuint)) \
    X(glLinkProgram, void, (GLuint), (GLuint)) \
    X(glGetProgramiv, void, (GLuint, GLenum, GLint *), (GLuint, GLenum, GLint *)) \
    X(glGetProgramInfoLog, void, (GLuint, GLsizei, GLsizei *, GLchar *), (GLuint, GLsizei, GLsizei *, GLchar *)) \
    X(glUseProgram, void, (GLuint), (GLuint)) \
    X(glDeleteProgram, void, (GLuint), (GLuint)) \
    X(glGetUniformLocation, GLint, (GLuint, const GLchar *), (GLuint, const GLchar *)) \
    X(glUniform1i, void, (GLint, GLint), (GLint, GLint)) \
    X(glUniform2f, void, (GLint, GLfloat, GLfloat), (GLint, GLfloat, GLfloat)) \
    X(glGetUniformBlockIndex, GLuint, (GLuint, const GLchar *), (GLuint, const GLchar *)) \
    X(glUniformBlockBinding, void, (GLuint, GLuint, GLuint), (GLuint, GLuint, GLuint)) \
    X(glBindBufferBase, void, (GLenum, GLuint, GLuint), (GLenum, GLuint, GLuint)) \
    X(glGenBuffers, void, (GLsizei, GLuint *), (GLsizei, GLuint *)) \
    X(glBindBuffer, void, (GLenum, GLuint), (GLenum, GLuint)) \
    X(glBufferData, void, (GLenum, GLsizeiptr, const void *, GLenum), (GLenum, GLsizeiptr, const void *, GLenum)) \
    X(glBufferSubData, void, (GLenum, GLintptr, GLsizeiptr, const void *), (GLenum, GLintptr, GLsizeiptr, const void *)) \
    X(glGenVertexArrays, void, (GLsizei, GLuint *), (GLsizei, GLuint *)) \
    X(glBindVertexArray, void, (GLuint), (GLuint)) \
    X(glEnableVertexAttribArray, void, (GLuint), (GLuint)) \
    X(glVertexAttribPointer, void, (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *), (GLuint, GLint, GLenum, GLboolean, GLsizei, const void *)) \
    X(glDrawArrays, void, (GLenum, GLint, GLsizei), (GLenum, GLint, GLsizei)) \
    X(glDrawElements, void, (GLenum, GLsizei, GLenum, const void *), (GLenum, GLsizei, GLenum, const void *)) \
    X(glGenSamplers, void, (GLsizei, GLuint *), (GLsizei, GLuint *)) \
    X(glBindSampler, void, (GLuint, GLuint), (GLuint, GLuint)) \
    X(glSamplerParameteri, void, (GLuint, GLenum, GLint), (GLuint, GLenum, GLint)) \
    X(glGenTextures, void, (GLsizei, GLuint *), (GLsizei, GLuint *)) \
    X(glBindTexture, void, (GLenum, GLuint), (GLenum, GLuint)) \
    X(glActiveTexture, void, (GLenum), (GLenum)) \
    X(glTexImage2D, void, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *), (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) \
    X(glTexSubImage2D, void, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *), (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *)) \
    X(glCompressedTexImage2D, void, (GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *), (GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void *)) \
    X(glTexParameteri, void, (GLenum, GLenum, GLint), (GLenum, GLenum, GLint)) \
    X(glDeleteTextures, void, (GLsizei, const GLuint *), (GLsizei, const GLuint *)) \
    X(glGenFramebuffers, void, (GLsizei, GLuint *), (GLsizei, GLuint *)) \
    X(glBindFramebuffer, void, (GLenum, GLuint), (GLenum, GLuint)) \
    X(glFramebufferTexture2D, void, (GLenum, GLenum, GLenum, GLuint, GLint), (GLenum, GLenum, GLenum, GLuint, GLint)) \
    X(glCheckFramebufferStatus, GLenum, (GLenum), (GLenum)) \
    X(glDeleteFramebuffers, void, (GLsizei, const GLuint *), (GLsizei, const GLuint *)) \
    X(glDrawBuffers, void, (GLsizei, const GLenum *), (GLsizei, const GLenum *)) \
    X(glReadBuffer, void, (GLenum), (GLenum)) \
    X(glBlitFramebuffer, void, (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum), (GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)) \
    X(glReadPixels, void, (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *), (GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *))

#define GL_OPTIONAL_FUNCS(X) \
    X(glEnablei, void, (GLenum, GLuint), (GLenum, GLuint)) \
    X(glDisablei, void, (GLenum, GLuint), (GLenum, GLuint)) \
    X(glColorMaski, void, (GLuint, GLboolean, GLboolean, GLboolean, GLboolean), (GLuint, GLboolean, GLboolean, GLboolean, GLboolean))

#define GL_DECL(name, ret, args, callargs) static ret (*name) args;
GL_FUNCS(GL_DECL)
GL_OPTIONAL_FUNCS(GL_DECL)
#undef GL_DECL

#define GL_FALSE 0
#define GL_TRUE 1
#define GL_NO_ERROR 0
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_DEPTH_BUFFER_BIT 0x00000100
#define GL_STENCIL_BUFFER_BIT 0x00000400
#define GL_POINTS 0x0000
#define GL_LINES 0x0001
#define GL_TRIANGLES 0x0004
#define GL_TRIANGLE_STRIP 0x0005
#define GL_UNSIGNED_BYTE 0x1401
#define GL_UNSIGNED_SHORT 0x1403
#define GL_FLOAT 0x1406
#define GL_RED 0x1903
#define GL_COLOR 0x1800
#define GL_DEPTH 0x1801
#define GL_DEPTH_COMPONENT 0x1902
#define GL_DEPTH_STENCIL 0x84F9
#define GL_RGBA 0x1908
#define GL_RGBA8 0x8058
#define GL_R8 0x8229
#define GL_DEPTH32F_STENCIL8 0x8CAD
#define GL_DEPTH24_STENCIL8 0x88F0
#define GL_FLOAT_32_UNSIGNED_INT_24_8_REV 0x8DAD
#define GL_UNSIGNED_INT_24_8 0x84FA
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_TEXTURE_MAX_LEVEL 0x813D
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_REPEAT 0x2901
#define GL_ARRAY_BUFFER 0x8892
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_UNSIGNED_INT
#define GL_UNSIGNED_INT 0x1405
#endif
#define GL_STREAM_DRAW 0x88E0
#define GL_DYNAMIC_DRAW 0x88E8
#define GL_UNIFORM_BUFFER 0x8A11
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_INFO_LOG_LENGTH 0x8B84
#define GL_VERSION 0x1F02
#define GL_RENDERER 0x1F01
#define GL_VENDOR 0x1F00
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_BLEND 0x0BE2
#define GL_DEPTH_TEST 0x0B71
#define GL_STENCIL_TEST 0x0B90
#define GL_SCISSOR_TEST 0x0C11
#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_CLAMP 0x864F
#define GL_LOWER_LEFT 0x8CA1
#define GL_ZERO_TO_ONE 0x935F
#define GL_ZERO 0
#define GL_ONE 1
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_ALPHA 0x0304
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_CONSTANT_COLOR 0x8001
#define GL_ONE_MINUS_CONSTANT_COLOR 0x8002
#define GL_FUNC_ADD 0x8006
#define GL_FUNC_SUBTRACT 0x800A
#define GL_FUNC_REVERSE_SUBTRACT 0x800B
#define GL_NEVER 0x0200
#define GL_GREATER 0x0204
#define GL_EQUAL 0x0202
#define GL_GEQUAL 0x0206
#define GL_KEEP 0x1E00
#define GL_INCR 0x1E02
#define GL_ALWAYS 0x0207
#define GL_FRAMEBUFFER 0x8D40
#define GL_BACK 0x0405
#define GL_FRONT 0x0404
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_COLOR_ATTACHMENT1 0x8CE1
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_INVALID_INDEX 0xFFFFFFFFu

static void (*glClipControl)(GLenum, GLenum); /* optional: GL 4.5 / ARB_clip_control */
static int sHasClipControl;

/* PowerVR/OpenGL diagnostics: validate the actual read/draw FBOs used by each blit
   and collect GL errors at the operation boundary instead of at an unrelated later draw. */
static unsigned sGlDiagBlits[3], sGlDiagBadFbo[3], sGlDiagErrors[3];
static int gl_diag_blit(unsigned kind, const char *label, int native, int target,
                        GLuint readFbo, GLuint drawFbo) {
    GLenum readStatus = glCheckFramebufferStatus(GL_READ_FRAMEBUFFER);
    GLenum drawStatus = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    GLenum error;
    unsigned errors = 0;
    if (kind < 3) sGlDiagBlits[kind]++;
    while ((error = glGetError()) != GL_NO_ERROR && errors < 16) {
        if (errors == 0) {
            fprintf(stderr, "gl-diag: frame %u %s native=%d target=%d readFbo=%u drawFbo=%u",
                    gGsFrame, label, native, target, readFbo, drawFbo);
        }
        fprintf(stderr, " error[%u]=0x%04x", errors, (unsigned)error);
        errors++;
    }
    if (kind < 3) sGlDiagErrors[kind] += errors;
    if (readStatus != GL_FRAMEBUFFER_COMPLETE || drawStatus != GL_FRAMEBUFFER_COMPLETE) {
        if (kind < 3) sGlDiagBadFbo[kind]++;
        fprintf(stderr,
                "gl-diag: frame %u %s native=%d target=%d readFbo=%u status=0x%04x drawFbo=%u status=0x%04x\n",
                gGsFrame, label, native, target, readFbo, (unsigned)readStatus,
                drawFbo, (unsigned)drawStatus);
    } else if (errors != 0) {
        fprintf(stderr, "\n");
    }
    return readStatus == GL_FRAMEBUFFER_COMPLETE && drawStatus == GL_FRAMEBUFFER_COMPLETE && errors == 0;
}
static unsigned sFeedbackCopyFailuresGL;
static void gl_feedback_copy_failed(const char *reason, int target) {
    unsigned count = ++sFeedbackCopyFailuresGL;
    uint32_t fbp = target >= 0 && target < MAX_TARGETS ? gsTargets[target].fbp : UINT32_MAX;
    if (count == 1 || (count % 120u) == 0) {
        fprintf(stderr,
                "gs-feedback-copy-failed backend=opengl frame=%u target=%d fbp=%u reason=%s count=%u\n",
                gGsFrame, target, fbp, reason, count);
    }
}
static void gl_diag_blit_window(void) {
    fprintf(stderr,
            "gl-diag: last 30 frames blits upload=%u aux=%u target-copy=%u; incomplete upload=%u aux=%u target-copy=%u; GL errors upload=%u aux=%u target-copy=%u\n",
            sGlDiagBlits[0], sGlDiagBlits[1], sGlDiagBlits[2],
            sGlDiagBadFbo[0], sGlDiagBadFbo[1], sGlDiagBadFbo[2],
            sGlDiagErrors[0], sGlDiagErrors[1], sGlDiagErrors[2]);
    memset(sGlDiagBlits, 0, sizeof(sGlDiagBlits));
    memset(sGlDiagBadFbo, 0, sizeof(sGlDiagBadFbo));
    memset(sGlDiagErrors, 0, sizeof(sGlDiagErrors));
}

static int load_gl(void) {
#define LOAD(name, ret, args, callargs) \
    name = (ret (*) args)SDL_GL_GetProcAddress(#name); \
    if (!name) { fprintf(stderr, "bt3: gl: missing OpenGL ES 3.1 entry point %s\n", #name); return 0; }
    GL_FUNCS(LOAD)
#undef LOAD
#define LOAD_OPTIONAL(name, ret, args, callargs) name = (ret (*) args)SDL_GL_GetProcAddress(#name);
    GL_OPTIONAL_FUNCS(LOAD_OPTIONAL)
#undef LOAD_OPTIONAL
    return 1;
}

/* ---- shader translation: Vulkan GLSL 450 -> OpenGL ES 3.1 ------------------------------------------ */
/* The rules port/tools/glprobe.c proved on hardware: #version, strip layout(set/binding) on uniforms and
   samplers, gl_VertexIndex -> gl_VertexID, and layout(location) kept only where OpenGL ES 3.1 allows it
   (vertex inputs and fragment outputs). */
static char *translate(const char *src, int is_vertex) {
    size_t cap = strlen(src) + 128, len = 0;
    char *out = malloc(cap);
#define PUSHN(s, n_) do { size_t _n = (n_); \
    while (len + _n + 1 > cap) cap *= 2; out = realloc(out, cap); memcpy(out + len, (s), _n); len += _n; } while (0)
#define PUSH(str) PUSHN((str), strlen(str))
    const char *p = src;
    while (*p) {
        if (!strncmp(p, "#version 450", 12)) {
            PUSH("#version 310 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;");
            p += 12; continue;
        }
        if (!strncmp(p, "gl_VertexIndex", 14)) { PUSH("gl_VertexID"); p += 14; continue; }
        if (!strncmp(p, "layout(depth_any)", 17) || !strncmp(p, "layout(depth_less)", 18)) { /* conservative-depth qualifiers are optional; gl_FragDepth remains writable */
            while (*p && *p != '\n') { p++; }
            continue;
        }
        if (!strncmp(p, "layout(set", 10)) {
            const char *e = strchr(p, ')');
            if (e) { p = e + 1; if (*p == ' ') p++; continue; }
        }
        if (!strncmp(p, "layout(location", 15)) {
            const char *e = strchr(p, ')');
            if (e) {
                const char *q = e + 1;
                while (*q == ' ' || *q == '\t') q++;
                int in_out = !strncmp(q, "in ", 3) || !strncmp(q, "out ", 4);
                int bad = in_out && (is_vertex ? !strncmp(q, "out ", 4) : !strncmp(q, "in ", 3));
                if (bad) { p = q; continue; }
                PUSHN(p, (size_t)(e + 1 - p));
                p = e + 1;
                continue;
            }
        }
        out[len++] = *p++;
    }
    out[len] = 0;
    /* SDL GPU (Vulkan) maps clip-space +Y to the TOP of the render target; OpenGL maps it to the BOTTOM, so
       the same shader would store the picture in the other half of the target (black window). Voltear
       gl_Position.y makes OpenGL store the picture exactly where the Vulkan back end does, so the present,
       the screenshots, gl_FragCoord and every texture taken from a target all agree. */
    if (is_vertex) {
        char *m = strstr(out, "void main");
        if (m != NULL) {
            size_t rest = strlen(m + 5) + 1;
            memmove(m + 8, m + 5, rest);
            memcpy(m + 5, "gs_", 3);
            len += 3;
        }
        /* Depth: the shaders put z in Vulkan's clip range (0..w, stored as z / w). OpenGL's is -w..w, stored as
           0.5 + z / 2w, unless glClipControl(GL_ZERO_TO_ONE) is there (GL 4.5 / ARB_clip_control); without it z
           is moved to OpenGL's range here so that the stored depth is again z / w (the fog pass reads it). */
        PUSH(sHasClipControl ? "\nvoid main() { gs_main(); gl_Position.y = -gl_Position.y; }\n"
                             : "\nvoid main() { gs_main(); gl_Position.y = -gl_Position.y; gl_Position.z = 2.0 * gl_Position.z - gl_Position.w; }\n");
        out[len] = 0;
    }
#undef PUSH
#undef PUSHN
    return out;
}

static GLuint compile(GLenum stage, const char *src, const char *tag) {
    GLuint sh = glCreateShader(stage);
    GLint ok = 0;
    glShaderSource(sh, 1, &src, NULL);
    glCompileShader(sh);
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint n = 0;
        glGetShaderiv(sh, GL_INFO_LOG_LENGTH, &n);
        char *log = malloc((size_t)n + 1);
        glGetShaderInfoLog(sh, n, NULL, log);
        fprintf(stderr, "bt3: gl: %s compile FAILED\n%s\n", tag, log);
        free(log);
        exit(1);
    }
    return sh;
}

static GLuint make_program(const unsigned char *vsrc, const unsigned char *fsrc, const char *tag, const char *const *samplers, int ns) {
    char *vt = translate((const char *)vsrc, 1), *ft = translate((const char *)fsrc, 0);
    GLuint v = compile(GL_VERTEX_SHADER, vt, tag), f = compile(GL_FRAGMENT_SHADER, ft, tag), p;
    GLint ok = 0, i;
    free(vt); free(ft);
    p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint n = 0;
        glGetProgramiv(p, GL_INFO_LOG_LENGTH, &n);
        char *log = malloc((size_t)n + 1);
        glGetProgramInfoLog(p, n, NULL, log);
        fprintf(stderr, "bt3: gl: %s link FAILED\n%s\n", tag, log);
        free(log);
        exit(1);
    }
    glDeleteShader(v);
    glDeleteShader(f);
    glUseProgram(p);
    for (i = 0; i < ns; i++) {
        glUniform1i(glGetUniformLocation(p, samplers[i]), i);
    }
    {   /* U (vertex programs' constants) -> binding 0; Params (draws' state) -> binding 1; never the same */
        GLuint idx = glGetUniformBlockIndex(p, "U");
        if (idx != GL_INVALID_INDEX) { glUniformBlockBinding(p, idx, 0); }
        idx = glGetUniformBlockIndex(p, "Params");
        if (idx != GL_INVALID_INDEX) { glUniformBlockBinding(p, idx, 1); }
    }
    return p;
}

/* The present: one textured full-screen triangle sampling the shown buffer's colour, drawn with the viewport
   set to the letterboxed rectangle. (A textured quad, as the OpenGL framebuffer guide does it, instead of a
   scaled/flipped blit.) */
static GLuint make_present_program(void) {
    static const char *vs = "#version 310 es\nprecision highp float;\nout vec2 vUv;\nvoid main() {\n"
        "    vec2 p = vec2(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0);\n"
        "    vUv = vec2((p.x + 1.0) * 0.5, (1.0 - p.y) * 0.5);\n"
        "    gl_Position = vec4(p, 0.0, 1.0);\n}\n";
    static const char *fs = "#version 310 es\nprecision highp float;\nin vec2 vUv;\nout vec4 o;\nuniform sampler2D tex;\nuniform vec2 uvScale;\n"
        "void main() { o = texture(tex, vUv * uvScale); }\n";
    GLuint v = compile(GL_VERTEX_SHADER, vs, "present.vs"), f = compile(GL_FRAGMENT_SHADER, fs, "present.fs"), p;
    GLint ok = 0;
    p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        fprintf(stderr, "bt3: gl: present link FAILED\n");
        exit(1);
    }
    glDeleteShader(v);
    glDeleteShader(f);
    glUseProgram(p);
    glUniform1i(glGetUniformLocation(p, "tex"), 0);
    glUniform2f(glGetUniformLocation(p, "uvScale"), 512.0f / (float)GS_W, 448.0f / (float)GS_H);
    return p;
}

/* ---- state -------------------------------------------------------------------------------------- */
static SDL_Window *sWindow;
static SDL_GLContext sCtx;
static GLuint sMainProg[9]; /* gs.vert / vu0 / vu4 / vu6 + gs.frag; 4..7: the same with gsnz.frag (key bit 23); 8: gs.vert + gswb.frag (bit 25) */
static GLuint sOutlineProg, sKeyProg, sDclutProg, sPresentProg;
static GLuint sVaoGs, sVaoVu, sVboGs, sVboVu, sIboVu;
static uint16_t *sVuIdx16; /* compact per-frame index stream when all VU vertices fit */
static int sVuIndex16;
static GLuint sSamplers[16];
static GLuint sWhite;
static GLuint sUboU, sUboParams;
static GLuint sTgCol[MAX_TARGETS], sTgAux[MAX_TARGETS], sTgDep[MAX_TARGETS], sTgFbo[MAX_TARGETS];
static GLuint sDateCopy, sAuxCopy, sFeedbackCopy;
static GLuint sScratchRead, sScratchDraw;
static GLuint sFbTex[2], sFbFbo[2];
static int sHasIndexed;
static int sDepth24 = -1; /* opt-in: half-size depth/stencil storage, with 24-bit depth precision */
static const char *sGsSamplers[2] = {"tex", "dateTex"};
static const char *sOneSampler[1] = {"aux"};
static const char *sDclutSamplers[3] = {"depthTex", "auxTex", "clutTex"};

typedef struct Pipe { uint32_t key, bkey, wmask; int ztst, zwrite, topo, vu, fx, nz, wb, shadow; } Pipe;
static Pipe sPipes[1024];
static int sPipeCount;
#define PIPE_HASH_SIZE 2048u
/* Stores pipeline index + 1; zero marks an unused slot. */
static uint16_t sPipeHash[PIPE_HASH_SIZE];

static int target_ensure(int i);
static void target_drop(int i);
static void set_pipe(int pipe);
static void bind_target(int i, int clear);

/* ---- the attachments of the shared targets ------------------------------------------------------ */
static unsigned long long sTargetEnsureAttempts, sTargetEnsureSuccess, sTargetEnsureFail;
static int sTargetDiag = -1;
static int target_diag_enabled(void) {
    if (sTargetDiag < 0) {
        const char *renderer = (const char *)glGetString(GL_RENDERER);
        sTargetDiag = (renderer != NULL && strstr(renderer, "PowerVR") != NULL) ||
                      (getenv("BT3_GL_TEX_UPLOAD_DIAG") != NULL && atoi(getenv("BT3_GL_TEX_UPLOAD_DIAG")) != 0);
        if (sTargetDiag) {
            fprintf(stderr, "gl-target-diag: enabled renderer=%s size=%dx%d scale=%d\n",
                    renderer != NULL ? renderer : "(unknown)", GS_W * SCALE, GS_H * SCALE, SCALE);
        }
    }
    return sTargetDiag;
}
static int target_gl_check(int diag, const char *stage, int i, GLuint object) {
    GLenum error;
    int ok = 1;
    if (!diag) return 1;
    while ((error = glGetError()) != GL_NO_ERROR) {
        fprintf(stderr, "gl-target-error: frame=%u target=%d stage=%s object=%u error=0x%04x\n",
                gGsFrame, i, stage, object, (unsigned)error);
        ok = 0;
    }
    return ok;
}
static int target_ensure(int i) {
    GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    GLenum status, finalError, depthError;
    int diag = target_diag_enabled(), ok = 1;
    GLenum pending;
    sTargetEnsureAttempts++;
    while ((pending = glGetError()) != GL_NO_ERROR) {
        if (diag) fprintf(stderr, "gl-target-error: frame=%u target=%d stage=pre-existing error=0x%04x\n",
                          gGsFrame, i, (unsigned)pending);
    }
    if (sDepth24 < 0) {
        const char *e = getenv("BT3_GL_D24S8");
        sDepth24 = e != NULL && atoi(e) != 0;
        if (sDepth24) { fprintf(stderr, "bt3: gl: using opt-in D24S8 targets (24-bit depth)\n"); }
    }
    glGenTextures(1, &sTgCol[i]); ok &= target_gl_check(diag, "gen-color", i, sTgCol[i]);
    glBindTexture(GL_TEXTURE_2D, sTgCol[i]); ok &= target_gl_check(diag, "bind-color", i, sTgCol[i]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GS_W * SCALE, GS_H * SCALE, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    ok &= target_gl_check(diag, "image-color-rgba8", i, sTgCol[i]);
    glGenTextures(1, &sTgAux[i]); ok &= target_gl_check(diag, "gen-aux", i, sTgAux[i]);
    glBindTexture(GL_TEXTURE_2D, sTgAux[i]); ok &= target_gl_check(diag, "bind-aux", i, sTgAux[i]);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, GS_W * SCALE, GS_H * SCALE, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
    ok &= target_gl_check(diag, "image-aux-r8", i, sTgAux[i]);
    glGenTextures(1, &sTgDep[i]); ok &= target_gl_check(diag, "gen-depth", i, sTgDep[i]);
    glBindTexture(GL_TEXTURE_2D, sTgDep[i]); ok &= target_gl_check(diag, "bind-depth", i, sTgDep[i]);
    glTexImage2D(GL_TEXTURE_2D, 0, sDepth24 ? GL_DEPTH24_STENCIL8 : GL_DEPTH32F_STENCIL8, GS_W * SCALE, GS_H * SCALE, 0,
                 GL_DEPTH_STENCIL, sDepth24 ? GL_UNSIGNED_INT_24_8 : GL_FLOAT_32_UNSIGNED_INT_24_8_REV, NULL);
    depthError = glGetError();
    if (depthError != GL_NO_ERROR && !sDepth24) {
        /* GLES 3.1 devices are not required to expose the 32F+stencil texture format. Retry
           with the GLES-guaranteed 24/8 format instead of rejecting the entire render target. */
        fprintf(stderr, "bt3: gl: depth32f-stencil8 unavailable (error=0x%04x); retrying depth24-stencil8\n", (unsigned)depthError);
        while (glGetError() != GL_NO_ERROR) { }
        sDepth24 = 1;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, GS_W * SCALE, GS_H * SCALE, 0,
                     GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
        depthError = glGetError();
    }
    if (depthError != GL_NO_ERROR) {
        fprintf(stderr, "bt3: gl: depth-stencil allocation failed format=%s error=0x%04x\n",
                sDepth24 ? "D24S8" : "D32FS8", (unsigned)depthError);
        ok = 0;
    }
    ok &= target_gl_check(diag, sDepth24 ? "image-depth24-stencil8" : "image-depth32f-stencil8", i, sTgDep[i]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    ok &= target_gl_check(diag, "depth-min-filter", i, sTgDep[i]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    ok &= target_gl_check(diag, "depth-mag-filter", i, sTgDep[i]);
    glGenFramebuffers(1, &sTgFbo[i]); ok &= target_gl_check(diag, "gen-fbo", i, sTgFbo[i]);
    glBindFramebuffer(GL_FRAMEBUFFER, sTgFbo[i]); ok &= target_gl_check(diag, "bind-fbo", i, sTgFbo[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sTgCol[i], 0);
    ok &= target_gl_check(diag, "attach-color0", i, sTgCol[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, sTgAux[i], 0);
    ok &= target_gl_check(diag, "attach-color1", i, sTgAux[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, sTgDep[i], 0);
    ok &= target_gl_check(diag, "attach-depth-stencil", i, sTgDep[i]);
    glDrawBuffers(2, bufs); ok &= target_gl_check(diag, "draw-buffers", i, sTgFbo[i]);
    status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    finalError = glGetError();
    if (diag && finalError != GL_NO_ERROR) fprintf(stderr, "gl-target-error: frame=%u target=%d stage=final error=0x%04x\n", gGsFrame, i, (unsigned)finalError);
    if (diag) fprintf(stderr, "gl-target-status: frame=%u target=%d fbo=%u color=%u aux=%u depth=%u status=0x%04x\n",
                      gGsFrame, i, sTgFbo[i], sTgCol[i], sTgAux[i], sTgDep[i], (unsigned)status);
    if (sTgCol[i] == 0 || sTgAux[i] == 0 || sTgDep[i] == 0 || sTgFbo[i] == 0 ||
        status != GL_FRAMEBUFFER_COMPLETE || !ok || finalError != GL_NO_ERROR) {
        sTargetEnsureFail++;
        if (diag) fprintf(stderr, "gl-target-fail: frame=%u target=%d status=0x%04x ids=%u/%u/%u/%u checks=%d totals=%llu/%llu/%llu\n",
                          gGsFrame, i, (unsigned)status, sTgCol[i], sTgAux[i], sTgDep[i], sTgFbo[i], ok,
                          sTargetEnsureAttempts, sTargetEnsureSuccess, sTargetEnsureFail);
        target_drop(i);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return 0;
    }
    sTargetEnsureSuccess++;
    if (diag) fprintf(stderr, "gl-target-ok: frame=%u target=%d fbo=%u totals=%llu/%llu/%llu\n",
                      gGsFrame, i, sTgFbo[i], sTargetEnsureAttempts, sTargetEnsureSuccess, sTargetEnsureFail);
    return 1;
}

static void target_drop(int i) {
    glDeleteTextures(1, &sTgCol[i]);
    glDeleteTextures(1, &sTgAux[i]);
    glDeleteTextures(1, &sTgDep[i]);
    glDeleteFramebuffers(1, &sTgFbo[i]);
    sTgCol[i] = sTgAux[i] = sTgDep[i] = sTgFbo[i] = 0;
}

static GsTex target_color(int i) { return (GsTex)sTgCol[i]; }
static GsTex target_aux(int i) { return (GsTex)sTgAux[i]; }
static GsTex target_depth(int i) { return (GsTex)sTgDep[i]; }
static GsTex feedback_tex(void) { return (GsTex)sFeedbackCopy; }

/* Check the actual GLES extension before choosing a compressed replacement. */
static int sTexFormatSupport[4] = {-1, -1, -1, -1};
static int tex_format_supported(int format) {
    int supported;
    if (format == GS_TEXFMT_RGBA8) return 1;
    if (format < GS_TEXFMT_BC1 || format > GS_TEXFMT_BC3) return 0;
    if (sTexFormatSupport[format] >= 0) return sTexFormatSupport[format];
    if (format == GS_TEXFMT_BC1) {
        supported = SDL_GL_ExtensionSupported("GL_EXT_texture_compression_s3tc") ||
                    SDL_GL_ExtensionSupported("GL_EXT_texture_compression_dxt1");
    } else if (format == GS_TEXFMT_BC2) {
        supported = SDL_GL_ExtensionSupported("GL_EXT_texture_compression_s3tc") ||
                    SDL_GL_ExtensionSupported("GL_ANGLE_texture_compression_dxt3");
    } else {
        supported = SDL_GL_ExtensionSupported("GL_EXT_texture_compression_s3tc") ||
                    SDL_GL_ExtensionSupported("GL_ANGLE_texture_compression_dxt5");
    }
    sTexFormatSupport[format] = supported;
    return supported;
}

/* DXT is optional in GLES. Decode unsupported S3TC levels on CPU so texture packs
   remain usable on mobile GPUs whose drivers expose no DXT extension. */
static uint16_t dxt_u16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t dxt_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void dxt_color(uint16_t c, uint8_t *p) {
    p[0] = (uint8_t)((((c >> 11) & 31) * 255 + 15) / 31);
    p[1] = (uint8_t)((((c >> 5) & 63) * 255 + 31) / 63);
    p[2] = (uint8_t)(((c & 31) * 255 + 15) / 31);
    p[3] = 255;
}
static void dxt_mix(uint8_t *out, const uint8_t *a, const uint8_t *b, unsigned wa, unsigned wb, unsigned div) {
    unsigned k;
    for (k = 0; k < 3; k++) out[k] = (uint8_t)((a[k] * wa + b[k] * wb + div / 2) / div);
    out[3] = 255;
}
static uint8_t *dxt_decode_rgba(const void *source, uint32_t w, uint32_t h, int format, uint32_t bytes) {
    const uint8_t *src = (const uint8_t *)source;
    uint32_t blockBytes = format == GS_TEXFMT_BC1 ? 8u : 16u;
    uint64_t need, outBytes;
    uint8_t *out;
    uint32_t by, bx;
    /* Validate dimensions before ceil-dividing or multiplying: the source dimensions
       are 32-bit values and (w + 3) could otherwise wrap before this check. */
    if (source == NULL || w == 0 || h == 0 || w > 8192 || h > 8192) return NULL;
    need = (uint64_t)(((uint64_t)w + 3u) / 4u) * (((uint64_t)h + 3u) / 4u) * blockBytes;
    outBytes = (uint64_t)w * (uint64_t)h * 4u;
    if (need > bytes || outBytes > SIZE_MAX) return NULL;
    out = (uint8_t *)malloc((size_t)outBytes);
    if (out == NULL) return NULL;
    for (by = 0; by < h; by += 4) {
        for (bx = 0; bx < w; bx += 4) {
            uint8_t colors[4][4];
            uint16_t c0, c1;
            uint32_t indices, row, col;
            const uint8_t *block = src;
            uint64_t alphaBits = 0;
            uint8_t alphaTable[8] = {0};
            if (format == GS_TEXFMT_BC1) {
                c0 = dxt_u16(block); c1 = dxt_u16(block + 2); indices = dxt_u32(block + 4);
                block += 8;
            } else {
                c0 = dxt_u16(block + (format == GS_TEXFMT_BC2 ? 8 : 8));
                c1 = dxt_u16(block + 10);
                indices = dxt_u32(block + 12);
            }
            dxt_color(c0, colors[0]); dxt_color(c1, colors[1]);
            if (format != GS_TEXFMT_BC1 || c0 > c1) {
                dxt_mix(colors[2], colors[0], colors[1], 2, 1, 3);
                dxt_mix(colors[3], colors[0], colors[1], 1, 2, 3);
            } else {
                dxt_mix(colors[2], colors[0], colors[1], 1, 1, 2);
                memset(colors[3], 0, 4);
            }
            if (format == GS_TEXFMT_BC2) {
                unsigned i;
                alphaBits = 0;
                for (i = 0; i < 8; i++) alphaBits |= (uint64_t)block[i] << (i * 8);
            } else if (format == GS_TEXFMT_BC3) {
                unsigned i;
                uint64_t ai = 0;
                alphaTable[0] = block[0]; alphaTable[1] = block[1];
                if (alphaTable[0] > alphaTable[1]) {
                    for (i = 1; i <= 6; i++)
                        alphaTable[i + 1] = (uint8_t)(((7 - i) * alphaTable[0] + i * alphaTable[1] + 3) / 7);
                } else {
                    for (i = 1; i <= 4; i++)
                        alphaTable[i + 1] = (uint8_t)(((5 - i) * alphaTable[0] + i * alphaTable[1] + 2) / 5);
                    alphaTable[6] = 0; alphaTable[7] = 255;
                }
                for (i = 0; i < 6; i++) ai |= (uint64_t)block[2 + i] << (i * 8);
                alphaBits = ai;
            }
            for (row = 0; row < 4; row++) for (col = 0; col < 4; col++) {
                uint32_t x = bx + col, y = by + row, ci = (indices >> (2 * (row * 4 + col))) & 3u;
                uint8_t *dst;
                if (x >= w || y >= h) continue;
                dst = out + ((size_t)y * w + x) * 4;
                memcpy(dst, colors[ci], 4);
                if (format == GS_TEXFMT_BC2) {
                    unsigned ai = (unsigned)((alphaBits >> (4 * (row * 4 + col))) & 15u);
                    dst[3] = (uint8_t)(ai * 17);
                } else if (format == GS_TEXFMT_BC3) {
                    unsigned ai = (unsigned)((alphaBits >> (3 * (row * 4 + col))) & 7u);
                    dst[3] = alphaTable[ai];
                }
            }
            src += blockBytes;
        }
    }
    return out;
}
static int sDxtFallbackLogged[4];
static int gl_tex_upload_level(int level, uint32_t w, uint32_t h,
                               int format, const void *px, uint32_t bytes) {
    while (glGetError() != GL_NO_ERROR) { } /* isolate this upload from errors left by earlier GL work */
    if (format != GS_TEXFMT_RGBA8 && !tex_format_supported(format)) {
        uint8_t *rgba = dxt_decode_rgba(px, w, h, format, bytes);
        if (rgba == NULL) return 0;
        if (!sDxtFallbackLogged[format & 3]) {
            fprintf(stderr, "bt3: gl: DXT%d unsupported; decoding texture levels to RGBA8 on CPU\n",
                    format == GS_TEXFMT_BC1 ? 1 : format == GS_TEXFMT_BC2 ? 3 : 5);
            sDxtFallbackLogged[format & 3] = 1;
        }
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        free(rgba);
        return glGetError() == GL_NO_ERROR;
    }
    if (format == GS_TEXFMT_RGBA8) {
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    } else {
        GLenum ifmt = format == GS_TEXFMT_BC1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT :
                      format == GS_TEXFMT_BC2 ? GL_COMPRESSED_RGBA_S3TC_DXT3_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
        glCompressedTexImage2D(GL_TEXTURE_2D, level, ifmt, (GLsizei)w, (GLsizei)h, 0, (GLsizei)bytes, px);
    }
    return glGetError() == GL_NO_ERROR;
}

/* Makes a texture; its levels come with tex_upload. GL_TEXTURE_MAX_LEVEL bounds the chain so that a mipmapped
   replacement is complete even if the pack's chain stops short of 1x1. */
static GsTex tex_create(uint32_t w, uint32_t h, int format, int levels) {
    GLuint t;
    (void)w; (void)h; (void)format;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels > 0 ? levels - 1 : 0);
    return (GsTex)t;
}

/* PowerVR texture-upload diagnostics. Enabled with BT3_GL_TEX_UPLOAD_DIAG=1 and automatically
   on PowerVR. Upload errors are returned to the texture cache so incomplete images are not retained. */
static int sGlTexUploadDiag = -1;
static unsigned long long sTexUploadCalls, sTexUploadOk, sTexUploadFail;
static unsigned sTexUploadLastSummaryFrame;
static int gl_tex_upload_diag_enabled(void) {
    if (sGlTexUploadDiag < 0) {
        const char *e = getenv("BT3_GL_TEX_UPLOAD_DIAG");
        const char *renderer = (const char *)glGetString(GL_RENDERER);
        sGlTexUploadDiag = (e != NULL && atoi(e) != 0) ||
                           (renderer != NULL && strstr(renderer, "PowerVR") != NULL);
        if (sGlTexUploadDiag) {
            fprintf(stderr, "gl-tex-upload-diag: enabled renderer=%s\n",
                    renderer != NULL ? renderer : "(unknown)");
        }
    }
    return sGlTexUploadDiag;
}
static void gl_tex_upload_count(int failed) {
    sTexUploadCalls++;
    if (failed) sTexUploadFail++; else sTexUploadOk++;
    if (gGsFrame >= sTexUploadLastSummaryFrame + 600 || sTexUploadLastSummaryFrame == 0) {
        fprintf(stderr, "gl-tex-upload-summary: frame=%u calls=%llu ok=%llu failed=%llu\n",
                gGsFrame, sTexUploadCalls, sTexUploadOk, sTexUploadFail);
        sTexUploadLastSummaryFrame = gGsFrame;
    }
}
static unsigned gl_tex_upload_errors(const char *stage, GLuint texture, int level,
                                     uint32_t w, uint32_t h, int format, uint32_t bytes) {
    unsigned count = 0;
    GLenum error;
    while ((error = glGetError()) != GL_NO_ERROR && count < 16) {
        fprintf(stderr,
                "gl-tex-upload: frame=%u stage=%s tex=%u level=%d size=%ux%u format=%d bytes=%u error=0x%04x\n",
                gGsFrame, stage, texture, level, w, h, format, bytes, (unsigned)error);
        count++;
    }
    return count;
}

/* Uploads a level at once (GL has no upload queue; the pixels are copied). Takes ownership of px. */
static int tex_upload(GsTex handle, int level, uint32_t w, uint32_t h, int format, const void *px, uint32_t bytes) {
    GLuint t = (GLuint)handle;
    int diag = gl_tex_upload_diag_enabled();
    unsigned errors = 0, bindErrors = 0, uploadErrors = 0;
    if (diag) (void)gl_tex_upload_errors("before", t, level, w, h, format, bytes);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    bindErrors = gl_tex_upload_errors("bind-state", t, level, w, h, format, bytes);
    if (!gl_tex_upload_level(level, w, h, format, px, bytes)) {
        uploadErrors = gl_tex_upload_errors("image-upload", t, level, w, h, format, bytes);
        if (uploadErrors == 0) uploadErrors = 1;
    }
    errors = bindErrors + uploadErrors;
    if (diag) gl_tex_upload_count(errors != 0);
    free((void *)px);
    /* PowerVR diagnostics are enabled automatically on that renderer. Report a failed
       GL upload to the GS texture cache instead of caching an undefined image. */
    return errors == 0;
}

/* OpenGL uploads synchronously, so borrowed pack-cache pixels need no retained ownership. */
static int tex_upload_borrowed(GsTex handle, int level, uint32_t w, uint32_t h, int format, const void *px, uint32_t bytes) {
    GLuint t = (GLuint)handle;
    int diag = gl_tex_upload_diag_enabled();
    unsigned errors = 0;
    if (diag) (void)gl_tex_upload_errors("before-borrowed", t, level, w, h, format, bytes);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    errors += gl_tex_upload_errors("bind-state-borrowed", t, level, w, h, format, bytes);
    if (!gl_tex_upload_level(level, w, h, format, px, bytes)) {
        unsigned uploadErrors = gl_tex_upload_errors("image-upload-borrowed", t, level, w, h, format, bytes);
        errors += uploadErrors != 0 ? uploadErrors : 1;
    }
    if (diag) {
        gl_tex_upload_count(errors != 0);
    }
    /* Borrowed pack pixels remain owned by TexPack; OpenGL has consumed them synchronously. */
    return errors == 0;
}

static void tex_destroy(GsTex tex) { GLuint t = (GLuint)tex; glDeleteTextures(1, &t); }
static int tex_slots_left(void) { return 1 << 20; }
static int tex_uploads_pending(void) { return 0; }
static GsTex white_tex(void) { return (GsTex)sWhite; }

static void copies_create(void) {
    glGenTextures(1, &sDateCopy);
    glBindTexture(GL_TEXTURE_2D, sDateCopy);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, GS_W * SCALE, GS_H * SCALE, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
    glGenTextures(1, &sAuxCopy);
    glBindTexture(GL_TEXTURE_2D, sAuxCopy);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, GS_W * SCALE, GS_H * SCALE, 0, GL_RED, GL_UNSIGNED_BYTE, NULL);
    glGenTextures(1, &sFeedbackCopy);
    glBindTexture(GL_TEXTURE_2D, sFeedbackCopy);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GS_W * SCALE, GS_H * SCALE, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
}

static void scale_changed(void) {
    int i;
    glFinish();
    for (i = 0; i < gsTargetCount; i++) {
        target_drop(i);
    }
    glDeleteTextures(1, &sDateCopy);
    glDeleteTextures(1, &sAuxCopy);
    glDeleteTextures(1, &sFeedbackCopy);
    sDateCopy = sAuxCopy = sFeedbackCopy = 0;
    copies_create();
}

/* ---- pipelines ---------------------------------------------------------------------------------- */
static void pipe_decode(Pipe *p, uint32_t key) {
    p->key = key;
    p->bkey = key & 0x3FF;
    p->ztst = (int)((key >> 10) & 3);
    p->zwrite = (int)((key >> 12) & 1);
    p->topo = (int)((key >> 13) & 3);
    p->vu = (int)((key >> 20) & 3);
    p->nz = (int)((key >> 23) & 1);
    p->wb = (int)((key >> 25) & 1);
    p->shadow = (int)((key >> 24) & 1);
    p->fx = (int)((key >> 22) & 1);
    p->wmask = (key >> 16) & 15;
}

static int pipe_get(uint32_t key) {
    /* Pipeline keys are queried for nearly every draw. Keep lookup bounded and avoid
       scanning every pipeline as the cache grows. The table is twice the cache size,
       so linear probing stays short at the maximum of 1024 entries. */
    uint32_t slot = (key * 2654435761u) >> 21;
    uint32_t probes;

    for (probes = 0; probes < PIPE_HASH_SIZE; probes++) {
        uint16_t entry = sPipeHash[slot];
        if (entry == 0) {
            int index;
            if (sPipeCount == 1024) { return 0; }
            index = sPipeCount++;
            pipe_decode(&sPipes[index], key);
            sPipeHash[slot] = (uint16_t)(index + 1);
            return index;
        }
        if (sPipes[entry - 1].key == key) { return (int)(entry - 1); }
        slot = (slot + 1u) & (PIPE_HASH_SIZE - 1u);
    }
    return 0;
}

static GLuint sCurProgram;
static int sCurPipe = -1;
/* -1 means an external pass may have changed the corresponding GL state. */
static int sCurBlendKey = -1;
static int sCurMaskKey = -1;
static GLuint sCurTex0, sCurTex1, sCurTex2;
static int sCurSamp0, sCurSamp1;
static int haveScissor = 0;
static int lastScissor[4];
static float lastBlendc = -1.0f;

static void apply_blend(uint32_t bkey) {
    int k[2] = {(int)((bkey >> 1) & 7), (int)((bkey >> 4) & 7)}, C = (int)((bkey >> 7) & 3), i;
    GLenum fc = C == 0 ? GL_SRC_ALPHA : C == 1 ? GL_DST_ALPHA : GL_CONSTANT_COLOR;
    GLenum fi = C == 0 ? GL_ONE_MINUS_SRC_ALPHA : C == 1 ? GL_ONE_MINUS_DST_ALPHA : GL_ONE_MINUS_CONSTANT_COLOR;
    GLenum f[2];
    int enabled = (bkey & 1) != 0;
    if (sHasIndexed) {
        if (enabled) { glEnablei(GL_BLEND, 0); glDisablei(GL_BLEND, 1); } else { glDisablei(GL_BLEND, 0); glDisablei(GL_BLEND, 1); }
    } else if (enabled) {
        glEnable(GL_BLEND);
    } else {
        glDisable(GL_BLEND);
    }
    if (!enabled) { return; }
    for (i = 0; i < 2; i++) {
        f[i] = k[i] == 0 ? GL_ZERO : k[i] == 1 || k[i] == 5 ? GL_ONE : k[i] == 4 ? fi : fc;
    }
    if (bkey & (1u << 9)) {
        f[0] = GL_ONE; /* (the shader scaled the source by its alpha: gs_draw.c, blend_key) */
    }
    glBlendFuncSeparate(f[0], f[1], GL_ONE, GL_ZERO);
    glBlendEquationSeparate(k[0] == 3 ? GL_FUNC_REVERSE_SUBTRACT : k[1] == 3 ? GL_FUNC_SUBTRACT : GL_FUNC_ADD, GL_FUNC_ADD);
}

static void apply_masks(uint32_t wmask) {
    if (sHasIndexed) {
        glColorMaski(0, (wmask & GS_CC_R) != 0, (wmask & GS_CC_G) != 0, (wmask & GS_CC_B) != 0, (wmask & GS_CC_A) != 0);
        glColorMaski(1, (wmask & GS_CC_A) != 0, GL_FALSE, GL_FALSE, GL_FALSE);
    } else {
        glColorMask((wmask & GS_CC_R) != 0, (wmask & GS_CC_G) != 0, (wmask & GS_CC_B) != 0, (wmask & GS_CC_A) != 0);
    }
}

static void set_params(const void *p, size_t n) {
    glBindBuffer(GL_UNIFORM_BUFFER, sUboParams);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, (GLsizeiptr)n, p);
}

static void set_uniform_u(const Vu0Uniform *u) {
    glBindBuffer(GL_UNIFORM_BUFFER, sUboU);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(Vu0Uniform), u);
}

static void set_pipe(int pipe) {
    Pipe *p;
    if (pipe == sCurPipe) { return; }
    sCurPipe = pipe;
    p = &sPipes[pipe];
    {
        GLuint prog = p->fx ? sDclutProg : p->wb ? sMainProg[8] : sMainProg[p->vu + (p->nz ? 4 : 0)];
        if (sCurProgram != prog) { sCurProgram = prog; glUseProgram(prog); }
    }
    if (sCurBlendKey != (int)p->bkey) {
        apply_blend(p->bkey);
        sCurBlendKey = (int)p->bkey;
    }
    if (sCurMaskKey != (int)p->wmask) {
        apply_masks(p->wmask);
        sCurMaskKey = (int)p->wmask;
    }
    if (p->fx) {
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        glDepthMask(GL_FALSE);
    } else {
        glEnable(GL_DEPTH_TEST);
        glDepthMask(p->zwrite ? GL_TRUE : GL_FALSE);
        glDepthFunc(p->ztst == 0 ? GL_NEVER : p->ztst == 1 ? GL_ALWAYS : p->ztst == 2 ? GL_GEQUAL : GL_GREATER);
        if (p->shadow) {
            glEnable(GL_STENCIL_TEST);
            glStencilFunc(GL_EQUAL, 0, 0xff);
            glStencilOp(GL_KEEP, GL_KEEP, GL_INCR);
            glStencilMask(0xff);
        } else {
            glDisable(GL_STENCIL_TEST);
        }
    }
}

static void set_native(int effect) {
    sCurPipe = -1;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDepthMask(GL_FALSE);
    if (sHasIndexed) { glEnablei(GL_BLEND, 0); glDisablei(GL_BLEND, 1); } else { glEnable(GL_BLEND); }
    if (effect == 2) {
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
    } else {
        glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ONE, GL_ZERO);
        glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT, GL_FUNC_ADD);
    }
    if (sHasIndexed) {
        glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
        glColorMaski(1, GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    } else {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
    }
    sCurBlendKey = -1;
    sCurMaskKey = -1;
    if (sCurProgram != (effect == 2 ? sKeyProg : sOutlineProg)) {
        sCurProgram = effect == 2 ? sKeyProg : sOutlineProg;
        glUseProgram(sCurProgram);
    }
}

static void set_scissor(const int *sc) {
    if (!haveScissor || memcmp(sc, lastScissor, sizeof(lastScissor)) != 0) {
        glScissor(sc[0], sc[1], sc[2], sc[3]);
        memcpy(lastScissor, sc, sizeof(lastScissor));
        haveScissor = 1;
    }
}

static void set_textures(GLuint t0, int s0, GLuint t1, int s1, GLuint t2, int s2) {
    if (sCurTex0 != t0 || sCurSamp0 != s0) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, t0);
        glBindSampler(0, sSamplers[s0]);
        sCurTex0 = t0;
        sCurSamp0 = s0;
    }
    if (sCurTex1 != t1 || sCurSamp1 != s1) {
        glActiveTexture(GL_TEXTURE0 + 1);
        glBindTexture(GL_TEXTURE_2D, t1);
        glBindSampler(1, sSamplers[s1]);
        sCurTex1 = t1;
        sCurSamp1 = s1;
    }
    if (t2 != 0 && sCurTex2 != t2) {
        glActiveTexture(GL_TEXTURE0 + 2);
        glBindTexture(GL_TEXTURE_2D, t2);
        glBindSampler(2, sSamplers[6]);
        sCurTex2 = t2;
    }
}

static void bind_target(int i, int clear) {
    GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glBindFramebuffer(GL_FRAMEBUFFER, sTgFbo[i]);
    glDrawBuffers(2, bufs);
    glViewport(0, 0, GS_W * SCALE, GS_H * SCALE);
    if (clear) {
        /* as the Vulkan back end clears: colour and alpha 0 (alpha 1 only with the magenta aid), the alpha byte 0 */
        float col[4] = {0.0f, 0.0f, 0.0f, 0.0f}, aux[4] = {0.0f, 0.0f, 0.0f, 0.0f}, dep = 0.0f;
        if (getenv("BT3_GPU_MAGENTA") != NULL) { col[0] = 1.0f; col[2] = 1.0f; col[3] = 1.0f; }
        glDisable(GL_SCISSOR_TEST);
        /* a clear obeys the write masks of the draw before it: open them (the caller sets its pipeline again) */
        if (sHasIndexed) { glColorMaski(0, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); glColorMaski(1, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); }
        else { glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE); }
        glDepthMask(GL_TRUE);
        sCurMaskKey = -1;
        sCurPipe = -1;
        glClearBufferfv(GL_COLOR, 0, col);
        glClearBufferfv(GL_COLOR, 1, aux);
        glClearBufferfv(GL_DEPTH, 0, &dep);
        glEnable(GL_SCISSOR_TEST);
    }
}

void GsGl_Vsync(int on) { /* the settings window's "V-sync" */
    if (sCtx != NULL) {
        SDL_GL_SetSwapInterval(on != 0);
    }
}

/* ---- init --------------------------------------------------------------------------------------- */

/* Identify the GL adapter from implementation strings, never from the SoC model. */
static int gl_text_has_ci(const char *text, const char *needle) {
    const unsigned char *p, *q;
    if (text == NULL || needle == NULL || *needle == '\0') return 0;
    for (p = (const unsigned char *)text; *p; ++p) {
        for (q = (const unsigned char *)needle; *q; ++q) {
            unsigned char a = p[q - (const unsigned char *)needle];
            if (a == 0 || SDL_tolower(a) != SDL_tolower(*q)) break;
        }
        if (*q == 0) return 1;
    }
    return 0;
}
static const char *gl_gpu_family(const char *vendor, const char *renderer) {
    if (gl_text_has_ci(renderer,"adreno") || gl_text_has_ci(vendor,"qualcomm")) return "Qualcomm Adreno";
    if (gl_text_has_ci(renderer,"mali") || gl_text_has_ci(vendor,"arm")) return "ARM Mali";
    if (gl_text_has_ci(renderer,"xclipse")) return "AMD Xclipse";
    if (gl_text_has_ci(renderer,"amd") || gl_text_has_ci(vendor,"ati")) return "AMD (family unspecified)";
    if (gl_text_has_ci(renderer,"powervr") || gl_text_has_ci(renderer,"imagination") || gl_text_has_ci(vendor,"imagination")) return "Imagination PowerVR";
    if (gl_text_has_ci(renderer,"vivante") || gl_text_has_ci(vendor,"vivante")) return "Vivante";
    return "unknown";
}

static int gl_init(void) {
    static const uint32_t white = 0xFFFFFFFFu;
    int i;

    sWindow = GsDraw_WindowCreate(1);
    if (sWindow == NULL) { return 0; }
    if (getenv("BT3_GL_TRACE") != NULL) { fprintf(stderr, "gl: the window is there\n"); }
    /* Android exposes OpenGL ES through EGL, not a desktop OpenGL core profile. */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    if (getenv("BT3_GPU_DEBUG") != NULL) { SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_DEBUG_FLAG); }
    if (getenv("BT3_GL_TRACE") != NULL) { fprintf(stderr, "gl: window made, creating the context\n"); }
    sCtx = SDL_GL_CreateContext(sWindow);
    if (getenv("BT3_GL_TRACE") != NULL) { fprintf(stderr, "gl: context %p (%s)\n", (void *)sCtx, sCtx == NULL ? SDL_GetError() : "ok"); }
    if (sCtx == NULL || !SDL_GL_MakeCurrent(sWindow, sCtx)) {
        fprintf(stderr, "bt3: gl: no OpenGL ES 3.1 context: %s\n", SDL_GetError());
        return 0;
    }
    SDL_GL_SetSwapInterval(Port_Setting("vsync", 0) != 0);
    if (getenv("BT3_GL_TRACE") != NULL) { fprintf(stderr, "gl: current, loading the functions\n"); }
    if (!load_gl()) { return 0; }
    {
        const char *vendor = (const char *)glGetString(GL_VENDOR);
        const char *renderer = (const char *)glGetString(GL_RENDERER);
        const char *version = (const char *)glGetString(GL_VERSION);
        fprintf(stderr, "bt3: GPU adapter: API=OpenGL ES; family=%s; vendor=%s; device=%s; version=%s\n",
                gl_gpu_family(vendor, renderer), vendor != NULL ? vendor : "(not reported)",
                renderer != NULL ? renderer : "(not reported)", version != NULL ? version : "(not reported)");
    }
    sHasIndexed = glEnablei != NULL && glDisablei != NULL && glColorMaski != NULL;
    /* Depth as the Vulkan back end has it: clip-space z in 0..w stored as z / w, and (SDL GPU's default, depth
       clip off) nothing cut at the near and far planes, the depth clamped to 0..1 instead. */
    if (getenv("BT3_GL_NOCLIPCONTROL") == NULL && SDL_GL_ExtensionSupported("GL_ARB_clip_control")) {
        glClipControl = (void (*)(GLenum, GLenum))SDL_GL_GetProcAddress("glClipControl");
    }
    sHasClipControl = glClipControl != NULL;
    if (sHasClipControl) { glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE); }
    if (!sHasIndexed) { fprintf(stderr, "bt3: gl: indexed blend/mask unavailable; using shared-state fallback (the aux byte may be wrong)\n"); }

    sMainProg[0] = make_program(kGsVertGlsl, kGsFragGlsl, "gs", sGsSamplers, 2);
    sMainProg[1] = make_program(kVu0VertGlsl, kGsFragGlsl, "vu0", sGsSamplers, 2);
    sMainProg[2] = make_program(kVu4VertGlsl, kGsFragGlsl, "vu4", sGsSamplers, 2);
    sMainProg[3] = make_program(kVu6VertGlsl, kGsFragGlsl, "vu6", sGsSamplers, 2);
    sMainProg[4] = make_program(kGsVertGlsl, kGsnzFragGlsl, "gs nz", sGsSamplers, 2);
    sMainProg[5] = make_program(kVu0VertGlsl, kGsnzFragGlsl, "vu0 nz", sGsSamplers, 2);
    sMainProg[6] = make_program(kVu4VertGlsl, kGsnzFragGlsl, "vu4 nz", sGsSamplers, 2);
    sMainProg[7] = make_program(kVu6VertGlsl, kGsnzFragGlsl, "vu6 nz", sGsSamplers, 2);
    sMainProg[8] = make_program(kGsVertGlsl, kGswbFragGlsl, "gs wb", sGsSamplers, 2);
    sOutlineProg = make_program(kFxVertGlsl, kOutlineFragGlsl, "outline", sOneSampler, 1);
    sKeyProg = make_program(kFxVertGlsl, kAlphakeyFragGlsl, "alphakey", sOneSampler, 1);
    sDclutProg = make_program(kFxVertGlsl, kDclutFragGlsl, "dclut", sDclutSamplers, 3);
    sPresentProg = make_present_program();

    glGenBuffers(1, &sVboGs);
    glBindBuffer(GL_ARRAY_BUFFER, sVboGs);
    glBufferData(GL_ARRAY_BUFFER, MAX_VERTS * sizeof(Vtx), NULL, GL_STREAM_DRAW);
    glGenVertexArrays(1, &sVaoGs);
    glBindVertexArray(sVaoGs);
    glBindBuffer(GL_ARRAY_BUFFER, sVboGs);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vtx), (void *)12);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(Vtx), (void *)16);

    glGenBuffers(1, &sVboVu);
    glBindBuffer(GL_ARRAY_BUFFER, sVboVu);
    glBufferData(GL_ARRAY_BUFFER, MAX_VU_VERTS * 48, NULL, GL_STREAM_DRAW);
    glGenVertexArrays(1, &sVaoVu);
    glBindVertexArray(sVaoVu);
    glBindBuffer(GL_ARRAY_BUFFER, sVboVu);
    for (i = 0; i < 3; i++) {
        glEnableVertexAttribArray((GLuint)i);
        glVertexAttribPointer((GLuint)i, 4, GL_FLOAT, GL_FALSE, 48, (void *)(uintptr_t)(i * 16));
    }
    /* GLES supports 16-bit element indices. Keep a reusable conversion buffer so ordinary battle frames
       upload half as much index data when their VU vertex stream fits in 16 bits. */
    sVuIdx16 = (uint16_t *)malloc((size_t)MAX_VU_IDX * sizeof(uint16_t));
    glGenBuffers(1, &sIboVu); /* the triangles' indices (gsVuIdx); the binding is part of the vertex array's state */
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sIboVu);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, MAX_VU_IDX * sizeof(uint32_t), NULL, GL_STREAM_DRAW);
    glBindVertexArray(0);

    glGenBuffers(1, &sUboU);
    glBindBuffer(GL_UNIFORM_BUFFER, sUboU);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(Vu0Uniform), NULL, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, sUboU);
    glGenBuffers(1, &sUboParams);
    glBindBuffer(GL_UNIFORM_BUFFER, sUboParams);
    glBufferData(GL_UNIFORM_BUFFER, 80, NULL, GL_DYNAMIC_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, sUboParams);

    for (i = 0; i < 16; i++) {
        int lin = (i & 1) != 0;
        glGenSamplers(1, &sSamplers[i]);
        glSamplerParameteri(sSamplers[i], GL_TEXTURE_MAG_FILTER, lin ? GL_LINEAR : GL_NEAREST);
        /* bit 3: a texture pack's replacement, whose smaller copies (mip levels) may be sampled on 3D geometry */
        glSamplerParameteri(sSamplers[i], GL_TEXTURE_MIN_FILTER, (i & 8) ? GL_LINEAR_MIPMAP_LINEAR : (lin ? GL_LINEAR : GL_NEAREST));
        glSamplerParameteri(sSamplers[i], GL_TEXTURE_WRAP_S, (i & 2) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glSamplerParameteri(sSamplers[i], GL_TEXTURE_WRAP_T, (i & 4) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
    }
    glGenTextures(1, &sWhite);
    glBindTexture(GL_TEXTURE_2D, sWhite);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &white);
    copies_create();
    glGenFramebuffers(1, &sScratchRead);
    glGenFramebuffers(1, &sScratchDraw);

    glDisable(GL_CULL_FACE);
    glEnable(GL_SCISSOR_TEST);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glViewport(0, 0, GS_W * SCALE, GS_H * SCALE);
    /* the overlay (F1's settings, the online window) here too: ImGui's OpenGL3 backend, with the context current */
    if (!Ui_Init(sWindow, NULL, (void *)sCtx, (const char *)glGetString(GL_RENDERER))) {
        fprintf(stderr, "bt3: gl: the settings window is not available\n");
    }
    return 1;
}

/* A failed GL initialization is rolled back while its context is still owned by this thread.
   Destroying the context releases every GL object created during the incomplete setup. */
static void gl_destroy(void) {
    /* Destroying the context releases every GL object, including partial init state. */
    free(sVuIdx16);
    sVuIdx16 = NULL;
    free(sGlFbPixels);
    sGlFbPixels = NULL;
    sGlFbPixelsSize = 0;

    if (sCtx != NULL && sWindow != NULL) SDL_GL_MakeCurrent(sWindow, sCtx);
    /* ImGui's GL objects must be released while this context is current. */
    Ui_Quit();
    if (sCtx != NULL) {
        SDL_GL_DestroyContext(sCtx);
        sCtx = NULL;
    }
    if (sWindow != NULL) {
        GsDraw_WindowDestroy();
        sWindow = NULL;
    }

    memset(sMainProg, 0, sizeof(sMainProg));
    sOutlineProg = sKeyProg = sDclutProg = sPresentProg = 0;
    sVaoGs = sVaoVu = sVboGs = sVboVu = sIboVu = 0;
    memset(sSamplers, 0, sizeof(sSamplers));
    sWhite = sUboU = sUboParams = 0;
    memset(sTgCol, 0, sizeof(sTgCol));
    memset(sTgAux, 0, sizeof(sTgAux));
    memset(sTgDep, 0, sizeof(sTgDep));
    memset(sTgFbo, 0, sizeof(sTgFbo));
    sDateCopy = sAuxCopy = sFeedbackCopy = sScratchRead = sScratchDraw = 0;
    memset(sFbTex, 0, sizeof(sFbTex));
    memset(sFbFbo, 0, sizeof(sFbFbo));
    sPipeCount = 0;
    memset(sPipes, 0, sizeof(sPipes));
    memset(sPipeHash, 0, sizeof(sPipeHash));
}

/* A strip of pre-rendered names (the added stages / songs) as a texture for the overlay (ui.cpp). */
unsigned GsGl_StripTexture(const void *rgba, int w, int h) {
    GLuint id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return (unsigned)id;
}

void GsGl_StripTextureFree(unsigned id) {
    GLuint t = (GLuint)id;
    glDeleteTextures(1, &t);
}

/* ---- the frame ---------------------------------------------------------------------------------- */

/* ---- GPU time of a frame, asynchronous (EXT_disjoint_timer_query, GLES; the Vulkan back end's gpu-alone twin) ----
   Off unless the setting gpu_time_probe (Rendimiento) or BT3_GL_TIMER is on. One frame in four is timed from the draw
   uploads to just before the swap; the answer is read a few frames later, only once the driver says it is ready, so
   nothing waits and the frame is not changed. A disjoint result (clock change, throttling) is dropped. */
#define GLT_SLOTS 4
static void (*sGltGenFn)(int, unsigned *), (*sGltBeginFn)(unsigned, unsigned), (*sGltEndFn)(unsigned), (*sGltGetFn)(unsigned, unsigned, uint64_t *);
static unsigned sGltQ[GLT_SLOTS];
static int sGltBusy[GLT_SLOTS], sGltState = -1; /* -1 not set up, 0 off or missing, 1 on */
static uint64_t sGltSum, sGltMax;
static unsigned sGltN;

static int glt_on(void) {
    if (sGltState < 0) {
        sGltState = 0;
        if ((Port_Setting("gpu_time_probe", 0) != 0 || getenv("BT3_GL_TIMER") != NULL) &&
            SDL_GL_ExtensionSupported("GL_EXT_disjoint_timer_query")) {
            sGltGenFn = (void (*)(int, unsigned *))SDL_GL_GetProcAddress("glGenQueriesEXT");
            sGltBeginFn = (void (*)(unsigned, unsigned))SDL_GL_GetProcAddress("glBeginQueryEXT");
            sGltEndFn = (void (*)(unsigned))SDL_GL_GetProcAddress("glEndQueryEXT");
            sGltGetFn = (void (*)(unsigned, unsigned, uint64_t *))SDL_GL_GetProcAddress("glGetQueryObjectui64vEXT");
            if (sGltGenFn != NULL && sGltBeginFn != NULL && sGltEndFn != NULL && sGltGetFn != NULL) {
                sGltGenFn(GLT_SLOTS, sGltQ);
                sGltState = 1;
                fprintf(stderr, "gpu-gl: timer query on (one frame in 4, read without waiting)\n");
            } else {
                fprintf(stderr, "gpu-gl: timer query functions missing\n");
            }
        } else if (getenv("BT3_GS_VERBOSE") != NULL) {
            fprintf(stderr, "gpu-gl: timer query off (setting off or EXT_disjoint_timer_query not offered)\n");
        }
    }
    return sGltState == 1;
}

static int sGltOpen = -1; /* the slot being timed this frame, -1 none */

static void glt_begin(void) {
    int k;
    sGltOpen = -1;
    if (!glt_on() || (gGsFrame & 3) != 0) { return; }
    for (k = 0; k < GLT_SLOTS; k++) {
        if (!sGltBusy[k]) {
            uint64_t dummy = 0;
            sGltGetFn(0x8FBB, 0, &dummy); /* (reading GL_GPU_DISJOINT_EXT clears the flag before this measurement) */
            sGltBeginFn(0x88BF, sGltQ[k]);
            sGltOpen = k;
            return;
        }
    }
}

static void glt_end(void) {
    if (sGltOpen >= 0) {
        sGltEndFn(0x88BF);
        sGltBusy[sGltOpen] = 1;
        sGltOpen = -1;
    }
}

static void glt_poll(void) {
    int k;
    GLint disjoint = 0;
    if (sGltState != 1) { return; }
    for (k = 0; k < GLT_SLOTS; k++) {
        uint64_t ready = 0, ns = 0;
        if (!sGltBusy[k]) { continue; }
        sGltGetFn(sGltQ[k], 0x8867, &ready);
        if ((uint32_t)ready == 0) { continue; }
        sGltGetFn(sGltQ[k], 0x8866, &ns);
        sGltBusy[k] = 0;
        glGetIntegerv(0x8FBB, &disjoint);
        if (disjoint == 0 && ns != 0) {
            sGltSum += ns;
            if (ns > sGltMax) { sGltMax = ns; }
            sGltN++;
        }
    }
    if (gGsFrame % 120 == 0 && sGltN != 0) {
        fprintf(stderr, "gpu-gl: frame %u: %.2f ms avg, %.2f ms max over %u timed frames\n", gGsFrame,
                (double)sGltSum / sGltN / 1e6, (double)sGltMax / 1e6, sGltN);
        sGltSum = 0; sGltMax = 0; sGltN = 0;
    }
}

static void frame_end(void) {
    /* The GL context is current here; retry before this frame's UI draw and swap. */
    (void)Ui_RetryInit();
    SDL_Event ev;
    int cur = -1, best = -1, i, feedbackFailed = 0;
    int startSelectPending = 0;
    uint32_t n;
    struct { int32_t mode[4]; float misc[4]; float rect[4]; float orig[4]; float extra[4]; } fu, lastFu;
    int haveFu = 0, lastVuUniform = -1;
    GLuint lastVao = 0;

    GsGpu_TitlePoll();
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_EVENT_QUIT) { exit(0); }
        { extern void PortA11y_Event(const SDL_Event *ev); PortA11y_Event(&ev); } /* a11y.c: the repeat key and button */
        {
            int hotkey = PortInput_Hotkey(&ev);
            if (hotkey == 1) { Ui_Toggle(); continue; }
            if (hotkey == 2) { startSelectPending = 1; continue; }
        }
        if (Ui_Event(&ev)) { continue; }
        if (ev.type == SDL_EVENT_KEY_DOWN && ev.key.key == SDLK_ESCAPE) { if (!ev.key.repeat && !Ui_QuitAsk()) { exit(0); } /* (asks first) */ }
    }
    if (gGsFrame != 0 && gGsFrame % 30 == 0) {
        if (GS_VERBOSE_ENABLED) {
            fprintf(stderr, "gpu: frame %u: %u draws, %u vertices, %d targets, %d textures, %d pipelines, %u skipped GS draws, %u native effects\n",
                    gGsFrame, gsDrawCount, gsVertCount + gsVuVertCount, gsTargetCount, gsTexCount, sPipeCount, gsSkipped, gsNative);
        }
        gl_diag_blit_window();
    }
    if (getenv("BT3_GPU_CUT") != NULL && (int)gGsFrame == atoi(getenv("BT3_GPU_CUT")) && strchr(getenv("BT3_GPU_CUT"), ':') != NULL) {
        uint32_t c = (uint32_t)atoi(strchr(getenv("BT3_GPU_CUT"), ':') + 1);
        fprintf(stderr, "cut: frame %u has %u draws, keeping %u\n", gGsFrame, gsDrawCount, c < gsDrawCount ? c : gsDrawCount);
        if (c < gsDrawCount) { gsDrawCount = c; }
    }
    if (getenv("BT3_GPU_TAIL") != NULL && (int)gGsFrame == atoi(getenv("BT3_GPU_TAIL"))) {
        uint32_t k;
        for (k = gsDrawCount > 14 ? gsDrawCount - 14 : 0; k < gsDrawCount; k++) {
            const GsDraw *d = &gsDraws[k];
            fprintf(stderr, "tail: draw %u native %d target %d vu %d first %u count %u pipeline key %08x\n",
                    k, d->native, d->target, d->vu, d->first, d->count, d->native ? 0 : sPipes[d->pipeline].key);
        }
    }

    glt_begin();
    /* These are complete per-frame streams. Re-specifying storage with glBufferData lets the driver
       orphan the previous frame's allocation instead of waiting for the GPU to finish reading it.
       The draw list only references the counts uploaded here; uniform buffers remain on SubData. */
    if (gsVertCount != 0) {
        glBindBuffer(GL_ARRAY_BUFFER, sVboGs);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(gsVertCount * sizeof(Vtx)), gsVerts, GL_STREAM_DRAW);
    }
    if (gsVuVertCount != 0) {
        glBindBuffer(GL_ARRAY_BUFFER, sVboVu);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(gsVuVertCount * 48), gsVuVerts, GL_STREAM_DRAW);
    }
    sVuIndex16 = gsVuVertCount <= 65536u && sVuIdx16 != NULL;
    if (gsVuIdxCount != 0) {
        const void *indices = gsVuIdx;
        size_t indexBytes = sizeof(uint32_t);
        uint32_t k;
        if (sVuIndex16) {
            for (k = 0; k < gsVuIdxCount; k++) {
                sVuIdx16[k] = (uint16_t)gsVuIdx[k];
            }
            indices = sVuIdx16;
            indexBytes = sizeof(uint16_t);
        }
        glBindVertexArray(sVaoVu);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)gsVuIdxCount * indexBytes), indices, GL_STREAM_DRAW);
        glBindVertexArray(0);
    }
    for (i = 0; i < 2; i++) {
        uint32_t *px, x, y, fbp = i ? 0x70 : 0;
        if (!(gGsFbUploads & (1u << i))) { continue; }
        /* glTexSubImage2D consumes client memory before returning, so this
           renderer-thread buffer can be reused for either display buffer. */
        if (!gl_pixels_ensure(&sGlFbPixels, &sGlFbPixelsSize,
                              (size_t)GS_W * GS_H * 4u)) {
            continue;
        }
        px = (uint32_t *)sGlFbPixels;
        if (sFbTex[i] == 0) {
            glGenTextures(1, &sFbTex[i]);
            glBindTexture(GL_TEXTURE_2D, sFbTex[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GS_W, GS_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            glGenFramebuffers(1, &sFbFbo[i]);
            glBindFramebuffer(GL_FRAMEBUFFER, sFbFbo[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sFbTex[i], 0);
        }
        for (y = 0; y < GS_H; y++) {
            for (x = 0; x < GS_W; x++) {
                px[y * GS_W + x] = Gs_VramRead(fbp * 32, 8, 0, x, y) | 0xFF000000u;
            }
        }
        glBindTexture(GL_TEXTURE_2D, sFbTex[i]);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, GS_W, GS_H, GL_RGBA, GL_UNSIGNED_BYTE, px);
    }
    gGsFbUploads = 0;

    glBindVertexArray(sVaoGs);
    lastVao = sVaoGs;
    sCurPipe = -1;
    sCurProgram = 0;
    sCurTex0 = sCurTex1 = sCurTex2 = 0;
    sCurSamp0 = sCurSamp1 = -1;
    haveScissor = 0;
    lastBlendc = -1.0f;
    /* The present draws its full-screen triangle with the scissor test off (see the end of this function); turn it
       back on for the frame's own draws, or every partial scissor (the split screen's halves, the HUD, the
       fighters' shadows) is ignored and the two views overlap across the whole screen. */
    glEnable(GL_SCISSOR_TEST);
    for (n = 0; n < gsDrawCount; n++) {
        const GsDraw *d = &gsDraws[n];
        int shadowStart;
        if (d->native >= 100) {
            GLenum one[1] = {GL_COLOR_ATTACHMENT0};
            if (sFbTex[d->native - 100] == 0) { continue; }
            glDisable(GL_SCISSOR_TEST); /* glBlitFramebuffer honours the scissor test: the copy must be whole */
            glBindFramebuffer(GL_READ_FRAMEBUFFER, sFbFbo[d->native - 100]);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sTgFbo[d->target]);
            glDrawBuffers(1, one);
            glBlitFramebuffer(0, 0, GS_W, GS_H, 0, 0, GS_W * SCALE, GS_H * SCALE, GL_COLOR_BUFFER_BIT, GL_LINEAR);
            gl_diag_blit(0, "framebuffer-upload-blit", d->native, d->target,
                         sFbFbo[d->native - 100], sTgFbo[d->target]);
            glEnable(GL_SCISSOR_TEST);
            haveScissor = 0;
            gsTargets[d->target].cleared = 1;
            cur = -1;
            continue;
        }
        if (d->native == 7) {
            GLenum one[1] = {GL_COLOR_ATTACHMENT0};
            if (d->target < 0 || d->target >= MAX_TARGETS) {
                gl_feedback_copy_failed("target-index", d->target);
                feedbackFailed = 1;
                continue;
            }
            if (!gsTargets[d->target].cleared) {
                gsTargets[d->target].stale = 1;
                gl_feedback_copy_failed("target-not-cleared", d->target);
                feedbackFailed = 1;
                continue;
            }
            if (sFeedbackCopy == 0) {
                gsTargets[d->target].stale = 1;
                gl_feedback_copy_failed("scratch-unavailable", d->target);
                feedbackFailed = 1;
                continue;
            }
            /* Copy the live colour before the following draw samples it. This is ordered between
               the preceding and following draws, and the full surface includes low-resolution corners. */
            glDisable(GL_SCISSOR_TEST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, sTgFbo[d->target]);
            glReadBuffer(GL_COLOR_ATTACHMENT0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sScratchDraw);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sFeedbackCopy, 0);
            glDrawBuffers(1, one);
            if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                fprintf(stderr, "gl-feedback-copy: frame=%u target=%d incomplete scratch framebuffer\n", gGsFrame, d->target);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
                glEnable(GL_SCISSOR_TEST);
                haveScissor = 0;
                cur = -1;
                gsTargets[d->target].stale = 1;
                feedbackFailed = 1;
                continue;
            }
            glBlitFramebuffer(0, 0, GS_W * SCALE, GS_H * SCALE,
                              0, 0, GS_W * SCALE, GS_H * SCALE, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            feedbackFailed = !gl_diag_blit(0, "feedback-color-blit", d->native, d->target,
                                           sTgFbo[d->target], sScratchDraw);
            if (feedbackFailed) {
                gsTargets[d->target].stale = 1;
            }
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            glEnable(GL_SCISSOR_TEST);
            haveScissor = 0;
            cur = -1;
            continue;
        }
        if (d->native == 5 || d->native == 4) {
            GLuint dst = d->native == 5 ? sDateCopy : sAuxCopy;
            GLenum one[1] = {GL_COLOR_ATTACHMENT0};
            int rx = 0, ry = 0, rw = GS_W * SCALE, rh = GS_H * SCALE;
            if (!gsTargets[d->target].cleared) { continue; }
            /* the DATE copy: only what the draws that follow read (gs_draw.c); rows as in the Vulkan back end */
            if (d->native == 5 && !GsDraw_DateRegion(n, &rx, &ry, &rw, &rh)) { continue; }
            /* The copy of the frame's alpha ids (the outline and the DATE passes read it). glBlitFramebuffer is
               clipped by the scissor test, so with a partial scissor in force (the split screen's halves) only
               part of the alpha would be copied and the outline would draw a stale silhouette; turn it off for
               the blit. (Vulkan's copy pass is not affected, which is why only the GL back end showed it.) */
            glDisable(GL_SCISSOR_TEST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, sScratchRead);
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sTgAux[d->target], 0);
            glReadBuffer(GL_COLOR_ATTACHMENT0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sScratchDraw);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dst, 0);
            glDrawBuffers(1, one);
            glBlitFramebuffer(rx, ry, rx + rw, ry + rh, rx, ry, rx + rw, ry + rh, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            gl_diag_blit(1, d->native == 5 ? "date-aux-blit" : "alpha-aux-blit", d->native, d->target,
                         sScratchRead, sScratchDraw);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            glEnable(GL_SCISSOR_TEST);
            haveScissor = 0;
            cur = -1;
            continue;
        }
        if (d->native == 3) {
            float params[4] = {(float)d->src, d->misc[0], 0.0f, 0.0f};
            if (!gsTargets[d->target].cleared) { continue; }
            if (cur != d->target) { bind_target(d->target, 0); cur = d->target; }
            set_pipe(d->pipeline);
            set_textures(sTgDep[d->target], 6, sAuxCopy, 6, (GLuint)d->tex, 6);
            set_params(params, 16);
            haveFu = 0; /* the Params block now holds this pass's: the next primitive sends its own again */
            if (d->blendc != lastBlendc) { glBlendColor(d->blendc, d->blendc, d->blendc, d->blendc); lastBlendc = d->blendc; }
            set_scissor(d->scissor);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            continue;
        }
        if (d->native) {
            float params[4];
            if (!gsTargets[d->target].cleared) { continue; }
            if (cur != d->target) { bind_target(d->target, 0); cur = d->target; }
            set_native(d->native);
            set_textures(sAuxCopy, 6, 0, 6, 0, 6);
            extern int Port_PageAspectMilli(void); /* plat_stub.c: the shape of the page shown now */
            params[0] = 1333.333f / (float)Port_PageAspectMilli() / (float)GS_W; /* one PS2 pixel across, as wide as at 4:3 (outline.frag) */
            params[1] = 1.0f / (float)GS_H;
            params[2] = 100.0f / 255.0f;
            params[3] = getenv("BT3_FX_DEBUG") != NULL ? 1.0f : 0.0f;
            set_params(params, 16);
            haveFu = 0;
            set_scissor(d->scissor);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            continue;
        }
        if (feedbackFailed) {
            feedbackFailed = 0;
            continue; /* the copy failed: never sample an older scratch image */
        }
        /* an ordinary primitive */
        shadowStart = sPipes[d->pipeline].shadow &&
            (n == 0 || gsDraws[n - 1].native || gsDraws[n - 1].target != d->target ||
             !sPipes[gsDraws[n - 1].pipeline].shadow);
        if (cur != d->target) {
            bind_target(d->target, !gsTargets[d->target].cleared);
            gsTargets[d->target].cleared = 1;
            cur = d->target;
            haveFu = 0;
            sCurPipe = -1;
            haveScissor = 0;
        } else if (!gsTargets[d->target].cleared) {
            gsTargets[d->target].cleared = 1;
        }
        if (shadowStart) {
            /* One bit per pixel blocks every later triangle of this flat-shadow run. */
            glDisable(GL_SCISSOR_TEST);
            glStencilMask(0xff);
            glClearStencil(0);
            glClear(GL_STENCIL_BUFFER_BIT);
            glEnable(GL_SCISSOR_TEST);
            haveScissor = 0;
        }
        set_pipe(d->pipeline);
        if (lastVao != (d->vu ? sVaoVu : sVaoGs)) {
            lastVao = d->vu ? sVaoVu : sVaoGs;
            glBindVertexArray(lastVao);
        }
        /* Consecutive VU draws often reuse the same immutable per-frame constants. The UBO
           remains bound at slot 0, so avoid uploading identical data again until its index changes. */
        if (d->vu && (int)d->uniform != lastVuUniform) {
            set_uniform_u(&gsVuUni[d->uniform]);
            lastVuUniform = (int)d->uniform;
        }
        memset(&fu, 0, sizeof(fu));
        memcpy(fu.mode, d->mode, sizeof(fu.mode));
        memcpy(fu.misc, d->misc, sizeof(fu.misc));
        memcpy(fu.rect, d->rect, sizeof(fu.rect));
        memcpy(fu.orig, d->orig, sizeof(fu.orig));
        fu.extra[0] = d->vu ? (gsVuUni[d->uniform].misc[2] > 0.0f ? gsVuUni[d->uniform].misc[2] : 0.0f) : gsZMax;
        fu.extra[1] = (sPipes[d->pipeline].key & (1u << 9)) ? 1.0f : 0.0f; /* the source scaled by its alpha */
        if (!haveFu || memcmp(&fu, &lastFu, sizeof(fu)) != 0) {
            set_params(&fu, sizeof(fu));
            memcpy(&lastFu, &fu, sizeof(fu));
            haveFu = 1;
        }
        set_textures((GLuint)d->tex, d->sampler, sDateCopy, 6, 0, 6);
        if (d->blendc != lastBlendc) { glBlendColor(d->blendc, d->blendc, d->blendc, d->blendc); lastBlendc = d->blendc; }
        set_scissor(d->scissor);
        if (d->vu && sPipes[d->pipeline].topo == 2) {
            glDrawArrays(GL_TRIANGLE_STRIP, (GLint)d->first, (GLsizei)d->count);
        } else if (d->vu) {
            glDrawElements(GL_TRIANGLES, (GLsizei)d->count, sVuIndex16 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT,
                           (const void *)(uintptr_t)(d->first * (sVuIndex16 ? sizeof(uint16_t) : sizeof(uint32_t))));
        } else {
            glDrawArrays(sPipes[d->pipeline].topo == 0 ? GL_TRIANGLES : sPipes[d->pipeline].topo == 1 ? GL_LINES : GL_POINTS, (GLint)d->first, (GLsizei)d->count);
        }
    }

    /* the shown buffer: the one sceGsSwapDBuff set up for this frame, else the first target */
    best = gGsMainFbp >= 0 ? GsDraw_TargetGet((uint32_t)gGsMainFbp, 0) : -1;
    for (i = 0; best < 0 && i < gsTargetCount; i++) { best = i; }
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_STENCIL_TEST);
    {
        int sw, sh;
        SDL_GetWindowSize(sWindow, &sw, &sh);
        SDL_GetWindowSizeInPixels(sWindow, &sw, &sh); /* the drawable's real pixels (differs from the window on HiDPI / fullscreen) */
        glViewport(0, 0, sw, sh);
        glDisable(GL_SCISSOR_TEST);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST);
        if (best >= 0 && gsTargets[best].cleared) {
            extern int Port_PageAspectMilli(void); /* plat_stub.c: 4:3 while the menus run, if asked for */
            float want = (float)Port_PageAspectMilli() / 1000.0f;
            int w = sw, h = sh, dx, dy;
            if ((float)sw > (float)sh * want) { w = (int)((float)sh * want + 0.5f); } else { h = (int)((float)sw / want + 0.5f); }
            dx = (sw - w) / 2;
            dy = (sh - h) / 2;
            if (getenv("BT3_GS_VERBOSE") != NULL) {
                int ww, wh;
                SDL_GetWindowSize(sWindow, &ww, &wh);
                fprintf(stderr, "gl: present window %dx%d pixels %dx%d aspect %d -> picture %dx%d at (%d,%d)\n", ww, wh, sw, sh, Port_AspectMilli(), w, h, dx, dy);
            }
            {   /* where the picture is in the window, for the overlay's stage and song names (ui.cpp), counted from
                   the top as the overlay does */
                extern volatile int gUiPresentX, gUiPresentY, gUiPresentW, gUiPresentH;
                gUiPresentX = dx;
                gUiPresentY = sh - dy - h;
                gUiPresentW = w;
                gUiPresentH = h;
            }
            glViewport(dx, dy, w, h);
            glDisable(GL_SCISSOR_TEST);
            glDisable(GL_DEPTH_TEST);
            glDisable(GL_BLEND);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            sCurBlendKey = -1;
            sCurMaskKey = -1;
            glUseProgram(sPresentProg);
            glBindVertexArray(sVaoGs); /* core profile needs a bound VAO to draw (the present uses no attributes) */
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, sTgCol[best]);
            glBindSampler(0, sSamplers[7]); /* linear, clamped */
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
    }
    /* BT3_GL_WINSHOT=<n>: dump the window's own framebuffer every n frames (what the user sees) */
    if (getenv("BT3_GL_WINSHOT") != NULL && atoi(getenv("BT3_GL_WINSHOT")) > 0 && (int)gGsFrame % atoi(getenv("BT3_GL_WINSHOT")) == 0) {
        int sw, sh, x, y;
        uint8_t *wp;
        char nm[64];
        FILE *wf;
        SDL_GetWindowSize(sWindow, &sw, &sh);
        if (sw > 0 && sh > 0 && (size_t)sw <= SIZE_MAX / (size_t)sh / 4u &&
            gl_pixels_ensure(&sGlShotPixels, &sGlShotPixelsSize, (size_t)sw * (size_t)sh * 4u)) {
            wp = sGlShotPixels;
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            glReadBuffer(GL_BACK);
            glPixelStorei(GL_PACK_ALIGNMENT, 1);
            glReadPixels(0, 0, sw, sh, GL_RGBA, GL_UNSIGNED_BYTE, wp);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            snprintf(nm, sizeof(nm), "port/build/shots/window_%05u.ppm", gGsFrame);
            wf = fopen(nm, "wb");
            if (wf != NULL) {
                fprintf(wf, "P6\n%d %d\n255\n", sw, sh);
                for (y = sh - 1; y >= 0; y--) {
                    for (x = 0; x < sw; x++) { fwrite(&wp[((size_t)y * (size_t)sw + (size_t)x) * 4u], 1, 3, wf); }
                }
                fclose(wf);
            }
        }
    }
    /* Apply the menu request only after the game's OpenGL scene has been presented.
       This keeps UI state changes out of the event-polling / scene-render portion of the frame. */
    if (startSelectPending) { Ui_StartSelectToggle(); }
    Ui_DrawGL(); /* the overlay, over the presented picture */
    /* The UI renderer owns its GL state and may change blend/mask settings. */
    sCurBlendKey = -1;
    sCurMaskKey = -1;
    glt_end();
    SDL_GL_SwapWindow(sWindow);
    glt_poll();
    if (getenv("BT3_GS_VERBOSE") != NULL) {
        GLenum e = glGetError();
        if (e != GL_NO_ERROR) { fprintf(stderr, "bt3: gl: frame error 0x%x\n", e); }
    }

    /* BT3_SHOT=<n>: read the shown buffer back to port/build/shots/gpu_NNNNN.ppm (rows come back in texture
       order: the first row is the scene's top, as in the Vulkan back end's download) */
    {
        static int every = -1;
        if (every < 0) { every = getenv("BT3_SHOT") != NULL ? atoi(getenv("BT3_SHOT")) : 0; }
        if (every > 0 && gGsFrame % (unsigned)every == 0 && best >= 0 && gsTargets[best].cleared &&
            (getenv("BT3_SHOT_FROM") == NULL || (int)gGsFrame >= atoi(getenv("BT3_SHOT_FROM"))) &&
            (getenv("BT3_SHOT_TO") == NULL || (int)gGsFrame <= atoi(getenv("BT3_SHOT_TO")))) {
            GLsizei w = 512 * SCALE, h = 448 * SCALE;
            int aux = getenv("BT3_SHOT_AUX") != NULL;
            size_t pixelBytes = (size_t)w * (size_t)h * (aux ? 1u : 4u);
            uint8_t *px;
            char name[64];
            FILE *fp;
            if (w > 0 && h > 0 && gl_pixels_ensure(&sGlShotPixels, &sGlShotPixelsSize, pixelBytes)) {
                px = sGlShotPixels;
                glBindFramebuffer(GL_READ_FRAMEBUFFER, sTgFbo[best]);
                glReadBuffer(aux ? GL_COLOR_ATTACHMENT1 : GL_COLOR_ATTACHMENT0);
                glPixelStorei(GL_PACK_ALIGNMENT, 1);
                glReadPixels(0, 0, w, h, aux ? GL_RED : GL_RGBA, GL_UNSIGNED_BYTE, px);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
                snprintf(name, sizeof(name), "port/build/shots/gpu_%05u.ppm", gGsFrame);
                fp = fopen(name, "wb");
                if (fp != NULL) {
                    fprintf(fp, "P6\n%d %d\n255\n", w, h);
                    for (i = 0; i < h; i++) {
                        uint32_t x;
                        for (x = 0; x < (uint32_t)w; x++) {
                            if (aux) {
                                uint8_t v = px[(size_t)i * (size_t)w + x], t[3] = {(uint8_t)(v * 16), (uint8_t)(v * 16), v};
                                fwrite(t, 1, 3, fp);
                            } else {
                                fwrite(&px[((size_t)i * (size_t)w + x) * 4u], 1, 3, fp);
                            }
                        }
                    }
                    fclose(fp);
                }
            }
        }
    }

    for (i = 0; i < gsTargetCount; i++) { gsTargets[i].draws = 0; }
    gsVertCount = 0;
    gsVuVertCount = 0;
    gsVuIdxCount = 0;
    gsVuUniCount = 0;
    gsDrawCount = 0;
    gsAnchor = 0;
    gsSkipped = 0;
    gsNative = 0;
}

/* Target i's picture, reduced to the GS's 512 x 448 (as the Vulkan back end's). */
static int gl_target_read(int i, uint8_t *rgba) {
    GLsizei w = 512 * SCALE, h = 448 * SCALE; /* (the picture's part of the target, as the screenshot's) */
    uint8_t *px;
    int x, y;
    size_t required = (size_t)w * (size_t)h * 4u;

    if (sTgFbo[i] == 0 || w <= 0 || h <= 0) {
        return 0;
    }
    pthread_mutex_lock(&sGlReadPixelsLock);
    if (!gl_pixels_ensure(&sGlReadPixels, &sGlReadPixelsSize, required)) {
        pthread_mutex_unlock(&sGlReadPixelsLock);
        return 0;
    }
    px = sGlReadPixels;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, sTgFbo[i]);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    for (y = 0; y < 448; y++) { /* (rows come back in texture order: the first is the scene's top) */
        for (x = 0; x < 512; x++) {
            memcpy(rgba + (y * 512 + x) * 4, px + ((size_t)((y + 0.5f) * SCALE) * w + (size_t)((x + 0.5f) * SCALE)) * 4, 4);
        }
    }
    pthread_mutex_unlock(&sGlReadPixelsLock);
    return 1;
}

static void gl_target_copy(int src, int dst) {
    GLenum one[1] = {GL_COLOR_ATTACHMENT0};
    if (sTgCol[src] == 0 || sTgCol[dst] == 0) {
        return;
    }
    glDisable(GL_SCISSOR_TEST); /* (the copy must be whole; frame_end sets its own state when it runs) */
    glBindFramebuffer(GL_READ_FRAMEBUFFER, sScratchRead);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sTgCol[src], 0);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sScratchDraw);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sTgCol[dst], 0);
    glDrawBuffers(1, one);
    glBlitFramebuffer(0, 0, GS_W * SCALE, GS_H * SCALE, 0, 0, GS_W * SCALE, GS_H * SCALE, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl_diag_blit(2, "render-target-copy", -1, dst, sScratchRead, sScratchDraw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
}

GsBackend sGlBackend = {
    "opengl",
    gl_init,
    gl_destroy,
    frame_end,
    scale_changed,
    white_tex,
    tex_create,
    tex_format_supported,
    tex_upload,
    tex_upload_borrowed,
    tex_destroy,
    tex_slots_left,
    tex_uploads_pending,
    target_ensure,
    target_drop,
    target_color,
    target_aux,
    target_depth,
    pipe_get,
    gl_target_read,
    gl_target_copy,
    feedback_tex,
};
