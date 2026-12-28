// Modo interprete: tablas que antes generaba el recompilador (tablas.cpp, game_data.cpp), leidas en
// tiempo de ejecucion del EBOOT del usuario y de los datos del puerto (recomp.txt, psp_nids.json).
#include "psp.h"
#include "cpu/interp.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <deque>
#include <vector>

Bank* BANKS = nullptr;
int BANKS_N = 0;
Import* IMPORTS = nullptr;
int IMPORTS_N = 0;

uint32_t GAME_CONV60[64];
int GAME_CONV60_N = 0;
const char* GAME_FREE_CLASSES = "";
const char* GAME_LEGACY_ENV[96][2];
int GAME_LEGACY_ENV_N = 0;

static const int MAX_BANKS = 512;
static std::string g_free_classes;
static std::deque<std::string> g_strings;   // mantiene vivas las cadenas de los punteros anteriores

static bool read_file(const char* path, std::string* out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    out->resize((size_t)n);
    bool ok = n == 0 || fread(&(*out)[0], 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    return ok;
}

static const char* keep(const std::string& s) {
    g_strings.push_back(s);
    return g_strings.back().c_str();
}

// Un banco por cada overlay que el juego carga; ya no hay tablas de funciones (las direcciones se
// interpretan), el banco solo identifica el overlay activo (indice de packfile).
void psp_interp_bank(int indice) {
    if (!BANKS || BANKS_N >= MAX_BANKS) return;
    char name[32];
    snprintf(name, sizeof name, "ovl%d", indice);
    BANKS[BANKS_N].nombre = keep(name);
    BANKS[BANKS_N].indice = indice;
    BANKS[BANKS_N].tab = nullptr;
    BANKS[BANKS_N].n = 0;
    BANKS_N++;
}

// ---- recomp.txt: conv60, free_classes, legacy_env (lo demas lo lee interp_load_config) ------------
static void load_game_data(const std::string& txt) {
    std::string sect;
    size_t i = 0;
    while (i < txt.size()) {
        size_t e = txt.find('\n', i);
        if (e == std::string::npos) e = txt.size();
        std::string line = txt.substr(i, e - i);
        i = e + 1;
        size_t h = line.find('#');
        if (h != std::string::npos) line.resize(h);
        size_t a = line.find_first_not_of(" \t\r");
        if (a == std::string::npos) continue;
        size_t b = line.find_last_not_of(" \t\r");
        line = line.substr(a, b - a + 1);
        if (line[0] == '[') { size_t r = line.find(']'); sect = line.substr(1, r == std::string::npos ? std::string::npos : r - 1); continue; }
        if (sect == "conv60") {
            const char* p = line.c_str();
            while (*p) {
                char* ep;
                unsigned long v = strtoul(p, &ep, 16);
                if (ep == p) break;
                if (GAME_CONV60_N < 64) GAME_CONV60[GAME_CONV60_N++] = (uint32_t)v;
                p = ep;
            }
        } else if (sect == "free_classes") {
            if (!g_free_classes.empty()) g_free_classes += ",";
            std::string t;
            for (char ch : line) { if (ch == ' ' || ch == '\t') { if (!t.empty()) { g_free_classes += t + ","; t.clear(); } } else t += ch; }
            g_free_classes += t;
            while (!g_free_classes.empty() && g_free_classes.back() == ',') g_free_classes.pop_back();
        } else if (sect == "legacy_env") {
            size_t sp = line.find_first_of(" \t");
            if (sp == std::string::npos || GAME_LEGACY_ENV_N >= 96) continue;
            size_t b2 = line.find_first_not_of(" \t", sp);
            if (b2 == std::string::npos) continue;
            GAME_LEGACY_ENV[GAME_LEGACY_ENV_N][0] = keep(line.substr(0, sp));
            GAME_LEGACY_ENV[GAME_LEGACY_ENV_N][1] = keep(line.substr(b2));
            GAME_LEGACY_ENV_N++;
        }
    }
    GAME_FREE_CLASSES = keep(g_free_classes);
}

// ---- psp_nids.json: {"Libreria": {"NID": "nombre", ...}, ...} -------------------------------------
struct NidName { std::string lib; uint32_t nid; std::string name; };
static std::vector<NidName> g_nids;

static void parse_nids(const std::string& js) {
    size_t i = 0, n = js.size();
    int depth = 0;
    std::string lib, key;
    auto str = [&](std::string* out) {
        out->clear();
        i++;   // comilla de apertura
        while (i < n && js[i] != '"') { if (js[i] == '\\' && i + 1 < n) i++; *out += js[i++]; }
        i++;
    };
    while (i < n) {
        char ch = js[i];
        if (ch == '{') { depth++; i++; }
        else if (ch == '}') { depth--; i++; }
        else if (ch == '"') {
            std::string s;
            str(&s);
            while (i < n && (js[i] == ' ' || js[i] == '\n' || js[i] == '\r' || js[i] == '\t')) i++;
            if (i < n && js[i] == ':') {
                i++;
                while (i < n && (js[i] == ' ' || js[i] == '\n' || js[i] == '\r' || js[i] == '\t')) i++;
                if (depth == 1) lib = s;
                else if (depth == 2 && i < n && js[i] == '"') {
                    std::string name;
                    str(&name);
                    g_nids.push_back({lib, (uint32_t)strtoul(s.c_str(), nullptr, 16), name});
                }
            }
        } else i++;
    }
}

static const char* nid_name(const std::string& lib, uint32_t nid) {
    const NidName* loose = nullptr;
    for (const auto& e : g_nids) {
        if (e.nid != nid) continue;
        if (e.lib == lib) return e.name.c_str();
        if (!loose) loose = &e;
    }
    return loose ? loose->name.c_str() : "";
}

static bool guest_range_ok(uint32_t va, uint64_t bytes) {
    const uint64_t limit = (uint64_t)psp_mem_mask + 1u;
    return psp_mem && (uint64_t)va <= limit && bytes <= limit - (uint64_t)va;
}

static bool cstr_at(uint32_t va, std::string* out) {
    if (!out || !guest_range_ok(va, 1)) return false;
    out->clear();
    for (uint32_t k = 0; k < 64; ++k) {
        if (!guest_range_ok(va + k, 1)) return false;
        char ch = (char)psp_l8(va + k);
        if (!ch) return !out->empty();
        out->push_back(ch);
    }
    return false; // PSP library names must terminate within the bounded field.
}

// Tabla de importaciones del modulo principal ya cargado en psp_mem.
// Rechaza cabeceras truncadas y punteros a NID/stubs fuera de la RAM guest.
static int load_imports(uint32_t a, uint32_t fin) {
    if (!psp_mem || (a & 3u) || (fin & 3u) || a >= fin ||
        !guest_range_ok(a, (uint64_t)fin - a)) return -1;
    std::vector<Import> v;
    while (a < fin) {
        const uint32_t remaining = fin - a;
        if (remaining < 20u) return -1;
        const uint32_t nm_ptr = psp_l32(a);
        const uint32_t tam = psp_l8(a + 8);
        const uint32_t nfun = psp_l16(a + 10);
        const uint32_t nid_tab = psp_l32(a + 12), stub_tab = psp_l32(a + 16);
        if (tam == 0) break;
        const uint64_t entry_bytes = (uint64_t)tam * 4u;
        if (tam < 5u || entry_bytes > remaining) return -1;
        const uint64_t nid_bytes = (uint64_t)nfun * 4u;
        const uint64_t stub_bytes = (uint64_t)nfun * 8u;
        if (nfun && (!guest_range_ok(nid_tab, nid_bytes) ||
                     !guest_range_ok(stub_tab, stub_bytes))) return -1;
        std::string lib;
        if (!cstr_at(nm_ptr, &lib)) return -1;
        const char* libp = keep(lib);
        for (uint32_t i = 0; i < nfun; ++i) {
            const uint32_t nid = psp_l32(nid_tab + i * 4u);
            v.push_back({libp, nid, keep(nid_name(lib, nid)), stub_tab + i * 8u});
        }
        a += (uint32_t)entry_bytes;
    }
    if (v.size() > 0x7FFFFFFFu) return -1;
    Import* imports = (Import*)malloc(sizeof(Import) * (v.size() ? v.size() : 1));
    if (!imports) return -1;
    for (size_t i = 0; i < v.size(); ++i) imports[i] = v[i];
    IMPORTS = imports;
    IMPORTS_N = (int)v.size();
    return IMPORTS_N;
}

// Llamar despues de cargar el EBOOT en psp_mem y antes de ejecutar nada.
bool psp_interp_init(const char* recomp_path, const char* nids_path, uint32_t imp_begin, uint32_t imp_end) {
    std::string recomp, nids;
    if (!read_file(recomp_path, &recomp)) { fprintf(stderr, "interprete: no puedo leer %s\n", recomp_path); return false; }
    if (!read_file(nids_path, &nids)) { fprintf(stderr, "interprete: no puedo leer %s\n", nids_path); return false; }
    if (!imp_begin || imp_end <= imp_begin) { fprintf(stderr, "interprete: el ELF no trae tabla de importaciones\n"); return false; }
    parse_nids(nids);
    BANKS = (Bank*)calloc(MAX_BANKS, sizeof(Bank));
    if (!BANKS) { fprintf(stderr, "interprete: sin memoria para la tabla de bancos\\n"); return false; }
    BANKS[0].nombre = "principal";
    BANKS[0].indice = -1;
    BANKS_N = 1;
    int imp = load_imports(imp_begin, imp_end);
    if (imp < 0) {
        fprintf(stderr, "interprete: tabla de importaciones mal formada o fuera de limites\\n");
        free(BANKS); BANKS = nullptr; BANKS_N = 0;
        return false;
    }
    load_game_data(recomp);
    interp_clear();
    int marked = interp_load_config(recomp.data(), recomp.size());
    psp_interp_active = true;
    printf("interprete: %d importaciones, %d direcciones marcadas, %d nombres NID\n", imp, marked, (int)g_nids.size());
    return true;
}
