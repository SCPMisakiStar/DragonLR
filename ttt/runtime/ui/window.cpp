#include "psp.h"
#include "perf.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#if defined(__ANDROID__)
#include <SDL3/SDL.h>
#include <GLES3/gl3.h>
#include "../../android/gles_presenter.h"
#include "../../android/touch_controls.h"
#include "../../android/touch_overlay_gl.h"
#include "../../android/vulkan_presenter.h"
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <cmath>
#endif

// Ventana nativa y teclado. En Windows usa Win32 directo, sin dependencias que instalar.
// En cualquier otro sistema queda como funciones vacias para que el modo sin ventana siga compilando.

static std::vector<uint32_t> lienzo((size_t)480 * 272);
static int lien_w = 480, lien_h = 272;
static uint32_t* pixeles = lienzo.data();
static int escala = 2;
int psp_scale_refine(const char* vendor, const char* renderer);
static bool abierta = false;

#ifdef _WIN32
extern "C" __declspec(dllimport) unsigned __stdcall timeBeginPeriod(unsigned);
#include <windows.h>
#define TTT_GL_IMPL
#include "gpu/gl.h"

// los drivers buscan estos simbolos exportados para asignar la GPU dedicada en equipos hibridos
extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

static HWND ventana = nullptr;
static BITMAPINFO info;
static uint32_t botones = 0;
static int cli_w = 480 * 2, cli_h = 272 * 2;
static bool completa = false;
static RECT antes_completa;
static LONG estilo_antes = 0;
static int vista_var = -1;

// TTT_FIT: 0 bandas negras sin deformar, 1 estirar a la ventana, 2 llenar ampliando el campo 3D
static int modo_vista() {
    if (vista_var < 0) { const char* e = getenv("TTT_FIT"); vista_var = e ? atoi(e) : 2; }
    return vista_var;
}

// rectangulo de destino segun el modo
static void destino_en(int cw, int ch, int* dx, int* dy, int* dw, int* dh) {
    if (modo_vista() != 0) { *dx = 0; *dy = 0; *dw = cw; *dh = ch; return; }
    double a = 480.0 / 272.0;
    int w = cw, h = (int)(cw / a + 0.5);
    if (h > ch) { h = ch; w = (int)(ch * a + 0.5); }
    *dw = w; *dh = h;
    *dx = (cw - w) / 2; *dy = (ch - h) / 2;
}
static void destino(int* dx, int* dy, int* dw, int* dh) { destino_en(cli_w, cli_h, dx, dy, dw, dh); }

// el escalado lo hace el propio runtime y el blit va 1 a 1:
// dejarselo a StretchDIBits costaba 80 ms por cuadro a 1920x1200
static std::vector<uint32_t> buf_esc;
static std::vector<int> mapa_x;
static BITMAPINFO info_esc;
static int esc_w = 0, esc_h = 0, esc_lw = 0, esc_lh = 0;
static bool limpiar_fondo = true;

static void escalar(int dw, int dh) {
    if (dw != esc_w || dh != esc_h || lien_w != esc_lw || lien_h != esc_lh) {
        esc_w = dw; esc_h = dh; esc_lw = lien_w; esc_lh = lien_h;
        buf_esc.resize((size_t)dw * dh);
        mapa_x.resize(dw);
        for (int x = 0; x < dw; x++) mapa_x[x] = (int)((int64_t)x * lien_w / dw);
        memset(&info_esc, 0, sizeof(info_esc));
        info_esc.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info_esc.bmiHeader.biWidth = dw;
        info_esc.bmiHeader.biHeight = -dh;
        info_esc.bmiHeader.biPlanes = 1;
        info_esc.bmiHeader.biBitCount = 32;
        info_esc.bmiHeader.biCompression = BI_RGB;
    }
    const int* mx = mapa_x.data();
    uint32_t* d = buf_esc.data();
    for (int y = 0; y < dh; y++) {
        const uint32_t* f = pixeles + (size_t)((int64_t)y * lien_h / dh) * lien_w;
        uint32_t* o = d + (size_t)y * dw;
        for (int x = 0; x < dw; x++) o[x] = f[mx[x]];
    }
}

static void pintar_en(HDC dc) {
    int dx, dy, dw, dh;
    destino(&dx, &dy, &dw, &dh);
    if (dw < 1 || dh < 1) return;
    if (limpiar_fondo) {
        limpiar_fondo = false;
        RECT r = {0, 0, cli_w, cli_h};
        FillRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
    }
    info.bmiHeader.biWidth = lien_w;
    info.bmiHeader.biHeight = -lien_h;
    if (dw == lien_w && dh == lien_h) {
        SetDIBitsToDevice(dc, dx, dy, lien_w, lien_h, 0, 0, 0, lien_h, pixeles, &info, DIB_RGB_COLORS);
        return;
    }
    escalar(dw, dh);
    SetDIBitsToDevice(dc, dx, dy, dw, dh, 0, 0, 0, dh, buf_esc.data(), &info_esc, DIB_RGB_COLORS);
}

// presentacion por GPU: el lienzo sube como textura y se pinta un triangulo que cubre la ventana
static bool usar_gl = false;
static GLuint tex_gl = 0, prog_gl = 0, vao_gl = 0;
static int tex_w = 0, tex_h = 0, filtro_var = -1;
static GLuint tex_ext = 0;
static float ext_su = 1.0f, ext_sv = 1.0f;
static int ext_tw = 0, ext_th = 0;
static GLsync valla_ext = nullptr;
static int repetir_n = 1;
static LARGE_INTEGER frec_rep = {}, t_rep = {};
// smooth motion: the in-between picture shown half a game frame before (mode 1) or after (mode 2) the real one
static GLuint tex_mid = 0; static int mid_mode = 0; static bool mid_pend = false, mid_show = false;
static double mid_due = 0, mid_prev = 0, mid_per = 1.0 / 30.0, mid_lat = 0, mid_lmax = 0; static int mid_n = 0;
static GLint u_escuv = -1, u_tamtex = -1, u_razon = -1, u_nitidez = -1, u_modo = -1, u_tramo = -1, u_velo = -1;

// TTT_FILTER: 0 vecino, 1 bilineal, 2 caja al reducir y Catmull-Rom al ampliar
static int filtro_modo() {
    if (filtro_var < 0) { const char* e = getenv("TTT_FILTER"); filtro_var = e ? atoi(e) : 2; }
    return filtro_var;
}
// TTT_PRES_FAST: 1 (default) Catmull-Rom with 9 bilinear taps, 0 = the 16-tap loop
static int pres_fast_v = -1;
static bool pres_fast() { if (pres_fast_v < 0) { const char* e = getenv("TTT_PRES_FAST"); pres_fast_v = !(e && *e == '0'); } return pres_fast_v > 0; }
static int filtro_gl() { return filtro_modo() == 0 ? GL_NEAREST : GL_LINEAR; }

static float nitidez_var = -1.0f;
static float sharpness() {
    if (nitidez_var < 0.0f) { const char* e = getenv("TTT_SHARPNESS"); nitidez_var = e ? (float)atof(e) : 0.0f; }
    return nitidez_var;
}

static const char* VS_PRES =
    "#version 330 core\n"
    "out vec2 uv;\n"
    "void main(){\n"
    "  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "  uv = vec2(p.x, 1.0 - p.y);\n"
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char* FS_PRES =
    "#version 330 core\n"
    "in vec2 uv;\n"
    "uniform sampler2D lienzo;\n"
    "uniform vec2 esc_uv;\n"
    "uniform vec2 tam_tex;\n"
    "uniform vec2 razon;\n"
    "uniform float nitidez;\n"
    "uniform int modo;\n"
    "uniform vec2 tramo;\n"
    "uniform float velo;\n"
    "out vec4 salida;\n"
    "vec3 tap(vec2 t){ return texture(lienzo, clamp(t, vec2(0.5), esc_uv * tam_tex - vec2(0.5)) / tam_tex).rgb; }\n"
    "float cr(float x){ x = abs(x);\n"
    "  if (x < 1.0) return 1.5*x*x*x - 2.5*x*x + 1.0;\n"
    "  if (x < 2.0) return -0.5*x*x*x + 2.5*x*x - 4.0*x + 2.0;\n"
    "  return 0.0; }\n"
    "void main(){\n"
    "  vec2 u2 = vec2(tramo.x + uv.x * tramo.y, uv.y);\n"
    "  vec2 tc = u2 * esc_uv * tam_tex;\n"
    "  vec3 c;\n"
    "  if (modo < 2) { c = texture(lienzo, u2 * esc_uv).rgb; }\n"
    "  else if (razon.x > 1.25 || razon.y > 1.25) {\n"
    "    int nx = int(min(ceil(razon.x), 4.0)), ny = int(min(ceil(razon.y), 4.0));\n"
    "    vec2 paso = razon / vec2(float(nx), float(ny));\n"
    "    vec2 base = tc - razon * 0.5 + paso * 0.5;\n"
    "    c = vec3(0.0);\n"
    "    for (int y = 0; y < ny; y++) for (int x = 0; x < nx; x++)\n"
    "      c += tap(base + vec2(float(x), float(y)) * paso);\n"
    "    c /= float(nx * ny);\n"
    "  } else if (modo == 3) {\n"
    "    vec2 tp = floor(tc - 0.5) + 0.5; vec2 f = tc - tp;\n"
    "    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f);\n"
    "    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f);\n"
    "    vec2 w12 = w1 + w2, t0 = tp - 1.0, t3 = tp + 2.0, t12 = tp + w2 / w12;\n"
    "    c = (tap(vec2(t0.x, t0.y)) * w0.x + tap(vec2(t12.x, t0.y)) * w12.x + tap(vec2(t3.x, t0.y)) * w3.x) * w0.y\n"
    "      + (tap(vec2(t0.x, t12.y)) * w0.x + tap(t12) * w12.x + tap(vec2(t3.x, t12.y)) * w3.x) * w12.y\n"
    "      + (tap(vec2(t0.x, t3.y)) * w0.x + tap(vec2(t12.x, t3.y)) * w12.x + tap(vec2(t3.x, t3.y)) * w3.x) * w3.y;\n"
    "  } else {\n"
    "    vec2 p = tc - 0.5; vec2 f = fract(p); vec2 b = floor(p);\n"
    "    c = vec3(0.0); float suma = 0.0;\n"
    "    for (int y = -1; y <= 2; y++) for (int x = -1; x <= 2; x++) {\n"
    "      float w = cr(float(x) - f.x) * cr(float(y) - f.y);\n"
    "      c += tap(b + vec2(float(x), float(y)) + 0.5) * w; suma += w; }\n"
    "    c /= suma;\n"
    "  }\n"
    "  if (nitidez > 0.0) {\n"
    "    vec2 d = max(razon, vec2(1.0));\n"
    "    vec3 n = (tap(tc + vec2(d.x, 0.0)) + tap(tc - vec2(d.x, 0.0))\n"
    "            + tap(tc + vec2(0.0, d.y)) + tap(tc - vec2(0.0, d.y))) * 0.25;\n"
    "    c = clamp(c + (c - n) * nitidez, 0.0, 1.0);\n"
    "  }\n"
    "  if (velo > 0.0) {\n"
    "    vec2 d = vec2(esc_uv.x * tam_tex.x * 0.0025);\n"
    "    vec3 b = vec3(0.0);\n"
    "    for (int y = -4; y <= 4; y++) for (int x = -4; x <= 4; x++) b += tap(tc + vec2(float(x), float(y)) * d);\n"
    "    c = mix(c, b / 81.0 * 0.4, velo);\n"
    "  }\n"
    "  salida = vec4(clamp(c, 0.0, 1.0), 1.0);\n"
    "}\n";

static bool gl_recursos() {
    prog_gl = gl_program(VS_PRES, FS_PRES);
    if (!prog_gl) return false;
    glGenVertexArrays(1, &vao_gl);
    glGenTextures(1, &tex_gl);
    glBindTexture(GL_TEXTURE_2D, tex_gl);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filtro_gl());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filtro_gl());
    glUseProgram(prog_gl);
    glUniform1i(glGetUniformLocation(prog_gl, "lienzo"), 0);
    u_escuv = glGetUniformLocation(prog_gl, "esc_uv");
    u_tamtex = glGetUniformLocation(prog_gl, "tam_tex");
    u_razon = glGetUniformLocation(prog_gl, "razon");
    u_nitidez = glGetUniformLocation(prog_gl, "nitidez");
    u_modo = glGetUniformLocation(prog_gl, "modo");
    u_tramo = glGetUniformLocation(prog_gl, "tramo");
    u_velo = glGetUniformLocation(prog_gl, "velo");
    glUniform1f(u_velo, 0.0f);
    glUniform2f(u_escuv, 1.0f, 1.0f);
    glUniform2f(u_tramo, 0.0f, 1.0f);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    return true;
}

static void osk_dibujar(int dx, int dy, int dw, int dh);
static void ov_draw(int cw, int ch);
static void fps_draw(int cw, int ch);
static void ck_draw(int cw, int ch);
static void ck_key(WPARAM w);
static int busy_now();
static void busy_dibujar(int dx, int dy, int dw, int dh);

// TTT_LATENCY=1: tiempos de la ruta mando -> pantalla; resumen cada 300 cuadros y la secuencia de 4 cuadros
static int lat_on = -1;
static double lat_muestra = 0, lat_pad = -1, lat_fb = -1, lat_fb_pad = -1, lat_espera = -1;
static bool lat_pend = false;
static int lat_lect = 0, lat_cuadros = 0, lat_total = 0;
static double lat_s[7], lat_m[7];
static int lat_n[7];

static double lat_ms() {
    static LARGE_INTEGER f = {};
    LARGE_INTEGER t;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)f.QuadPart;
}

static bool lat_activa() {
    if (lat_on < 0) { const char* e = getenv("TTT_LATENCY"); lat_on = e ? atoi(e) : 0; }
    return lat_on > 0;
}

static void lat_sumar(int i, double v) { lat_s[i] += v; if (v > lat_m[i]) lat_m[i] = v; lat_n[i]++; }

static void lat_traza(const char* que, int hilo) {
    if (lat_total >= 600 && lat_total < 604) printf("latency: cuadro %d %10.2f ms %s (hilo %d)\n", lat_total, lat_ms(), que, hilo);
}

// tipo 0 lectura del mando, 1 SetFrameBuf, 2 inicio de la espera de vblank, 3 fin de la espera, 4 retraso de lectura (hilo = us)
void psp_window_lat(int tipo, int hilo) {
    if (!lat_activa()) return;
    double t = lat_ms();
    if (tipo == 0) { lat_traza("lectura del mando", hilo); lat_lect++; if (lat_pad < 0) { lat_pad = t; lat_sumar(0, t - lat_muestra); } }
    else if (tipo == 1) { lat_traza("SetFrameBuf", hilo); if (lat_pad >= 0) lat_sumar(1, t - lat_pad); lat_fb = t; lat_fb_pad = lat_pad; lat_pad = -1; lat_pend = true; lat_total++; }
    else if (tipo == 2) { lat_traza("espera de vblank, inicio", hilo); lat_espera = t; }
    else if (tipo == 3) { lat_traza("espera de vblank, fin", hilo); if (lat_espera >= 0) lat_sumar(5, t - lat_espera); lat_espera = -1; }
    else if (tipo == 4) { lat_traza("retraso de lectura", hilo); lat_sumar(6, hilo / 1000.0); }
}

static void lat_swap(bool antes) {
    if (lat_on <= 0 || !lat_pend) return;
    double t = lat_ms();
    if (antes) { lat_traza("pintar", -1); lat_sumar(2, t - lat_fb); return; }
    lat_traza("SwapBuffers", -1);
    lat_sumar(3, t - lat_fb);
    if (lat_fb_pad >= 0) lat_sumar(4, t - lat_fb_pad);
    lat_pend = false;
    if (++lat_cuadros < 300) return;
    static const char* nom[7] = {"muestra->lectura", "lectura->SetFrameBuf", "SetFrameBuf->pintar", "SetFrameBuf->Swap", "lectura->Swap", "espera vblank", "retraso de lectura"};
    printf("latency: %d cuadros, %.1f lecturas por cuadro", lat_cuadros, (double)lat_lect / lat_cuadros);
    for (int i = 0; i < 7; i++) printf(" | %s %.2f/%.2f", nom[i], lat_n[i] ? lat_s[i] / lat_n[i] : 0.0, lat_m[i]);
    printf(" ms\n");
    fflush(stdout);
    lat_cuadros = lat_lect = 0;
    memset(lat_s, 0, sizeof(lat_s)); memset(lat_m, 0, sizeof(lat_m)); memset(lat_n, 0, sizeof(lat_n));
}

// two screens (local multiplayer, 2 views): L1+R1+L3 (LB+RB+LS) on any controller or Ctrl+F11 sends player 2's view to a second monitor
void psp_gpu_dual(int on);
int psp_gpu_split2();
static HWND dual_w = nullptr;
static HDC dual_dc = nullptr;
static int dual_cw = 1, dual_ch = 1;
static unsigned dual_ms = 0;
static bool dual_fs = false;
static GLuint tex_dual = 0;
static void notice_show();
static void alternar_completa();

// TTT_PRES_SEP: 1 (default) Catmull-Rom in passes (sharpen and horizontal at the source height, vertical on screen), 0 = one pass
static int sp_var = -1, sp_ok = -1, sp_w[2] = {0, 0}, sp_h[2] = {0, 0};
static GLuint sp_prog[3], sp_fbo[2], sp_tex[2];
static GLint sp_ua[2], sp_ub[3], sp_uc;
static const char* SP_FS_A =
    "#version 330 core\n"
    "uniform sampler2D src; uniform vec2 limf; uniform float s;\n"
    "out vec4 o;\n"
    "vec3 f(ivec2 p){ return texelFetch(src, clamp(p, ivec2(0), ivec2(limf) - 1), 0).rgb; }\n"
    "void main(){ ivec2 p = ivec2(gl_FragCoord.xy); vec3 c = f(p);\n"
    "  vec3 n = (f(p + ivec2(1, 0)) + f(p - ivec2(1, 0)) + f(p + ivec2(0, 1)) + f(p - ivec2(0, 1))) * 0.25;\n"
    "  o = vec4(c + (c - n) * s, 1.0); }\n";
static const char* SP_FS_B =
    "#version 330 core\n"
    "uniform sampler2D src; uniform vec2 lim; uniform vec2 tsz; uniform float ow;\n"
    "out vec4 o;\n"
    "vec3 L(float x, float y){ return texture(src, vec2(clamp(x, 0.5, lim.x - 0.5), y) / tsz).rgb; }\n"
    "void main(){ float t = gl_FragCoord.x / ow * lim.x, y = gl_FragCoord.y;\n"
    "  float tp = floor(t - 0.5) + 0.5, f = t - tp;\n"
    "  float w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w12 = w1 + w2;\n"
    "  o = vec4(L(tp - 1.0, y) * w0 + L(tp + w2 / w12, y) * w12 + L(tp + 2.0, y) * w3, 1.0); }\n";
static const char* SP_FS_C =
    "#version 330 core\n"
    "in vec2 uv; uniform sampler2D src; uniform vec2 bsz;\n"
    "out vec4 o;\n"
    "vec3 L(float y){ return texture(src, vec2(uv.x, clamp(y, 0.5, bsz.y - 0.5) / bsz.y)).rgb; }\n"
    "void main(){ float t = uv.y * bsz.y;\n"
    "  float tp = floor(t - 0.5) + 0.5, f = t - tp;\n"
    "  float w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f), w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w12 = w1 + w2;\n"
    "  o = vec4(clamp(L(tp - 1.0) * w0 + L(tp + w2 / w12) * w12 + L(tp + 2.0) * w3, 0.0, 1.0), 1.0); }\n";
static bool sp_on() {
    if (sp_var < 0) { const char* e = getenv("TTT_PRES_SEP"); sp_var = !(e && *e == '0'); }
    if (!sp_var) return false;
    if (sp_ok < 0) {
        sp_ok = 0;
        const char* fs[3] = {SP_FS_A, SP_FS_B, SP_FS_C};
        for (int k = 0; k < 3; k++) { sp_prog[k] = gl_program(VS_PRES, fs[k]); if (!sp_prog[k]) { printf("presentacion: filtro por pasadas no disponible\n"); return false; } glUseProgram(sp_prog[k]); glUniform1i(glGetUniformLocation(sp_prog[k], "src"), 0); }
        sp_ua[0] = glGetUniformLocation(sp_prog[0], "limf"); sp_ua[1] = glGetUniformLocation(sp_prog[0], "s");
        sp_ub[0] = glGetUniformLocation(sp_prog[1], "lim"); sp_ub[1] = glGetUniformLocation(sp_prog[1], "tsz"); sp_ub[2] = glGetUniformLocation(sp_prog[1], "ow");
        sp_uc = glGetUniformLocation(sp_prog[2], "bsz");
        glGenFramebuffers(2, sp_fbo); glGenTextures(2, sp_tex);
        glUseProgram(prog_gl);
        sp_ok = 1;
        printf("presentacion: filtro por pasadas activo\n");
    }
    return sp_ok > 0;
}
static void sp_target(int k, int w, int h) {
    glBindTexture(GL_TEXTURE_2D, sp_tex[k]);
    if (sp_w[k] != w || sp_h[k] != h) {
        sp_w[k] = w; sp_h[k] = h;
        glTexImage2D(GL_TEXTURE_2D, 0, 0x881A, w, h, 0, GL_RGBA, 0x140B, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindFramebuffer(GL_FRAMEBUFFER, sp_fbo[k]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sp_tex[k], 0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, sp_fbo[k]);
    glViewport(0, 0, w, h);
}
static void sp_draw(GLuint fuente, float su, float sv, float tw, float th, int dx, int vy, int dw, int dh) {
    int sw = std::max(1, (int)(su * tw + 0.5f)), sh = std::max(1, (int)(sv * th + 0.5f));
    float s = sharpness();
    GLuint src = fuente; float lw = (float)sw, lh = (float)sh, tx = tw, ty = th;
    glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST);
    glBindVertexArray(vao_gl);
    if (s > 0.0f) {
        sp_target(0, sw, sh);
        glUseProgram(sp_prog[0]); glUniform2f(sp_ua[0], lw, lh); glUniform1f(sp_ua[1], s);
        glBindTexture(GL_TEXTURE_2D, fuente);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        src = sp_tex[0]; tx = lw; ty = lh;
    }
    sp_target(1, dw, sh);
    glUseProgram(sp_prog[1]); glUniform2f(sp_ub[0], lw, lh); glUniform2f(sp_ub[1], tx, ty); glUniform1f(sp_ub[2], (float)dw);
    glBindTexture(GL_TEXTURE_2D, src);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(dx, vy, dw, dh);
    glUseProgram(sp_prog[2]); glUniform2f(sp_uc, (float)dw, lh);
    glBindTexture(GL_TEXTURE_2D, sp_tex[1]);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glUseProgram(prog_gl);
}
static void pq_mark(int w);
static void dibujar_tramo(int cw, int ch, GLuint fuente, float t0, float t1, bool osk) {
    int dx, dy, dw, dh;
    destino_en(cw, ch, &dx, &dy, &dw, &dh);
    if (dw < 1 || dh < 1) return;
    glViewport(0, 0, cw, ch);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (osk) pq_mark(1);
    glViewport(dx, ch - dy - dh, dw, dh);
    glUseProgram(prog_gl);
    float su = tex_ext ? ext_su : 1.0f, sv = tex_ext ? ext_sv : 1.0f;
    float tw = tex_ext ? (float)ext_tw : (float)tex_w, th = tex_ext ? (float)ext_th : (float)tex_h;
    glUniform2f(u_escuv, su, sv);
    glUniform2f(u_tamtex, tw, th);
    glUniform2f(u_tramo, t0, t1);
    glUniform2f(u_razon, su * tw * t1 / (float)dw, sv * th / (float)dh);
    glUniform1f(u_nitidez, sharpness());
    glUniform1i(u_modo, filtro_modo() == 2 && pres_fast() ? 3 : filtro_modo());
    int busy = osk ? busy_now() : 0;
    glUniform1f(u_velo, busy ? 1.0f : 0.0f);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, fuente);
    if (tex_ext) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filtro_gl());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filtro_gl());
    }
    float rx = su * tw * t1 / (float)dw, ry = sv * th / (float)dh;
    if (filtro_modo() == 2 && pres_fast() && !busy && t0 == 0.0f && t1 == 1.0f && rx <= 1.25f && ry <= 1.25f && sp_on()) sp_draw(fuente, su, sv, tw, th, dx, ch - dy - dh, dw, dh);
    else { glBindVertexArray(vao_gl); glDrawArrays(GL_TRIANGLES, 0, 3); }
    if (osk) pq_mark(2);
    if (busy) busy_dibujar(dx, dy, dw, dh);
    if (osk) osk_dibujar(dx, dy, dw, dh);
    if (osk) fps_draw(cw, ch);
    if (osk) ck_draw(cw, ch);
    if (osk) ov_draw(cw, ch);
}

static void dual_close(const char* why) {
    if (!dual_w) return;
    psp_gpu_dual(0);
    ReleaseDC(dual_w, dual_dc);
    DestroyWindow(dual_w);
    dual_w = nullptr; dual_dc = nullptr;
    if (dual_fs && completa) alternar_completa();
    dual_fs = false;
    printf("ventana: segunda pantalla cerrada (%s)\n", why);
    fflush(stdout);
}

// detail benchmark only: GPU time of the window present (filter, sharpness, overlays) on the window context
typedef void(__stdcall* T_pqGen)(GLsizei, GLuint*); typedef void(__stdcall* T_pqCnt)(GLuint, GLenum);
typedef void(__stdcall* T_pqIv)(GLuint, GLenum, GLint*); typedef void(__stdcall* T_pq64)(GLuint, GLenum, unsigned long long*);
static int pq_ok = -1; static T_pqCnt pq_cnt = nullptr; static T_pqIv pq_iv = nullptr; static T_pq64 pq_64 = nullptr;
static GLuint pq_id[8][4]; static bool pq_on[8]; static int pq_i = 0; static double pq_ms = 0, pq_ps[3]; static long pq_n = 0;
static bool pq_ready() {
    if (pq_ok < 0) {
        const char* bm = getenv("TTT_BENCHMARK"); pq_ok = 0;
        if (bm && *bm == '2') {
            T_pqGen g = (T_pqGen)gl_proc("glGenQueries"); pq_cnt = (T_pqCnt)gl_proc("glQueryCounter");
            pq_iv = (T_pqIv)gl_proc("glGetQueryObjectiv"); pq_64 = (T_pq64)gl_proc("glGetQueryObjectui64v");
            if (g && pq_cnt && pq_iv && pq_64) { g(32, &pq_id[0][0]); pq_ok = 1; }
        }
    }
    return pq_ok > 0;
}
static void pq_mark(int w) {
    if (!pq_ready()) return;
    if (w == 0 && pq_on[pq_i]) {
        GLint av = 0; pq_iv(pq_id[pq_i][3], 0x8867, &av);
        if (av) {
            unsigned long long t[4] = {0, 0, 0, 0}; for (int k = 0; k < 4; k++) pq_64(pq_id[pq_i][k], 0x8866, &t[k]);
            if (t[3] > t[0] && t[1] >= t[0] && t[2] >= t[1] && t[3] >= t[2]) { pq_ms += (t[3] - t[0]) / 1e6; pq_n++; for (int k = 0; k < 3; k++) pq_ps[k] += (t[k + 1] - t[k]) / 1e6; }
        }
    }
    pq_cnt(pq_id[pq_i][w], 0x8E28);
    if (w == 3) { pq_on[pq_i] = true; pq_i = (pq_i + 1) & 7; }
}
double psp_window_present_gpu(bool reset) {
    if (reset) { pq_ms = 0; pq_n = 0; for (auto& x : pq_ps) x = 0; return 0; }
    if (pq_n) printf("presentacion: GPU %.2f ms por cuadro: borrado %.2f, filtro %.2f, capas %.2f (filtro %d, nitidez %.2f)\n", pq_ms / pq_n, pq_ps[0] / pq_n, pq_ps[1] / pq_n, pq_ps[2] / pq_n, filtro_modo(), sharpness());
    return pq_n ? pq_ms / pq_n : -1.0;
}

static void pintar_gl() {
    lat_swap(true);
    int dx, dy, dw, dh;
    destino(&dx, &dy, &dw, &dh);
    if (dw < 1 || dh < 1) return;
    GLuint fuente = tex_ext;
    if (fuente && mid_show && tex_mid) fuente = tex_mid;
    if (!fuente) {
        fuente = tex_gl;
        glBindTexture(GL_TEXTURE_2D, tex_gl);
        if (lien_w != tex_w || lien_h != tex_h) {
            tex_w = lien_w; tex_h = lien_h;
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tex_w, tex_h, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filtro_gl());
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filtro_gl());
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, tex_w, tex_h, GL_BGRA, GL_UNSIGNED_BYTE, pixeles);
    }
    if (valla_ext) { glWaitSync(valla_ext, 0, GL_TIMEOUT_IGNORED); glDeleteSync(valla_ext); valla_ext = nullptr; }
    bool dividida = dual_w && psp_gpu_split2();
    GLuint seg = dual_w && tex_ext ? tex_dual : 0;
    bool mitad = dividida && !seg;
    if (dual_w) {
        if (dividida) dual_ms = GetTickCount();
        else if (GetTickCount() - dual_ms > 20000) dual_close("20 s sin pantalla dividida");
    }
    pq_mark(0);
    dibujar_tramo(cli_w, cli_h, fuente, 0.0f, mitad ? 0.5f : 1.0f, true);
    pq_mark(3);
    { PERF(PZ_SWAP); gl_swap(); }
    if (dual_w && gl_activate(dual_dc, gl_rc_thread)) {
        dibujar_tramo(dual_cw, dual_ch, seg ? seg : fuente, mitad ? 0.5f : 0.0f, mitad ? 0.5f : 1.0f, false);
        SwapBuffers(dual_dc);
        gl_activate(gl_dc, gl_rc_thread);
    }
    lat_swap(false);
}

static bool cur_hidden = false;

static LRESULT CALLBACK dual_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_SETCURSOR && LOWORD(l) == HTCLIENT && cur_hidden) { SetCursor(nullptr); return TRUE; }
    if (m == WM_SIZE) { dual_cw = LOWORD(l) > 0 ? LOWORD(l) : 1; dual_ch = HIWORD(l) > 0 ? HIWORD(l) : 1; return 0; }
    if (m == WM_CLOSE) return 0;
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (m == WM_PAINT) { ValidateRect(h, nullptr); return 0; }
    return DefWindowProc(h, m, w, l);
}

struct DualMon { HMONITOR main; RECT r; bool found; };
static BOOL CALLBACK dual_enum(HMONITOR m, HDC, LPRECT r, LPARAM p) {
    DualMon* d = (DualMon*)p;
    if (m != d->main && !d->found) { d->r = *r; d->found = true; }
    return TRUE;
}

static void dual_open() {
    if (!usar_gl) { printf("ventana: la segunda pantalla necesita la presentacion por GL\n"); return; }
    DualMon d = {MonitorFromWindow(ventana, MONITOR_DEFAULTTONEAREST), {0, 0, 0, 0}, false};
    EnumDisplayMonitors(nullptr, nullptr, dual_enum, (LPARAM)&d);
    const char* e = getenv("TTT_DUAL_TEST");
    bool test = !d.found && e && *e == '1';
    if (!d.found && !test) { printf("ventana: no hay segunda pantalla, la vista del jugador 2 sigue en esta\n"); fflush(stdout); return; }
    static bool reg = false;
    if (!reg) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof(wc));
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = dual_proc;
        wc.hInstance = GetModuleHandle(nullptr);
        wc.lpszClassName = "TTTRecompDual";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassA(&wc);
        reg = true;
    }
    RECT r = d.r;
    DWORD st = WS_POPUP;
    if (test) { st = WS_OVERLAPPEDWINDOW; r = {0, 0, cli_w, cli_h}; AdjustWindowRect(&r, st, FALSE); OffsetRect(&r, 40 - r.left, 40 - r.top); }
    dual_w = CreateWindowExA(WS_EX_NOACTIVATE | (test ? 0 : WS_EX_TOOLWINDOW), "TTTRecompDual", "DBZ Tenkaichi Tag Team - Jugador 2", st,
                             r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    if (!dual_w) { printf("ventana: no pude crear la segunda ventana (error %lu)\n", (unsigned long)GetLastError()); return; }
    dual_dc = GetDC(dual_w);
    PIXELFORMATDESCRIPTOR pfd;
    int pf = GetPixelFormat(gl_dc);
    if (!pf || !DescribePixelFormat(gl_dc, pf, sizeof(pfd), &pfd) || !SetPixelFormat(dual_dc, pf, &pfd)) {
        printf("ventana: la segunda ventana no acepta el formato de pixel (error %lu)\n", (unsigned long)GetLastError());
        ReleaseDC(dual_w, dual_dc); DestroyWindow(dual_w); dual_w = nullptr; dual_dc = nullptr;
        return;
    }
    RECT c;
    GetClientRect(dual_w, &c);
    dual_cw = c.right > 0 ? c.right : 1; dual_ch = c.bottom > 0 ? c.bottom : 1;
    ShowWindow(dual_w, SW_SHOWNOACTIVATE);
    dual_fs = !completa && !test;
    if (dual_fs) alternar_completa();
    psp_gpu_dual(1);
    dual_ms = GetTickCount();
    printf("ventana: segunda pantalla abierta %dx%d%s, vista del jugador 2 en ella\n", dual_cw, dual_ch, test ? " (prueba en el mismo monitor)" : "");
    fflush(stdout);
}

static void alternar_completa() {
    if (!ventana) return;
    if (!completa) {
        GetWindowRect(ventana, &antes_completa);
        estilo_antes = GetWindowLong(ventana, GWL_STYLE);
        MONITORINFO mi = {sizeof(mi)};
        GetMonitorInfo(MonitorFromWindow(ventana, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowLong(ventana, GWL_STYLE, (estilo_antes & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        // a window that covers the monitor exactly is promoted by the driver to direct flip and capture tools (OBS) lose it; TTT_FS_CAPTURE=0 keeps the exact size
        static int cap = -1;
        if (cap < 0) { const char* e = getenv("TTT_FS_CAPTURE"); cap = !(e && *e == '0'); }
        int fw = mi.rcMonitor.right - mi.rcMonitor.left, fh = mi.rcMonitor.bottom - mi.rcMonitor.top + (cap ? 1 : 0);
        SetWindowPos(ventana, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, fw, fh, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        printf("ventana: pantalla completa %dx%d%s\n", fw, fh, cap ? " (1 px extra para captura)" : "");
        fflush(stdout);
        completa = true;
    } else {
        SetWindowLong(ventana, GWL_STYLE, estilo_antes);
        SetWindowPos(ventana, HWND_TOP, antes_completa.left, antes_completa.top,
                     antes_completa.right - antes_completa.left, antes_completa.bottom - antes_completa.top,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
        completa = false;
    }
}

// teclado en pantalla dibujado dentro del juego: panel azul al estilo de los dialogos
// del juego, texto por GDI subido como textura y compuesto sobre el cuadro presentado
static volatile int osk_activo = 0;
static char osk_texto[64] = "";
static int osk_tope = 31, osk_res = 0;
static char osk_titulo[64] = "";
static GLuint tex_osk = 0, prog_osk = 0;
static int osk_w = 0, osk_h = 0;
static char osk_dibujado[80] = "";
static uint32_t* osk_bits = nullptr;
static unsigned osk_cerrado_ms = 0;
static bool osk_reciente() { return osk_activo || (GetTickCount() - osk_cerrado_ms) < 400; }

static volatile int txt_cap = 0;
static volatile unsigned txt_q[32];
static volatile unsigned txt_h = 0, txt_t = 0;

void psp_window_text_capture(int on) {
    if (!on && txt_cap) osk_cerrado_ms = GetTickCount();
    txt_cap = on; txt_h = txt_t = 0;
}

int psp_window_text_pop() {
    if (txt_h == txt_t) return 0;
    unsigned c = txt_q[txt_h % 32];
    txt_h = txt_h + 1;
    return (int)c;
}

static const char* FS_OSK =
    "#version 330 core\n"
    "in vec2 uv;\n"
    "uniform sampler2D panel;\n"
    "out vec4 salida;\n"
    "void main(){ salida = texture(panel, uv); }\n";

void psp_window_osk_open(const char* titulo, const char* inicial, int tope) {
    snprintf(osk_titulo, sizeof(osk_titulo), "%s", titulo ? titulo : "");
    snprintf(osk_texto, sizeof(osk_texto), "%s", inicial ? inicial : "");
    osk_tope = tope > 0 && tope < 63 ? tope : 31;
    if ((int)strlen(osk_texto) > osk_tope) osk_texto[osk_tope] = 0;
    osk_res = 0;
    osk_dibujado[0] = 0;
    osk_activo = 1;
    watchdog_pause.store(1);
}

// 0 sigue abierto, 1 aceptado, 2 cancelado
int psp_window_osk_state(char* salida, int tope) {
    if (osk_activo) return 0;
    if (salida) snprintf(salida, (size_t)tope, "%s", osk_texto);
    return osk_res;
}

static void osk_tecla(unsigned c) {
    if (!osk_activo) return;
    if (c == 13 || c == 27) { osk_res = c == 13 ? 1 : 2; osk_activo = 0; osk_cerrado_ms = GetTickCount(); watchdog_pause.store(0); return; }
    size_t n = strlen(osk_texto);
    if (c == 8) { if (n) osk_texto[n - 1] = 0; return; }
    if (c >= 32 && c < 127 && (int)n < osk_tope) { osk_texto[n] = (char)c; osk_texto[n + 1] = 0; }
}

static void osk_pintar_panel(int w, int h, bool cursor) {
    if (w != osk_w || h != osk_h) {
        free(osk_bits);
        osk_bits = (uint32_t*)malloc((size_t)w * h * 4);
        osk_w = w; osk_h = h;
    }
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* px = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &px, nullptr, 0);
    HGDIOBJ viejo = SelectObject(dc, bm);
    RECT r = {0, 0, w, h};
    HBRUSH fondo = CreateSolidBrush(RGB(24, 48, 140));
    HBRUSH borde = CreateSolidBrush(RGB(70, 110, 220));
    FillRect(dc, &r, borde);
    RECT ri = {3, 3, w - 3, h - 3};
    FillRect(dc, &ri, fondo);
    int corte = h / 9;
    POINT tri[3] = {{0, 0}, {corte, 0}, {0, corte}};
    HBRUSH negro = CreateSolidBrush(RGB(0, 0, 0));
    HGDIOBJ vb = SelectObject(dc, negro);
    HGDIOBJ vp = SelectObject(dc, GetStockObject(NULL_PEN));
    Polygon(dc, tri, 3);
    SelectObject(dc, vp);
    SelectObject(dc, vb);
    SetBkMode(dc, TRANSPARENT);
    int alto1 = h / 6, alto2 = h / 4;
    HFONT f1 = CreateFontA(-alto1, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Trebuchet MS");
    HFONT f2 = CreateFontA(-alto2, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Trebuchet MS");
    HFONT f3 = CreateFontA(-(alto1 * 3 / 4), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Trebuchet MS");
    char linea[80];
    snprintf(linea, sizeof(linea), "%s%s", osk_texto, cursor ? "_" : " ");
    RECT rt = {0, h / 9, w, h / 9 + alto1 + 4};
    RECT rx = {0, h * 2 / 5, w, h * 2 / 5 + alto2 + 6};
    RECT rh = {0, h - alto1 - h / 10, w, h - h / 10};
    HGDIOBJ vf = SelectObject(dc, f1);
    SetTextColor(dc, RGB(0, 0, 0));
    OffsetRect(&rt, 2, 2); DrawTextA(dc, osk_titulo, -1, &rt, DT_CENTER | DT_SINGLELINE | DT_NOCLIP); OffsetRect(&rt, -2, -2);
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextA(dc, osk_titulo, -1, &rt, DT_CENTER | DT_SINGLELINE | DT_NOCLIP);
    SelectObject(dc, f2);
    SetTextColor(dc, RGB(0, 0, 0));
    OffsetRect(&rx, 3, 3); DrawTextA(dc, linea, -1, &rx, DT_CENTER | DT_SINGLELINE | DT_NOCLIP); OffsetRect(&rx, -3, -3);
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextA(dc, linea, -1, &rx, DT_CENTER | DT_SINGLELINE | DT_NOCLIP);
    SelectObject(dc, f3);
    SetTextColor(dc, RGB(200, 200, 200));
    DrawTextA(dc, "Enter acepta      Esc cancela", -1, &rh, DT_CENTER | DT_SINGLELINE | DT_NOCLIP);
    SelectObject(dc, vf);
    DeleteObject(f1); DeleteObject(f2); DeleteObject(f3);
    DeleteObject(fondo); DeleteObject(borde); DeleteObject(negro);
    const uint32_t* src = (const uint32_t*)px;
    for (int i = 0; i < w * h; i++) {
        uint32_t v = src[i];
        int x = i % w, y = i / w;
        bool fuera = (x + y) < corte;
        osk_bits[i] = fuera ? 0u : (v | 0xFF000000u);
    }
    SelectObject(dc, viejo);
    DeleteObject(bm);
    DeleteDC(dc);
}

static void osk_dibujar(int dx, int dy, int dw, int dh) {
    if (!osk_activo) return;
    if (!prog_osk) {
        prog_osk = gl_program(VS_PRES, FS_OSK);
        glGenTextures(1, &tex_osk);
        glBindTexture(GL_TEXTURE_2D, tex_osk);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    if (!prog_osk) return;
    int pw = dw * 3 / 5, ph = dh * 9 / 40;
    if (pw < 320) pw = 320;
    if (ph < 100) ph = 100;
    bool cursor = ((GetTickCount() / 450) & 1) == 0;
    char clave[80];
    snprintf(clave, sizeof(clave), "%s|%d|%dx%d", osk_texto, cursor ? 1 : 0, pw, ph);
    if (strcmp(clave, osk_dibujado)) {
        snprintf(osk_dibujado, sizeof(osk_dibujado), "%s", clave);
        osk_pintar_panel(pw, ph, cursor);
        glBindTexture(GL_TEXTURE_2D, tex_osk);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pw, ph, 0, GL_BGRA, GL_UNSIGNED_BYTE, osk_bits);
    }
    int px = dx + (dw - pw) / 2, py = dy + (dh - ph) / 2;
    glViewport(px, cli_h - py - ph, pw, ph);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(prog_osk);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_osk);
    glBindVertexArray(vao_gl);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisable(GL_BLEND);
}

// renders being captured (characters 1, maps 2): the frame blurred and a progress panel, on the window only (never in the captures)
int psp_window_language();
static std::atomic<int> busy_kind{0}, busy_done{0}, busy_total{0};
static std::atomic<unsigned> busy_ms{0};
void psp_window_busy(int kind, int done, int total) { busy_done = done; busy_total = total; busy_ms = GetTickCount(); busy_kind = kind; }
static int busy_now() { int k = busy_kind.load(); return k && GetTickCount() - busy_ms.load() < 1500 ? k : 0; }
static GLuint tex_busy = 0;
static std::vector<uint32_t> busy_bits;
static std::string busy_hecho;
static void busy_pintar(int w, int h, int kind, int done, int total, bool es) {
    busy_bits.assign((size_t)w * h, 0);
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
    void* px = nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &px, nullptr, 0);
    HGDIOBJ viejo = SelectObject(dc, bm);
    RECT r = {0, 0, w, h}, ri = {3, 3, w - 3, h - 3};
    HBRUSH borde = CreateSolidBrush(RGB(70, 110, 220)), fondo = CreateSolidBrush(RGB(24, 48, 140)), barra = CreateSolidBrush(RGB(12, 24, 70)), lleno = CreateSolidBrush(RGB(255, 140, 0));
    FillRect(dc, &r, borde);
    FillRect(dc, &ri, fondo);
    int bx = w / 10, bw = w - 2 * bx, by = h * 58 / 100, bh = std::max(8, h / 11);
    RECT rb = {bx, by, bx + bw, by + bh};
    FillRect(dc, &rb, barra);
    RECT rl = {bx, by, bx + (total > 0 ? bw * std::min(done, total) / total : 0), by + bh};
    FillRect(dc, &rl, lleno);
    SetBkMode(dc, TRANSPARENT);
    int a1 = h / 6, a2 = h / 9;
    HFONT f1 = CreateFontA(-a1, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Trebuchet MS");
    HFONT f2 = CreateFontA(-a2, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, "Trebuchet MS");
    const char* t1 = kind == 2 ? (es ? "Generando renders de mapas" : "Generating map renders") : (es ? "Generando renders de personajes" : "Generating character renders");
    const char* t3 = es ? "Espera, no presiones nada hasta que termine" : "Please wait, do not press anything until it finishes";
    char t2[48];
    snprintf(t2, sizeof(t2), "%d / %d", std::min(done + 1, std::max(total, 1)), std::max(total, 1));
    RECT r1 = {0, h * 12 / 100, w, h * 12 / 100 + a1 + 4}, r2 = {0, h * 38 / 100, w, h * 38 / 100 + a2 + 4}, r3 = {0, h * 76 / 100, w, h * 76 / 100 + a2 + 4};
    HGDIOBJ vf = SelectObject(dc, f1);
    SetTextColor(dc, RGB(0, 0, 0));
    OffsetRect(&r1, 2, 2); DrawTextA(dc, t1, -1, &r1, DT_CENTER | DT_SINGLELINE | DT_NOCLIP); OffsetRect(&r1, -2, -2);
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextA(dc, t1, -1, &r1, DT_CENTER | DT_SINGLELINE | DT_NOCLIP);
    SelectObject(dc, f2);
    DrawTextA(dc, t2, -1, &r2, DT_CENTER | DT_SINGLELINE | DT_NOCLIP);
    SetTextColor(dc, RGB(200, 200, 200));
    DrawTextA(dc, t3, -1, &r3, DT_CENTER | DT_SINGLELINE | DT_NOCLIP);
    SelectObject(dc, vf);
    DeleteObject(f1); DeleteObject(f2);
    DeleteObject(borde); DeleteObject(fondo); DeleteObject(barra); DeleteObject(lleno);
    const uint32_t* src = (const uint32_t*)px;
    for (int i = 0; i < w * h; i++) busy_bits[i] = src[i] | 0xFF000000u;
    SelectObject(dc, viejo);
    DeleteObject(bm);
    DeleteDC(dc);
}
static void busy_dibujar(int dx, int dy, int dw, int dh) {
    if (!prog_osk) prog_osk = gl_program(VS_PRES, FS_OSK);
    if (!prog_osk) return;
    if (!tex_busy) {
        glGenTextures(1, &tex_busy);
        glBindTexture(GL_TEXTURE_2D, tex_busy);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    int pw = std::max(360, dw / 2), ph = std::max(120, dh / 5);
    int kind = busy_kind.load(), done = busy_done.load(), total = busy_total.load();
    bool es = psp_window_language() == 3;
    char clave[96];
    snprintf(clave, sizeof(clave), "%d|%d|%d|%dx%d|%d", kind, done, total, pw, ph, (int)es);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_busy);
    if (busy_hecho != clave) {
        busy_hecho = clave;
        busy_pintar(pw, ph, kind, done, total, es);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pw, ph, 0, GL_BGRA, GL_UNSIGNED_BYTE, busy_bits.data());
    }
    int px = dx + (dw - pw) / 2, py = dy + (dh - ph) / 2;
    glViewport(px, cli_h - py - ph, pw, ph);
    glUseProgram(prog_osk);
    glBindVertexArray(vao_gl);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glUseProgram(prog_gl);
}

#include <atomic>
extern std::atomic<int> psp_dbg_ko;
extern std::atomic<int> psp_dbg_freeze;
extern std::atomic<int> psp_dbg_planet;
extern uint32_t psp_afx_dbg[4];
#include "input/input.h"
void psp_disc_reload_request();
void psp_gpu_vtx_toggle();
void psp_gpu_copy_toggle();
void psp_gpu_olbox_toggle();
void psp_gpu_mt_toggle();
#include "input/rumble.h"
#include "input/icons.h"
#include "ui/menu.h"
#include "ui/overlay.h"
static bool txt_kb() { return txt_cap && input_mode == 0; }

static bool enfocada();
// item 56: cursor hidden after TTT_HIDE_CURSOR seconds idle (0 = never), always in battle except its pause, at once on a controller press
static void cursor_update() {
    static int secs = 3;
    static DWORD env_ms = 0, move_ms = 0;
    static LONG pad_seen = 0;
    static bool by_pad = false;
    static POINT last = {-100000, -100000};
    DWORD now = GetTickCount();
    if (now - env_ms > 500) { env_ms = now; const char* e = getenv("TTT_HIDE_CURSOR"); secs = e && *e ? atoi(e) : 3; }
    POINT p;
    bool moved = GetCursorPos(&p) && (p.x != last.x || p.y != last.y);
    if (moved) last = p;
    bool btn = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0;
    if (moved || btn || !move_ms) { move_ms = now; by_pad = false; }
    LONG pn = pad_press_n;
    if (pn != pad_seen) { pad_seen = pn; by_pad = true; }
    int ctx = ctx_last;
    int why = 0;
    if (secs > 0 && enfocada() && IsWindowEnabled(ventana) && pause_n == 0 && !osk_activo && !ov_open) {
        if (ctx == 1 || ctx == 2) why = 1;
        else if (by_pad) why = 2;
        else if (now - move_ms >= (DWORD)secs * 1000u) why = 3;
    }
    bool hide = why != 0;
    if (hide == cur_hidden) return;
    cur_hidden = hide;
    static int logs = 0;
    static const char* names[4] = {"visible", "oculto en combate", "oculto por el mando", "oculto por inactividad"};
    if (logs++ < 40) { printf("cursor: %s\n", names[why]); fflush(stdout); }
    if (cursor_in(ventana)) SetCursor(hide ? nullptr : LoadCursor(nullptr, IDC_ARROW));
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_SETCURSOR && LOWORD(l) == HTCLIENT && cur_hidden) { SetCursor(nullptr); return TRUE; }
    if (osk_activo && m == WM_CHAR) { osk_tecla((unsigned)w); return 0; }
    if (txt_cap && m == WM_CHAR) {
        if (input_mode == 0 && (w == 8 || w == 13 || w == 27 || (w >= 32 && w < 127)) && txt_t - txt_h < 32) { txt_q[txt_t % 32] = (unsigned)w; txt_t = txt_t + 1; }
        return 0;
    }
    if (osk_activo && m == WM_KEYDOWN && w == VK_ESCAPE) { osk_tecla(27); return 0; }
    if (m == WM_KEYDOWN && !(l & 0x40000000)) ck_key(w);   // main menu code (not the key repeat)
    { LRESULT r; if (menu_proc(h, m, w, l, &r)) return r; }
    if (m == WM_DESTROY || m == WM_CLOSE) { input_shortcuts_restore(); abierta = false; PostQuitMessage(0); return 0; }
    {   // title bar drag moved by hand: the Windows move loop would stop the game while the button is held (TTT_DRAG_FAST=0: old)
        static int fast = -1; static bool drag = false; static POINT p0; static RECT r0;
        if (fast < 0) { const char* e = getenv("TTT_DRAG_FAST"); fast = e && *e ? atoi(e) : 1; }
        if (fast && m == WM_NCLBUTTONDOWN && w == HTCAPTION && !IsZoomed(h)) {
            SetForegroundWindow(h); GetCursorPos(&p0); GetWindowRect(h, &r0); SetCapture(h); drag = true; return 0;
        }
        if (drag && m == WM_MOUSEMOVE) {
            POINT p; GetCursorPos(&p);
            SetWindowPos(h, nullptr, r0.left + p.x - p0.x, r0.top + p.y - p0.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        if (drag && (m == WM_LBUTTONUP || m == WM_CAPTURECHANGED)) { drag = false; if (m == WM_LBUTTONUP) ReleaseCapture(); return 0; }
    }
    if (m == WM_SIZE) {
        cli_w = LOWORD(l); cli_h = HIWORD(l);
        if (cli_w < 1) cli_w = 1;
        if (cli_h < 1) cli_h = 1;
        limpiar_fondo = true;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    if (m == WM_GETMINMAXINFO) {
        MINMAXINFO* mm = (MINMAXINFO*)l;
        mm->ptMinTrackSize.x = 320; mm->ptMinTrackSize.y = 200;
        return 0;
    }
    if (m == WM_ERASEBKGND) return 1;
    if (m == WM_SYSKEYDOWN && w == VK_RETURN) { fullscreen_switch(); return 0; }
    if (m == WM_PAINT) {
        if (usar_gl) { ValidateRect(h, nullptr); pintar_gl(); return 0; }
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        pintar_en(dc);
        EndPaint(h, &ps);
        return 0;
    }
    return DefWindowProc(h, m, w, l);
}

static uint8_t stick_x = 128, stick_y = 128;

static volatile bool informe_pedido = false;
static volatile bool captura_pedida = false;
bool psp_gpu_ab_more();
static volatile int depurar_var = 0;
static volatile int aniso_idx = 2;
static volatile int sesgo_idx = 0;
static volatile bool volcar_pedido = false;
static volatile bool escena_pedida = false;
static volatile bool lod_conmuta = false;
static volatile bool reloj_pedido = false;
static volatile bool ritmo_pedido = false;
static volatile bool pos_pedida = false;

static bool enfocada() {
    HWND f = GetForegroundWindow();
    return f == ventana || (f && GetWindow(f, GW_OWNER) == ventana);
}

// muestreo de mandos y teclado; el HLE de sceCtrl lo llama en el momento en que el juego lee
static unsigned game_sample_ms = 0;
void psp_window_sample() {
    if (!ventana) return;
    game_sample_ms = GetTickCount();
    input_read(&botones, &stick_x, &stick_y, enfocada());
    if (ov_mask_on()) { botones = 0; stick_x = stick_y = 128; ov_mask_local(); }
    lat_muestra = lat_ms();
}

extern bool psp_st_mark;
extern int psp_windows_on;

static void leer_teclado() {
    bool foco = enfocada();
    if (GetTickCount() - game_sample_ms > 250) { input_read(&botones, &stick_x, &stick_y, foco); lat_muestra = lat_ms(); }
    if (ov_open && ov_net) { ov_step(); botones = 0; stick_x = stick_y = 128; ov_mask_local(); return; }
    if (ov_mask_on()) { botones = 0; stick_x = stick_y = 128; ov_mask_local(); }
    static bool ov_combo_was = true;
    bool ov_c = ov_combo();
    if (ov_c && !ov_combo_was && foco) { ov_combo_was = true; ov_run(); return; }
    if (ov_pend && !ov_open) { ov_run(); return; }
    ov_combo_was = ov_c;
    if (!foco) return;
    // F1 menu, F11 pantalla completa, Shift+Esc salir; el resto de teclas de funcion solo con TTT_DEBUG=1
    rumble_update();
    static const bool dbg_keys = [] { const char* e = getenv("TTT_DEBUG"); return e && *e == '1'; }();
    static bool esc_antes = true;
    bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    if (esc && !esc_antes && (GetAsyncKeyState(VK_SHIFT) & 0x8000) && !osk_reciente() && !txt_kb() && GetTickCount() > esc_free_ms) abierta = false;
    esc_antes = esc;
    if (dbg_keys && (GetAsyncKeyState(VK_F12) & 0x8000)) informe_pedido = true;
    if (dbg_keys && (GetAsyncKeyState(VK_F9) & 0x8000)) captura_pedida = true;
    static bool f11_antes = false;
    bool f11 = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
    if (f11 && !f11_antes && !(GetAsyncKeyState(VK_CONTROL) & 0x8000)) fullscreen_switch();
    f11_antes = f11;
    static bool f10_antes = false;
    bool f10 = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
    if (dbg_keys && f10 && !f10_antes) { vista_var = (modo_vista() + 1) % 3; limpiar_fondo = true; settings_save(); }
    f10_antes = f10;
    static bool ins_antes = false;
    bool ins = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    if (dbg_keys && ins && !ins_antes) psp_gpu_vtx_toggle();
    ins_antes = ins;
    static bool del_antes = false, pau_antes = false;
    bool delk = (GetAsyncKeyState(VK_DELETE) & 0x8000) != 0, pauk = (GetAsyncKeyState(VK_PAUSE) & 0x8000) != 0;
    if (dbg_keys && delk && !del_antes && GetForegroundWindow() == ventana) psp_gpu_copy_toggle();
    if (dbg_keys && pauk && !pau_antes && GetForegroundWindow() == ventana) psp_gpu_olbox_toggle();
    del_antes = delk; pau_antes = pauk;
    static bool scr_antes = false;
    bool scrk = (GetAsyncKeyState(VK_SCROLL) & 0x8000) != 0;
    if (dbg_keys && scrk && !scr_antes && GetForegroundWindow() == ventana) psp_gpu_mt_toggle();
    scr_antes = scrk;
    static bool f7_antes = false;
    bool f7 = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
    if (dbg_keys && f7 && !f7_antes) {
        if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) || psp_windows_on > 0) { psp_st_mark = !psp_st_mark; printf("stepcensus: mark %s\n", psp_st_mark ? "on" : "off"); }
        else { aniso_idx = (aniso_idx + 1) % 3; printf("anisotropia: paso %d\n", (int)aniso_idx); }
        fflush(stdout);
    }
    f7_antes = f7;
    static bool f5_antes = false;
    bool f5 = (GetAsyncKeyState(VK_F5) & 0x8000) != 0;
    if (dbg_keys && f5 && !f5_antes) { volcar_pedido = true; printf("volcado de texturas pedido\n"); fflush(stdout); }
    f5_antes = f5;
    static bool f2_antes = false;
    bool f2 = (GetAsyncKeyState(VK_F2) & 0x8000) != 0;
    if (dbg_keys && f2 && !f2_antes) { if (GetAsyncKeyState(VK_CONTROL) & 0x8000) { pos_pedida = true; printf("busqueda de posicion pedida\n"); fflush(stdout); } else if (!ov_open && !psp_net_live()) ov_pend = [] { ov_tab_set(OV_TAB_DEV); }; }
    f2_antes = f2;
    static bool f4_antes = false;
    bool f4 = (GetAsyncKeyState(VK_F4) & 0x8000) != 0;
    if (dbg_keys && f4 && !f4_antes) { ritmo_pedido = true; printf("busqueda de ritmo pedida\n"); fflush(stdout); }
    f4_antes = f4;
    static bool f3_antes = false;
    bool f3 = (GetAsyncKeyState(VK_F3) & 0x8000) != 0;
    if (dbg_keys && f3 && !f3_antes) { reloj_pedido = true; printf("busqueda de reloj pedida\n"); fflush(stdout); }
    f3_antes = f3;
    static bool f1_antes = false;
    bool f1 = (GetAsyncKeyState(VK_F1) & 0x8000) != 0;
    bool mayus = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
    bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    if (f1 && !f1_antes) { if (dbg_keys && mayus) lod_conmuta = true; else if (dbg_keys && ctrl) escena_pedida = true; else { f1_antes = true; ov_run(); return; } }
    f1_antes = f1;
    static bool pg_antes = false;
    bool pgu = (GetAsyncKeyState(VK_PRIOR) & 0x8000) != 0, pgd = (GetAsyncKeyState(VK_NEXT) & 0x8000) != 0;
    if (dbg_keys && (pgu || pgd) && !pg_antes && GetForegroundWindow() == ventana) psp_dbg_ko = pgd ? 2 : 1;
    pg_antes = pgu || pgd;
    static bool end_antes = false;
    bool endk = (GetAsyncKeyState(VK_END) & 0x8000) != 0;
    if (dbg_keys && endk && !end_antes && GetForegroundWindow() == ventana) { psp_dbg_freeze = !psp_dbg_freeze.load(); printf("debug: oponentes %s (End)\n", psp_dbg_freeze.load() ? "quietos" : "con control"); fflush(stdout); }
    end_antes = endk;
    static bool home_antes = false;
    bool homek = (GetAsyncKeyState(VK_HOME) & 0x8000) != 0;
    if (dbg_keys && homek && !home_antes && GetForegroundWindow() == ventana) psp_dbg_planet = 1;
    home_antes = homek;
    static bool f6_antes = false;
    bool f6 = (GetAsyncKeyState(VK_F6) & 0x8000) != 0;
    if (dbg_keys && f6 && !f6_antes) { sesgo_idx = (sesgo_idx + 1) % 4; printf("sesgo de lod: paso %d\n", (int)sesgo_idx); fflush(stdout); }
    f6_antes = f6;
    {   // Ctrl+1..4 (TTT_DEBUG): cycle the animation event effects on the first fighter (impact frame, outline, trail, metallic)
        static bool k_antes[4];
        static const uint32_t CYC[4][4] = {{0x01FFFFFFu, 0x01FF2020u, 0x01000000u, 0}, {0x01000000u, 0x01FF8800u, 0, 0}, {0x01000000u, 0x014080FFu, 0, 0}, {0x01000000u, 0x01FFC830u, 0, 0}};
        static int k_idx[4] = {-1, -1, -1, -1};
        for (int k = 0; k < 4; k++) {
            bool d = ctrl && (GetAsyncKeyState('1' + k) & 0x8000) != 0 && GetForegroundWindow() == ventana;
            if (dbg_keys && d && !k_antes[k]) {
                int m = k == 0 ? 4 : 3;
                k_idx[k] = (k_idx[k] + 1) % m;
                psp_afx_dbg[k] = CYC[k][k_idx[k]];
                printf("efectos: prueba Ctrl+%d, efecto %d valor %08X\n", k + 1, k, (unsigned)psp_afx_dbg[k]); fflush(stdout);
            }
            k_antes[k] = d;
        }
    }
    static bool rl_antes = false;
    bool rl = ctrl && (GetAsyncKeyState('R') & 0x8000) != 0 && GetForegroundWindow() == ventana;
    if (dbg_keys && rl && !rl_antes) { psp_disc_reload_request(); printf("recarga: pedida (Ctrl+R)\n"); fflush(stdout); }
    rl_antes = rl;
    static bool dual_antes = false;
    bool combo = input_dual_combo() || (ctrl && f11);
    if (combo && !dual_antes) {
        if (dual_w) dual_close("combinacion");
        else if (psp_gpu_split2()) dual_open();
        else { printf("ventana: combinacion de dos pantallas sin pantalla dividida de 2 vistas, nada que separar\n"); fflush(stdout); }
    }
    dual_antes = combo;
}

void psp_boot_mark(const char* what);
bool psp_window_init(int esc) {
    escala = esc < 1 ? 1 : esc;
    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_OWNDC;                  // el contexto GL necesita un DC estable
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpszClassName = "TTTRecomp";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassA(&wc);
    int vw = 480 * escala, vh = 272 * escala;
    {   // TTT_WINDOW=ANCHOxALTO fija el tamano del area de dibujo
        const char* e = getenv("TTT_WINDOW");
        int a = 0, b = 0;
        if (!e || !*e) e = "1280x720";
        if (sscanf(e, "%dx%d", &a, &b) == 2 && a > 63 && b > 63) { vw = a; vh = b; }
    }
    {   // nunca mas grande que el area util del monitor
        RECT t = {0, 0, 0, 0};
        if (SystemParametersInfoA(SPI_GETWORKAREA, 0, &t, 0)) {
            int mw = t.right - t.left, mh = t.bottom - t.top - 40;
            if (vw > mw) { vh = (int)((int64_t)vh * mw / vw); vw = mw; }
            if (vh > mh) { vw = (int)((int64_t)vw * mh / vh); vh = mh; }
        }
    }
    RECT r = {0, 0, vw, vh};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    ventana = CreateWindowA("TTTRecomp", "DBZ Tenkaichi Tag Team", WS_OVERLAPPEDWINDOW,
                            CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                            nullptr, nullptr, wc.hInstance, nullptr);
    if (!ventana) return false;
    link_icons(ventana);
    DragAcceptFiles(ventana, TRUE);
    std::thread(link_register).detach();
    memset(&info, 0, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = lien_w;
    info.bmiHeader.biHeight = -lien_h;          // negativo: primera fila arriba
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    cli_w = vw; cli_h = vh;
    {   // TTT_GL=0 vuelve al blit por GDI
        const char* e = getenv("TTT_GL");
        if (!e || atoi(e) != 0) usar_gl = gl_init(ventana) && gl_recursos();
        if (usar_gl) escala = psp_scale_refine((const char*)glGetString(GL_VENDOR), (const char*)glGetString(GL_RENDERER));
        if (!usar_gl) printf("gl: presentacion por GDI\n");
    }
    timeBeginPeriod(1);   // sin esto Sleep redondea a 15.6 ms y el ritmo se queda en 32 fps
    settings_load();
    {   // without OpenGL 3.3 the image is drawn by the CPU: the player is told once, before the game starts
        const char* e = getenv("TTT_GL");
        if (!usar_gl && (!e || atoi(e) != 0))
            MessageBoxW(nullptr, psp_window_language() == 3 ? L"Tu tarjeta gráfica no es compatible con OpenGL 3.3, que el juego necesita.\n\nEl juego abrirá, pero irá muy lento. Actualiza el driver de tu tarjeta gráfica; si ya está al día, tu equipo no cumple los requisitos mínimos."
                                                 : L"Your graphics card does not support OpenGL 3.3, which the game needs.\n\nThe game will open but run very slowly. Update your graphics driver; if it is already up to date, your PC does not meet the minimum requirements.",
                        L"TTTRecomp", MB_OK | MB_ICONWARNING);
    }
    ShowWindow(ventana, SW_SHOW);
    if (saved_fullscreen) alternar_completa();
    input_init();
    rumble_level = cfg.rumble;
    abierta = true;
    return true;
}

// loading wheel: 8 dots at the bottom right, drawn with scissored clears
static void wait_wheel(int w, int h) {
    int s = h / 90 < 3 ? 3 : h / 90, r = s * 3, cx = w - r - s * 5, cy = r + s * 5;
    unsigned p = (unsigned)(GetTickCount() / 100) % 8;
    glEnable(GL_SCISSOR_TEST);
    for (int i = 0; i < 8; i++) {
        float a = 1.5707963f - 6.2831853f * (float)i / 8.0f, v = 1.0f - 0.11f * (float)((p - (unsigned)i + 8) % 8);
        glScissor(cx + (int)(cosf(a) * (float)r) - s / 2, cy + (int)(sinf(a) * (float)r) - s / 2, s, s);
        glClearColor(v, v * 0.55f, v * 0.1f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glDisable(GL_SCISSOR_TEST);
}

// while the virtual disc is prepared in another thread: the window answers, black with the loading wheel
void psp_window_wait(volatile bool* done) {
    SetWindowTextA(ventana, "DBZ Tenkaichi Tag Team - Loading...");
    while (!*done) {
        MSG msg;
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) _Exit(0);
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        if (!abierta) _Exit(0);
        if (usar_gl) {
            RECT rc; GetClientRect(ventana, &rc);
            glViewport(0, 0, rc.right, rc.bottom);
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            wait_wheel(rc.right, rc.bottom);
            gl_swap();
        }
        Sleep(15);
    }
    SetWindowTextA(ventana, "DBZ Tenkaichi Tag Team");
}

static volatile bool cuadro_nuevo = false;
static volatile int n_fps = 0;
static unsigned t_fps = 0;
static double fps_ultimo = 0;

static void refrescar_titulo() {
    unsigned ahora = (unsigned)GetTickCount();
    if (!t_fps) { t_fps = ahora; n_fps = 0; return; }
    unsigned dt = ahora - t_fps;
    if (dt < 500) return;
    fps_ultimo = n_fps * 1000.0 / (double)dt;
    t_fps = ahora; n_fps = 0;
    char tit[96];
    snprintf(tit, sizeof(tit), "DBZ Tenkaichi Tag Team - %.1f fps", fps_ultimo);
    SetWindowTextA(ventana, tit);
}

// se llama desde el hilo que creo la ventana (el planificador)
static bool gancho_toca() {
    static LARGE_INTEGER frec = {}, ult = {};
    if (!frec.QuadPart) QueryPerformanceFrequency(&frec);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    if (ult.QuadPart && (t.QuadPart - ult.QuadPart) * 1000 < frec.QuadPart) return false;
    ult = t;
    return true;
}

static void mid_begin() {
    double now = psp_window_clock();
    if (mid_prev > 0) { double d = now - mid_prev; if (d > 0.010 && d < 0.1) mid_per += (d - mid_per) * 0.2; }
    mid_prev = now;
    mid_pend = mid_mode && tex_ext && tex_mid && usar_gl;
    mid_show = mid_pend && mid_mode == 1;
    mid_due = now + mid_per * 0.5;
}

double psp_window_mid_due() { return mid_pend ? mid_due : 0.0; }

void psp_window_mid_paint() {
    if (!mid_pend) return;
    mid_pend = false;
    if (!ventana || !abierta || !usar_gl) return;
    double late = (psp_window_clock() - mid_due) * 1000.0;
    mid_n++; mid_lat += late; if (late > mid_lmax) mid_lmax = late;
    mid_show = !mid_show;
    pintar_gl();
}

void psp_window_mid_stats(int* n, double* avg, double* mx) {
    *n = mid_n; *avg = mid_n ? mid_lat / mid_n : 0.0; *mx = mid_lmax;
    mid_n = 0; mid_lat = mid_lmax = 0;
}

void psp_window_texture_mid(unsigned t, int mode) { tex_mid = (GLuint)t; mid_mode = t ? mode : 0; }

void psp_window_paint() {
    if (!ventana) return;
    PERF_N(PC_HOOK, 1);
    if (mid_pend && !cuadro_nuevo && psp_window_clock() >= mid_due) { psp_window_mid_paint(); return; }
    bool toca = cuadro_nuevo || gancho_toca();
    if (!toca) return;
    // slow hook (> 100 ms): which part took it
    struct HookProbe {
        double t[6] = {}; int k = 0, nmsg = 0; UINT slow_id = 0; double slow_ms = 0;
        void mark() { if (k < 6) t[k++] = psp_window_clock(); }
        ~HookProbe() {
            mark();
            double tot = (t[k - 1] - t[0]) * 1000.0;
            static int logs = 0;
            static int mids = 0;
            bool mid = tot >= 8.0 && tot < 100.0 && perf_frames > 760 && mids < 40;
            if (mid) mids++;
            else { if (tot < 100.0 || logs >= 20) return; logs++; }
            static const char* P[5] = {"mensajes", "aviso y editores", "teclado y cursor", "pintar", "titulo"};
            printf("ventana: gancho lento %.0f ms, cuadro %llu |", tot, (unsigned long long)perf_frames);
            for (int i = 1; i < k; i++) printf(" %s %.0f", P[i - 1], (t[i] - t[i - 1]) * 1000.0);
            printf(" | %d mensajes, el mas lento 0x%04X %.0f ms\n", nmsg, slow_id, slow_ms);
            fflush(stdout);
        }
    } hp;
    hp.mark();
    MSG msg;
    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) { abierta = false; break; }
        double m0 = psp_window_clock();
        TranslateMessage(&msg);
        DispatchMessage(&msg);
        double m1 = (psp_window_clock() - m0) * 1000.0;
        hp.nmsg++; if (m1 > hp.slow_ms) { hp.slow_ms = m1; hp.slow_id = msg.message; }
    }
    link_poll();
    hp.mark();
    if (!abierta) return;
    notice_show();
    if (restart_requested) { restart_requested = false; restart(); return; }
    if (psp_render_editor_take()) { render_editor(); if (!abierta) return; }
    if (psp_map_chooser_take()) { map_chooser(); if (!abierta) return; }
    hp.mark();
    leer_teclado();
    cursor_update();
    hp.mark();
    bool repite = false;
    if (repetir_n > 1 && !cuadro_nuevo && usar_gl && tex_ext) {
        if (!frec_rep.QuadPart) QueryPerformanceFrequency(&frec_rep);
        LARGE_INTEGER ahora;
        QueryPerformanceCounter(&ahora);
        double per = (double)frec_rep.QuadPart / (60.0 * repetir_n);
        if (t_rep.QuadPart && (double)(ahora.QuadPart - t_rep.QuadPart) >= per) { repite = true; t_rep = ahora; }
    }
    if (cuadro_nuevo || repite) {
        { static int first = 0; if (cuadro_nuevo && first < 2) psp_boot_mark(first++ ? "segundo cuadro" : "primer cuadro"); }
        if (cuadro_nuevo) { QueryPerformanceCounter(&t_rep); mid_begin(); }
        cuadro_nuevo = false;
        PERF(PZ_PRES);
        if (usar_gl) pintar_gl();
        else { HDC dc = GetDC(ventana); pintar_en(dc); ReleaseDC(ventana, dc); }
    }
    hp.mark();
    refrescar_titulo();
}

void psp_window_frame_ready() { cuadro_nuevo = true; n_fps++; }
bool psp_window_hook_due() { return ventana && (cuadro_nuevo || (mid_pend && psp_window_clock() >= mid_due)); }

void psp_window_repeat(int n) { repetir_n = n < 1 ? 1 : n; }

void psp_window_texture(unsigned t, int tw, int th, int uw, int uh, void* valla) {
    tex_ext = (GLuint)t; ext_tw = tw; ext_th = th;
    ext_su = tw ? (float)uw / (float)tw : 1.0f;
    ext_sv = th ? (float)uh / (float)th : 1.0f;
    if (valla_ext) glDeleteSync(valla_ext);
    valla_ext = (GLsync)valla;
}

void psp_window_texture_dual(unsigned t) { tex_dual = (GLuint)t; }

// short message for the player (network refusals); shown by the window between frames
static std::mutex notice_mtx;
static std::string notice_text;
void psp_window_notice(const char* utf8) { std::lock_guard<std::mutex> g(notice_mtx); notice_text = utf8 ? utf8 : ""; }
static void notice_show() {
    std::string t;
    { std::lock_guard<std::mutex> g(notice_mtx); t.swap(notice_text); }
    if (t.empty() || !ventana) return;
    int n = MultiByteToWideChar(CP_UTF8, 0, t.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n : 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, t.c_str(), -1, &w[0], n);
    MessageBoxW(ventana, w.c_str(), L"Multiplayer", MB_OK | MB_ICONINFORMATION);
}

void psp_window_target(int* w, int* h) { int dx, dy; destino(&dx, &dy, w, h); }

double psp_window_fps() { return fps_ultimo; }

double psp_window_aspect() {
    if (modo_vista() != 2 || cli_h < 1) return 480.0 / 272.0;
    return (double)cli_w / (double)cli_h;
}

uint32_t psp_window_buttons() { return osk_reciente() || txt_kb() ? 0u : botones; }
int psp_window_language() { return language; }
void psp_window_rumble(float fuerte, float debil, int ms) { rumble_request(fuerte, debil, ms); }
// BT3 rumble: k -1 the single local pad, k >= 0 local player k; replaces the strength, stops ms after the last call
void psp_window_rumble_set(int k, float fuerte, float debil, int ms) {
    if (k < 0 || local_players() < 2 || (k == 0 && player_pads == 0)) { if (k <= 0) rumble_set(fuerte, debil, ms); return; }
    if (k > 3) return;
    int pd = local_pad_dev(k);
    if (pd >= 0 && pl_mode[k] == 1) rumble_set_dev(pd, fuerte, debil, ms);
}
void psp_window_stick(uint8_t* x, uint8_t* y) { *x = stick_x; *y = stick_y; }
bool psp_window_report_requested() { bool p = informe_pedido; informe_pedido = false; return p; }
bool psp_window_capture_requested() { bool p = captura_pedida || psp_gpu_ab_more(); captura_pedida = false; return p; }
int psp_window_debug() { return depurar_var; }
int psp_window_aniso() { return aniso_idx; }
int psp_window_bias() { return sesgo_idx; }
bool psp_window_dump_requested() { bool p = volcar_pedido; volcar_pedido = false; return p; }
bool psp_window_scene_requested() { bool p = escena_pedida; escena_pedida = false; return p; }
bool psp_window_lod_toggle() { bool p = lod_conmuta; lod_conmuta = false; return p; }
bool psp_window_clock_requested() { bool p = reloj_pedido; reloj_pedido = false; return p; }
bool psp_window_rate_requested() { bool p = ritmo_pedido; ritmo_pedido = false; return p; }
bool psp_window_pos_requested() { bool p = pos_pedida; pos_pedida = false; return p; }

void psp_window_sleep(int ms) {   // high resolution timer when the system has it: Sleep can overshoot the frame deadline
    if (ms <= 0) return;
    static thread_local HANDLE t = nullptr; static thread_local bool tried = false;
    if (!tried) { tried = true; const char* e = getenv("TTT_HR_SLEEP"); if (!(e && *e == '0')) t = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002, TIMER_ALL_ACCESS); }
    if (t) { LARGE_INTEGER d; d.QuadPart = -(LONGLONG)ms * 10000; if (SetWaitableTimer(t, &d, 0, nullptr, nullptr, FALSE) && WaitForSingleObject(t, INFINITE) == WAIT_OBJECT_0) return; }
    Sleep(ms);
}
// benchmark end: its report opens in the default text viewer and the game closes
void psp_window_bm_end(const char* path) { if (path && *path) ShellExecuteA(nullptr, "open", path, nullptr, nullptr, SW_SHOWNORMAL); abierta = false; }
uint32_t psp_window_ram_mb() { MEMORYSTATUSEX m; m.dwLength = sizeof m; return GlobalMemoryStatusEx(&m) ? (uint32_t)(m.ullTotalPhys >> 20) : 0; }

unsigned psp_window_ms() { return (unsigned)GetTickCount(); }

double psp_window_clock() {
    return (pause_n > 0 ? pause_t0 : raw_clock()) - pause_total;
}


#elif defined(__ANDROID__)

namespace {
static SDL_Window* android_window = nullptr;
static SDL_GLContext android_gl = nullptr;
static TttGlesPresenter android_presenter{};
static TttVulkanPresenter android_vk_presenter{};
static bool android_use_vulkan = false;
// SDL lifecycle callbacks may run on Android's UI thread; hand off Vulkan recovery to the render thread.
static std::atomic<bool> android_vk_recreate_requested{false};
static std::vector<uint8_t> android_rgba;
static SDL_Gamepad* android_gamepad = nullptr;
static uint32_t android_buttons = 0;
static uint8_t android_stick_x = 128, android_stick_y = 128;
// On-screen controls (touch). Settings come from the launcher through the environment:
// TTT_TOUCH_ALPHA 0..100 (0 = hidden/off), TTT_TOUCH_SCALE 60..160, TTT_SCALE_MODE "stretch" (default) or "fit".
static ttt_touch::Controller android_touch;
static TttTouchOverlayGl android_overlay{};
static std::vector<ttt_touch::Prim> android_prims;
static int android_touch_alpha = 55;
static int android_touch_scale = 100;
static std::atomic<bool> android_touch_reset{false};
static bool android_overlay_ok = false;
static int android_touch_w = 0, android_touch_h = 0;
static inline int64_t android_finger_key(const SDL_TouchFingerEvent& f) {
    return (int64_t)f.fingerID ^ ((int64_t)f.touchID << 40);
}
// Called by SDL on the Android UI thread *before* it blocks the render thread: tell the watchdog this is a pause,
// not a hang (the game stops presenting frames while the app is in the background).
static bool SDLCALL android_lifecycle_watch(void*, SDL_Event* event) {
    switch (event->type) {
        case SDL_EVENT_WILL_ENTER_BACKGROUND: watchdog_pause.store(1); android_touch_reset.store(true); break;
        case SDL_EVENT_DID_ENTER_FOREGROUND: android_touch_reset.store(true); android_vk_recreate_requested.store(true); watchdog_pause.store(0); break;
        default: break;
    }
    return true;
}
static int android_env_int(const char* name, int def, int lo, int hi) {
    const char* v = getenv(name);
    if (!v || !*v) return def;
    return std::min(std::max(atoi(v), lo), hi);
}
static bool android_frame_ready = false;
static bool android_sdl_initialized = false;
static uint64_t android_fps_start = 0;
static unsigned android_fps_frames = 0;
static double android_fps_value = 0.0;
static int android_view_w = 480, android_view_h = 272;
static char android_osk_text[256] = {};
static int android_osk_limit = 31;
static int android_osk_result = 2;
static bool android_osk_active = false;
static void android_osk_finish(int result) {
    if (!android_osk_active) return;
    android_osk_result = result; android_osk_active = false;
    if (android_window) SDL_StopTextInput(android_window);
}
static void android_osk_append(const char* text) {
    if (!android_osk_active || !text) return;
    size_t used = strlen(android_osk_text);
    while (*text && used < sizeof(android_osk_text) - 1 && (int)used < android_osk_limit) {
        const unsigned char* p = (const unsigned char*)text;
        int count = p[0] < 0x80 ? 1 : (p[0] & 0xE0) == 0xC0 ? 2 : (p[0] & 0xF0) == 0xE0 ? 3 : (p[0] & 0xF8) == 0xF0 ? 4 : 0;
        if (!count) { ++text; continue; }
        bool valid = true;
        for (int i = 1; i < count; ++i) if (!p[i] || (p[i] & 0xC0) != 0x80) valid = false;
        if (!valid || used + (size_t)count > sizeof(android_osk_text) - 1 || (int)(used + (size_t)count) > android_osk_limit) break;
        memcpy(android_osk_text + used, text, (size_t)count); used += (size_t)count;
        android_osk_text[used] = 0; text += count;
    }
}
static void android_osk_backspace() {
    if (!android_osk_active) return;
    size_t n = strlen(android_osk_text); if (!n) return;
    do { --n; } while (n && (((unsigned char)android_osk_text[n] & 0xC0) == 0x80));
    android_osk_text[n] = 0;
}

static GLuint android_osk_program = 0, android_osk_texture = 0, android_osk_vao = 0;
static GLint android_osk_sampler = -1;
static std::vector<uint8_t> android_osk_pixels;
static int android_osk_tex_w = 0, android_osk_tex_h = 0;

static const char* android_osk_vs =
    "#version 300 es\n"
    "out vec2 uv;\n"
    "void main(){ vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));"
    "uv=vec2(p.x,1.0-p.y); gl_Position=vec4(p*2.0-1.0,0.0,1.0); }\n";
static const char* android_osk_fs =
    "#version 300 es\n"
    "precision mediump float; in vec2 uv; uniform sampler2D panel; out vec4 color;"
    "void main(){ color=texture(panel,uv); }\n";

static GLuint android_osk_compile(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    if (!sh) return 0;
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = GL_FALSE; glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) { char log[512] = {}; glGetShaderInfoLog(sh, sizeof(log), nullptr, log); fprintf(stderr, "TTT Android OSK: shader: %s\n", log); glDeleteShader(sh); return 0; }
    return sh;
}
static bool android_osk_gl_init() {
    const GLuint vs = android_osk_compile(GL_VERTEX_SHADER, android_osk_vs);
    const GLuint fs = android_osk_compile(GL_FRAGMENT_SHADER, android_osk_fs);
    if (!vs || !fs) { if (vs) glDeleteShader(vs); if (fs) glDeleteShader(fs); return false; }
    android_osk_program = glCreateProgram();
    glAttachShader(android_osk_program, vs); glAttachShader(android_osk_program, fs);
    glLinkProgram(android_osk_program); glDeleteShader(vs); glDeleteShader(fs);
    GLint ok = GL_FALSE; glGetProgramiv(android_osk_program, GL_LINK_STATUS, &ok);
    if (!ok) { char log[512] = {}; glGetProgramInfoLog(android_osk_program, sizeof(log), nullptr, log); fprintf(stderr, "TTT Android OSK: link: %s\n", log); glDeleteProgram(android_osk_program); android_osk_program = 0; return false; }
    android_osk_sampler = glGetUniformLocation(android_osk_program, "panel");
    glGenTextures(1, &android_osk_texture);
    glBindTexture(GL_TEXTURE_2D, android_osk_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenVertexArrays(1, &android_osk_vao);
    return android_osk_sampler >= 0 && android_osk_texture && android_osk_vao;
}
static void android_osk_gl_destroy() {
    if (android_osk_vao) glDeleteVertexArrays(1, &android_osk_vao);
    if (android_osk_texture) glDeleteTextures(1, &android_osk_texture);
    if (android_osk_program) glDeleteProgram(android_osk_program);
    android_osk_vao = android_osk_texture = android_osk_program = 0;
    android_osk_sampler = -1; android_osk_tex_w = android_osk_tex_h = 0;
    android_osk_pixels.clear();
}
static void android_osk_rect(int w, int h, int x, int y, int rw, int rh,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    int x0 = std::max(0, x), y0 = std::max(0, y);
    int x1 = std::min(w, x + rw), y1 = std::min(h, y + rh);
    for (int yy = y0; yy < y1; ++yy) for (int xx = x0; xx < x1; ++xx) {
        uint8_t* p = &android_osk_pixels[((size_t)yy * w + xx) * 4];
        const unsigned inv = 255u - a;
        p[0] = (uint8_t)((r * a + p[0] * inv) / 255u);
        p[1] = (uint8_t)((g * a + p[1] * inv) / 255u);
        p[2] = (uint8_t)((b * a + p[2] * inv) / 255u);
        p[3] = (uint8_t)(a + p[3] * inv / 255u);
    }
}
static const uint8_t* android_osk_glyph(char c) {
    static const uint8_t blank[7] = {};
    // Five-column, seven-row ASCII bitmap font: A-Z, 0-9 and common UI punctuation.
    static const uint8_t glyphs[36][7] = {
        {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
        {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
        {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
        {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
        {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
        {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
        {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
        {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
        {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
        {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
        {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
        {14,17,17,15,1,1,14}
    };
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return glyphs[c - 'A'];
    if (c >= '0' && c <= '9') return glyphs[26 + c - '0'];
    static const uint8_t colon[7]={0,4,4,0,4,4,0}, dash[7]={0,0,0,31,0,0,0};
    static const uint8_t period[7]={0,0,0,0,0,6,6}, slash[7]={1,2,2,4,8,8,16};
    static const uint8_t question[7]={14,17,1,2,4,0,4};
    static const uint8_t apost[7]={4,4,8,0,0,0,0};
    if (c==':') return colon; if (c=='-') return dash; if (c=='.') return period;
    if (c=='/') return slash; if (c=='?') return question; if (c=='\'') return apost;
    return blank;
}
static void android_osk_text_draw(int w, int h, int x, int y, const char* text,
                                  int scale, uint8_t r, uint8_t g, uint8_t b) {
    if (!text || scale < 1) return;
    for (const unsigned char* p=(const unsigned char*)text; *p; ++p) {
        if (*p==' ') { x += 4*scale; continue; }
        const uint8_t* rows = android_osk_glyph((char)*p);
        for (int yy=0; yy<7; ++yy) for (int xx=0; xx<5; ++xx)
            if (rows[yy] & (1u << (4-xx))) android_osk_rect(w,h,x+xx*scale,y+yy*scale,scale,scale,r,g,b,255);
        x += 6*scale;
        if (x > w - 8*scale) break;
    }
}
static void android_osk_draw() {
    if (!android_osk_active || android_view_w <= 0 || android_view_h <= 0) return;
    const int w=android_view_w, h=android_view_h;
    android_osk_pixels.assign((size_t)w*h*4, 0);
    const int scale=std::max(1,std::min(w/360,h/220));
    const int pw=std::min(w-24*scale,(w*82)/100), ph=std::min(h-24*scale,(h*58)/100);
    const int x=(w-pw)/2, y=std::max(8*scale,(h-ph)/2-10*scale), pad=12*scale;
    android_osk_rect(w,h,x+3*scale,y+3*scale,pw,ph,0,0,0,150);
    android_osk_rect(w,h,x,y,pw,ph,12,25,48,246);
    android_osk_rect(w,h,x,y,pw,3*scale,54,151,226,255);
    android_osk_rect(w,h,x+2*scale,y+2*scale,pw-4*scale,ph-4*scale,23,43,70,255);
    android_osk_text_draw(w,h,x+pad,y+pad,"PLAYER NAME",scale,235,244,255);
    const int fy=y+pad+18*scale, fh=34*scale;
    android_osk_rect(w,h,x+pad,fy,pw-2*pad,fh,4,10,22,255);
    android_osk_rect(w,h,x+pad,fy,pw-2*pad,2*scale,75,169,235,255);
    char visible[48]={};
    size_t n=strlen(android_osk_text), max=(size_t)std::max(1,(pw-2*pad-16*scale)/(6*scale));
    if (n>max) snprintf(visible,sizeof(visible),"...%s",android_osk_text+n-std::min(n,max-3));
    else snprintf(visible,sizeof(visible),"%s",android_osk_text);
    android_osk_text_draw(w,h,x+pad+7*scale,fy+13*scale,visible,scale,255,255,255);
    if (((SDL_GetTicks()/500)&1)==0) {
        int cx=x+pad+7*scale+(int)strlen(visible)*6*scale;
        android_osk_rect(w,h,std::min(cx,x+pw-pad-5*scale),fy+11*scale,2*scale,11*scale,255,255,255,255);
    }
    const int by=y+ph-30*scale;
    android_osk_rect(w,h,x+pad,by,pw/2-pad,20*scale,29,103,151,255);
    android_osk_rect(w,h,x+pw/2,by,pw/2-pad,20*scale,79,61,67,255);
    android_osk_text_draw(w,h,x+pad+5*scale,by+6*scale,"ENTER CONFIRM",scale,255,255,255);
    android_osk_text_draw(w,h,x+pw/2+5*scale,by+6*scale,"ESC CANCEL",scale,255,255,255);
    android_osk_text_draw(w,h,x+pad,y+ph-7*scale,"TYPE WITH THE ANDROID KEYBOARD",scale,170,193,218);

    if (android_use_vulkan) {
        for (int py=0; py<lien_h; ++py) {
            const int vy=std::min(h-1,(int)((int64_t)py*h/lien_h));
            for (int px=0; px<lien_w; ++px) {
                const int vx=std::min(w-1,(int)((int64_t)px*w/lien_w));
                const size_t si=((size_t)vy*w+vx)*4, di=((size_t)py*lien_w+px)*4;
                const float alpha=(float)android_osk_pixels[si+3]/255.0f;
                if (alpha<=0.0f) continue;
                const float inv=1.0f-alpha;
                for (int c=0;c<3;++c) android_rgba[di+c]=(uint8_t)std::clamp((int)(android_osk_pixels[si+c]*alpha+android_rgba[di+c]*inv),0,255);
            }
        }
        return;
    }
    if (!android_osk_program || !android_osk_texture || !android_osk_vao) return;
    glViewport(0,0,w,h); glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(android_osk_program); glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,android_osk_texture);
    if (android_osk_tex_w!=w || android_osk_tex_h!=h) {
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,android_osk_pixels.data());
        android_osk_tex_w=w; android_osk_tex_h=h;
    } else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,android_osk_pixels.data());
    glUniform1i(android_osk_sampler,0); glBindVertexArray(android_osk_vao);
    glDrawArrays(GL_TRIANGLES,0,3); glDisable(GL_BLEND);
}

static bool android_button(SDL_GamepadButton button) {
    return android_gamepad && SDL_GetGamepadButton(android_gamepad, button);
}

static void android_poll_events() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
            case SDL_EVENT_TEXT_INPUT: android_osk_append(event.text.text); break;
            case SDL_EVENT_KEY_DOWN:
                if (android_osk_active) {
                    if (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER) android_osk_finish(1);
                    else if (event.key.key == SDLK_ESCAPE || event.key.key == SDLK_AC_BACK) android_osk_finish(2);   // Back closes the IME: cancel instead of leaving the dialog open with no keyboard
                    else if (event.key.key == SDLK_BACKSPACE) android_osk_backspace();
                }
                break;
            case SDL_EVENT_QUIT:
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                abierta = false;
                break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                SDL_GetWindowSizeInPixels(android_window, &android_view_w, &android_view_h);
                if (android_use_vulkan) android_vk_presenter.suspended = true;
                break;
            case SDL_EVENT_FINGER_DOWN:
                android_touch.down(android_finger_key(event.tfinger), event.tfinger.x * (float)android_view_w,
                                   event.tfinger.y * (float)android_view_h);
                break;
            case SDL_EVENT_FINGER_MOTION:
                android_touch.move(android_finger_key(event.tfinger), event.tfinger.x * (float)android_view_w,
                                   event.tfinger.y * (float)android_view_h);
                break;
            case SDL_EVENT_FINGER_UP:
            case SDL_EVENT_FINGER_CANCELED:
                android_touch.up(android_finger_key(event.tfinger));
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                android_touch.cancel_all();
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
                if (!android_gamepad) android_gamepad = SDL_OpenGamepad(event.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (android_gamepad && SDL_GetGamepadID(android_gamepad) == event.gdevice.which) {
                    SDL_CloseGamepad(android_gamepad);
                    android_gamepad = nullptr;
                }
                break;
            default:
                break;
        }
    }

    if (android_touch_w != android_view_w || android_touch_h != android_view_h) {
        android_touch_w = android_view_w; android_touch_h = android_view_h;
        android_touch.set_view(android_view_w, android_view_h, (float)android_touch_scale / 100.0f);
    }
    if (android_touch_reset.exchange(false)) android_touch.cancel_all();

    uint32_t b = 0;
    if (android_button(SDL_GAMEPAD_BUTTON_BACK)) b |= 0x0001u;
    if (android_button(SDL_GAMEPAD_BUTTON_START)) b |= 0x0008u;
    if (android_button(SDL_GAMEPAD_BUTTON_DPAD_UP)) b |= 0x0010u;
    if (android_button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) b |= 0x0020u;
    if (android_button(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) b |= 0x0040u;
    if (android_button(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) b |= 0x0080u;
    if (android_button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) b |= 0x0100u;
    if (android_button(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) b |= 0x0200u;
    if (android_button(SDL_GAMEPAD_BUTTON_NORTH)) b |= 0x1000u;
    if (android_button(SDL_GAMEPAD_BUTTON_EAST)) b |= 0x2000u;
    if (android_button(SDL_GAMEPAD_BUTTON_SOUTH)) b |= 0x4000u;
    if (android_button(SDL_GAMEPAD_BUTTON_WEST)) b |= 0x8000u;
    if (android_gamepad) {
        const Sint16 x = SDL_GetGamepadAxis(android_gamepad, SDL_GAMEPAD_AXIS_LEFTX);
        const Sint16 y = SDL_GetGamepadAxis(android_gamepad, SDL_GAMEPAD_AXIS_LEFTY);
        android_stick_x = (uint8_t)std::clamp(128 + (int)x / 256, 0, 255);
        android_stick_y = (uint8_t)std::clamp(128 + (int)y / 256, 0, 255);
        if (SDL_GetGamepadAxis(android_gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 12000) b |= 0x0100u;
        if (SDL_GetGamepadAxis(android_gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 12000) b |= 0x0200u;
    } else {
        android_stick_x = android_stick_y = 128;
    }

    // On-screen controls (off when the launcher sets the opacity to 0).
    // A connected physical controller stays active and combines with touch input.
    if (android_touch_alpha > 0) {
        b |= android_touch.buttons();
        const uint8_t tx = android_touch.stick_x(), ty = android_touch.stick_y();
        if (tx != 128 || ty != 128) { android_stick_x = tx; android_stick_y = ty; }
    }
    android_buttons = b;
}


static float android_vk_seg_dist(float x, float y, float ax, float ay, float bx, float by) {
    const float dx=bx-ax, dy=by-ay, d=dx*dx+dy*dy;
    const float t=d>0.0001f ? std::clamp(((x-ax)*dx+(y-ay)*dy)/d,0.0f,1.0f) : 0.0f;
    const float ex=x-(ax+t*dx), ey=y-(ay+t*dy);
    return std::sqrt(ex*ex+ey*ey);
}
static void android_vk_touch_overlay() {
    if (android_touch_alpha<=0 || android_gamepad || android_view_w<=0 || android_view_h<=0) return;
    android_prims.clear();
    android_touch.primitives(&android_prims);
    const float sx=(float)lien_w/(float)android_view_w, sy=(float)lien_h/(float)android_view_h;
    const float opacity=(float)android_touch_alpha/100.0f;
    for (const ttt_touch::Prim& p : android_prims) {
        const float cx=p.cx*sx, cy=p.cy*sy, rx=std::max(1.0f,p.rx*sx), ry=std::max(1.0f,p.ry*sy);
        const int x0=std::max(0,(int)std::floor(cx-rx-1)), x1=std::min(lien_w-1,(int)std::ceil(cx+rx+1));
        const int y0=std::max(0,(int)std::floor(cy-ry-1)), y1=std::min(lien_h-1,(int)std::ceil(cy+ry+1));
        const uint32_t tint=p.tint ? p.tint : 0xFFFFFFu;
        const float bright=0.25f*p.lit;
        const float cr=std::min(1.0f,((tint>>16)&255)/255.0f*(1.0f-bright)+bright);
        const float cg=std::min(1.0f,((tint>>8)&255)/255.0f*(1.0f-bright)+bright);
        const float cb=std::min(1.0f,(tint&255)/255.0f*(1.0f-bright)+bright);
        for(int y=y0;y<=y1;y++) for(int x=x0;x<=x1;x++) {
            const float nx=((float)x+0.5f-cx)/rx, ny=((float)y+0.5f-cy)/ry;
            const float ax=std::fabs(nx), ay=std::fabs(ny);
            float a=0.0f;
            const auto line=[&](float x1f,float y1f,float x2f,float y2f,float width) {
                return android_vk_seg_dist(nx,ny,x1f,y1f,x2f,y2f)<=width;
            };
            switch(p.kind) {
                case ttt_touch::kStickBase: a=(nx*nx+ny*ny<=1.0f)?0.18f:0.0f; break;
                case ttt_touch::kStickKnob: a=(nx*nx+ny*ny<=1.0f)?(0.34f+0.24f*p.lit):0.0f; break;
                case ttt_touch::kDpadBase: a=((ax<0.38f&&ay<1.0f)||(ay<0.38f&&ax<1.0f))?0.22f:0.0f; break;
                case ttt_touch::kDpadArrow: {
                    float qx=nx,qy=ny;
                    if(p.param>0.5f&&p.param<1.5f){qx=ny;qy=-nx;}
                    else if(p.param>1.5f&&p.param<2.5f){qy=-ny;}
                    else if(p.param>2.5f){qx=-ny;qy=nx;}
                    a=(qy<0.55f&&qy>-0.85f&&std::fabs(qx)<(0.55f-qy)*0.72f)?(0.35f+0.5f*p.lit):0.0f;
                    break;
                }
                case ttt_touch::kFaceDisc: a=(nx*nx+ny*ny<=1.0f)?(0.24f+0.28f*p.lit):0.0f; break;
                case ttt_touch::kGlyphCircle: a=(std::fabs(std::sqrt(nx*nx+ny*ny)-0.52f)<0.09f)?0.95f:0.0f; break;
                case ttt_touch::kGlyphCross: a=(line(-0.48f,-0.48f,0.48f,0.48f,0.09f)||line(-0.48f,0.48f,0.48f,-0.48f,0.09f))?0.95f:0.0f; break;
                case ttt_touch::kGlyphSquare: a=(ax<0.55f&&ay<0.55f&&std::max(ax,ay)>0.40f)?0.95f:0.0f; break;
                case ttt_touch::kGlyphTriangle: a=(line(0,-0.58f,0.55f,0.42f,0.08f)||line(0.55f,0.42f,-0.55f,0.42f,0.08f)||line(-0.55f,0.42f,0,-0.58f,0.08f))?0.95f:0.0f; break;
                case ttt_touch::kShoulder: a=(ax<0.95f&&ay<0.72f)?(0.24f+0.25f*p.lit):0.0f; break;
                case ttt_touch::kPill: a=(ax<0.95f&&ay<0.95f)?(0.24f+0.25f*p.lit):0.0f; break;
                case ttt_touch::kGlyphL: a=(line(-0.42f,-0.62f,-0.42f,0.62f,0.13f)||line(-0.42f,0.62f,0.5f,0.62f,0.13f))?0.95f:0.0f; break;
                case ttt_touch::kGlyphR: a=(line(-0.42f,-0.62f,-0.42f,0.62f,0.13f)||line(-0.42f,-0.62f,0.32f,-0.62f,0.13f)||line(0.32f,-0.62f,0.42f,0.0f,0.13f)||line(0.42f,0.0f,-0.42f,0.0f,0.13f)||line(-0.1f,0.0f,0.42f,0.62f,0.13f))?0.95f:0.0f; break;
                case ttt_touch::kIconStart: a=(nx> -0.45f&&nx<0.55f&&std::fabs(ny)<(0.55f-nx)*0.8f)?0.9f:0.0f; break;
                case ttt_touch::kIconSelect: a=(line(-0.55f,-0.28f,0.55f,-0.28f,0.12f)||line(-0.55f,0.28f,0.55f,0.28f,0.12f))?0.9f:0.0f; break;
            }
            a*=opacity;
            if(a<=0.003f) continue;
            uint8_t* d=android_rgba.data()+((size_t)y*lien_w+x)*4;
            const float inv=1.0f-a;
            d[0]=(uint8_t)std::clamp((int)(d[0]*inv+cr*255.0f*a),0,255);
            d[1]=(uint8_t)std::clamp((int)(d[1]*inv+cg*255.0f*a),0,255);
            d[2]=(uint8_t)std::clamp((int)(d[2]*inv+cb*255.0f*a),0,255);
        }
    }
}
static void android_present_frame() {
    if (!android_window || (!android_gl && !android_use_vulkan) || !android_frame_ready) return;
    android_frame_ready = false;
    const size_t count = (size_t)lien_w * (size_t)lien_h;
    android_rgba.resize(count * 4);
    // The software GE framebuffer stores 0xAARRGGBB words on Android's
    // little-endian ARM64 target. Convert explicitly to RGBA8 for GLES.
    for (size_t i = 0; i < count; ++i) {
        const uint32_t px = pixeles[i];
        android_rgba[i * 4 + 0] = (uint8_t)(px >> 16);
        android_rgba[i * 4 + 1] = (uint8_t)(px >> 8);
        android_rgba[i * 4 + 2] = (uint8_t)px;
        android_rgba[i * 4 + 3] = 0xff;
    }
    SDL_GetWindowSizeInPixels(android_window, &android_view_w, &android_view_h);
    if (android_use_vulkan) { android_vk_touch_overlay(); android_osk_draw(); }
    if (android_vk_recreate_requested.exchange(false) && android_use_vulkan) android_vk_presenter.suspended = true;
    if (android_use_vulkan && android_vk_presenter.suspended) {
        ttt_vulkan_presenter_destroy(&android_vk_presenter);
        if (!ttt_vulkan_presenter_init(&android_vk_presenter, android_window)) {
            fprintf(stderr, "TTT Android: no se pudo recrear el swapchain Vulkan; se detiene la presentacion\n");
            return;
        }
    }
    const bool presented = android_use_vulkan
        ? ttt_vulkan_presenter_draw(&android_vk_presenter, android_rgba.data(), lien_w, lien_h)
        : ttt_gles_presenter_draw(&android_presenter, android_rgba.data(), lien_w, lien_h, android_view_w, android_view_h);
    if (presented) {
        if (!android_use_vulkan && android_overlay_ok && android_touch_alpha > 0 && !android_gamepad) {
            android_prims.clear();
            android_touch.primitives(&android_prims);
            ttt_touch_overlay_draw(&android_overlay, android_prims, android_view_w, android_view_h,
                                   (float)android_touch_alpha / 100.0f);
        }
        if (!android_use_vulkan) {
            android_osk_draw();
            SDL_GL_SwapWindow(android_window);
        }
    }
    const uint64_t now = SDL_GetTicks();
    if (!android_fps_start) android_fps_start = now;
    ++android_fps_frames;
    const uint64_t elapsed = now - android_fps_start;
    if (elapsed >= 500) {
        android_fps_value = (double)android_fps_frames * 1000.0 / (double)elapsed;
        android_fps_frames = 0;
        android_fps_start = now;
    }
}
} // namespace

bool psp_window_init(int esc) {
    escala = esc < 1 ? 1 : esc;
    android_frame_ready = false;
    android_buttons = 0;
    android_stick_x = android_stick_y = 128;
    android_touch.cancel_all();
    android_touch_w = android_touch_h = 0;
    android_touch_alpha = android_env_int("TTT_TOUCH_ALPHA", 55, 0, 100);
    android_touch_scale = android_env_int("TTT_TOUCH_SCALE", 100, 60, 160);
    android_fps_start = 0;
    android_fps_frames = 0;
    android_fps_value = 0.0;
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_AddEventWatch(android_lifecycle_watch, nullptr);
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO)) {
        fprintf(stderr, "TTT Android: SDL init failed: %s\n", SDL_GetError());
        return false;
    }
    android_sdl_initialized = true;
    const char* requested_api = getenv("TTT_GPU_API");
    const bool request_vulkan = requested_api && strcmp(requested_api, "vulkan") == 0;
    if (request_vulkan) {
        android_window = SDL_CreateWindow("Tenkaichi Tag Team", 960, 544,
            SDL_WINDOW_VULKAN | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (android_window && ttt_vulkan_presenter_init(&android_vk_presenter, android_window)) {
            android_use_vulkan = true;
            const char* mode = getenv("TTT_SCALE_MODE");
            android_vk_presenter.scale_mode = (mode && strcmp(mode, "fit") == 0) ? 0 : 1;
            fprintf(stderr, "TTT Android: backend Vulkan activo (rasterizador GE sigue siendo software)\n");
        } else {
            fprintf(stderr, "TTT Android: Vulkan no pudo inicializarse; fallback a GLES: %s\n", SDL_GetError());
            if (android_window) { SDL_DestroyWindow(android_window); android_window = nullptr; }
            ttt_vulkan_presenter_destroy(&android_vk_presenter);
        }
    }
    if (!android_use_vulkan) {
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
        android_window = SDL_CreateWindow("Tenkaichi Tag Team", 960, 544,
            SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
        if (!android_window) { fprintf(stderr, "TTT Android: SDL window failed: %s\n", SDL_GetError()); psp_window_shutdown(); return false; }
        android_gl = SDL_GL_CreateContext(android_window);
        if (!android_gl || !SDL_GL_MakeCurrent(android_window, android_gl)) { fprintf(stderr, "TTT Android: GLES context failed: %s\n", SDL_GetError()); psp_window_shutdown(); return false; }
        if (!ttt_gles_presenter_init(&android_presenter)) { fprintf(stderr, "TTT Android: GLES presenter init failed\n"); psp_window_shutdown(); return false; }
    }
    if (!android_use_vulkan) {
        const char* mode = getenv("TTT_SCALE_MODE");
        android_presenter.scale_mode = (mode && strcmp(mode, "fit") == 0) ? 0 : 1;
        android_overlay_ok = ttt_touch_overlay_init(&android_overlay);
        if (!android_overlay_ok) fprintf(stderr, "TTT Android: los controles tactiles no se pueden dibujar (shader)\n");
        if (!android_osk_gl_init()) fprintf(stderr, "TTT Android: no se pudo inicializar el panel visual OSK GLES\n");
    } else { fprintf(stderr, "TTT Android: overlay tactil y panel OSK GLES desactivados en Vulkan (pendiente de port)\n"); }
    SDL_GetWindowSizeInPixels(android_window, &android_view_w, &android_view_h);
    fprintf(stderr, "TTT Android: ventana %dx%d, backend %s, controles tactiles %s (opacidad %d%%, escala %d%%)\n", android_view_w, android_view_h,
            android_use_vulkan ? "Vulkan" : (android_presenter.scale_mode ? "GLES estirada" : "GLES proporcional"),
            android_touch_alpha > 0 ? "activados" : "desactivados", android_touch_alpha, android_touch_scale);
    abierta = true;
    android_poll_events();
    return true;
}

void psp_window_wait(volatile bool* done) {
    while (done && !*done && abierta) {
        android_poll_events();
        SDL_Delay(12);
    }
}

void psp_window_paint() {
    if (!abierta || !android_window) return;
    android_poll_events();
    android_present_frame();
}

void psp_window_frame_ready() { android_frame_ready = true; }
void psp_window_shutdown() {
    abierta = false;
    android_frame_ready = false;
    android_buttons = 0;
    android_stick_x = android_stick_y = 128;
    android_touch.cancel_all();
    android_fps_start = 0;
    android_fps_frames = 0;
    android_fps_value = 0.0;
    SDL_RemoveEventWatch(android_lifecycle_watch, nullptr);
    watchdog_pause.store(0);
    if (android_gamepad) { SDL_CloseGamepad(android_gamepad); android_gamepad = nullptr; }
    if (android_overlay_ok && android_gl) { ttt_touch_overlay_destroy(&android_overlay); android_overlay_ok = false; }
    if (android_gl) android_osk_gl_destroy();
    ttt_gles_presenter_destroy(&android_presenter);
    ttt_vulkan_presenter_destroy(&android_vk_presenter);
    android_use_vulkan = false;
    android_rgba.clear();
    if (android_gl) { SDL_GL_MakeCurrent(android_window, nullptr); SDL_GL_DestroyContext(android_gl); android_gl = nullptr; }
    if (android_window) { SDL_DestroyWindow(android_window); android_window = nullptr; }
    if (android_sdl_initialized) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD | SDL_INIT_AUDIO);
        android_sdl_initialized = false;
    }
}
bool psp_window_hook_due() { return android_frame_ready; }
void psp_window_texture(unsigned, int, int, int, int, void*) {}
double psp_window_present_gpu(bool) { return -1.0; }
void psp_window_texture_dual(unsigned) {}
void psp_window_texture_mid(unsigned, int) {}
void psp_window_mid_stats(int* n, double* avg, double* mx) { if (n) *n = 0; if (avg) *avg = 0; if (mx) *mx = 0; }
double psp_window_mid_due() { return 0.0; }
void psp_window_mid_paint() {}
void psp_window_notice(const char* utf8) {
    if (utf8 && *utf8) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "TTTRecomp", utf8, android_window);
}
void psp_window_repeat(int) {}
void psp_window_target(int* w, int* h) {
    int vw = 480, vh = 272;
    if (android_window) SDL_GetWindowSizeInPixels(android_window, &vw, &vh);
    const double aspect = 480.0 / 272.0;
    int dw = vw, dh = (int)((double)vw / aspect);
    if (dh > vh) { dh = vh; dw = (int)((double)vh * aspect); }
    if (w) *w = dw;
    if (h) *h = dh;
}
double psp_window_fps() { return android_fps_value; }
double psp_window_aspect() { return 480.0 / 272.0; }
uint32_t psp_window_buttons() { return android_buttons; }
void psp_window_sample() { android_poll_events(); }
void psp_window_lat(int, int) {}
void psp_window_busy(int, int, int) {}
int psp_window_language() { return 1; }
void psp_window_rumble(float strong, float weak, int ms) {
    if (android_gamepad) {
        const Uint16 low = (Uint16)std::clamp((int)(strong * 65535.0f), 0, 65535);
        const Uint16 high = (Uint16)std::clamp((int)(weak * 65535.0f), 0, 65535);
        SDL_RumbleGamepad(android_gamepad, low, high, (Uint32)std::max(ms, 0));
    }
}
void psp_window_rumble_set(int, float strong, float weak, int ms) { psp_window_rumble(strong, weak, ms); }
void psp_window_stick(uint8_t* x, uint8_t* y) {
    if (x) *x = android_stick_x;
    if (y) *y = android_stick_y;
}
int psp_input_local(int, uint32_t* buttons, uint8_t* x, uint8_t* y) {
    if (buttons) *buttons = android_buttons;
    if (x) *x = android_stick_x;
    if (y) *y = android_stick_y;
    return 1;
}
bool psp_window_report_requested() { return false; }
bool psp_window_capture_requested() { return false; }
int psp_window_debug() { return 0; }
int psp_window_aniso() { return 0; }
int psp_window_bias() { return 0; }
bool psp_window_dump_requested() { return false; }
bool psp_window_scene_requested() { return false; }
bool psp_window_lod_toggle() { return false; }
void psp_window_osk_open(const char*, const char* initial, int limit) {
    snprintf(android_osk_text, sizeof(android_osk_text), "%s", initial ? initial : "");
    android_osk_limit = limit > 0 ? std::min(limit, (int)sizeof(android_osk_text) - 1) : 31;
    if ((int)strlen(android_osk_text) > android_osk_limit) android_osk_text[android_osk_limit] = 0;
    android_osk_result = 0; android_osk_active = true;
    if (android_window) SDL_StartTextInput(android_window);
}
void psp_window_text_capture(int) {}
int psp_window_text_pop() { return 0; }
int psp_window_osk_state(char* out, int cap) {
    if (android_osk_active) return 0;
    if (out && cap > 0) snprintf(out, (size_t)cap, "%s", android_osk_text);
    return android_osk_result;
}
bool psp_window_clock_requested() { return false; }
bool psp_window_rate_requested() { return false; }
bool psp_window_pos_requested() { return false; }
void psp_window_sleep(int ms) { if (ms > 0) SDL_Delay((Uint32)ms); }
void psp_window_bm_end(const char*) { abierta = false; }
uint32_t psp_window_ram_mb() { return 0; }
unsigned psp_window_ms() { return (unsigned)SDL_GetTicks(); }
double psp_window_clock() { return (double)SDL_GetTicksNS() / 1000000000.0; }

void psp_link_queue(const char*) {}

#endif

bool psp_window_open() { return abierta; }

uint32_t* psp_window_pixels() { return pixeles; }

uint32_t* psp_window_canvas(int w, int h) {
    if (w != lien_w || h != lien_h) {
        lienzo.resize((size_t)w * h);
        lien_w = w; lien_h = h;
        pixeles = lienzo.data();
    }
    return pixeles;
}
