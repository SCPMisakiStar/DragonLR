#include "psp.h"
#include "net/online.h"
#include <atomic>
#include <cstdint>
#include <string>

// Explicit Android capability boundary for optional desktop-only overlays.
// These preserve normal game strings and keep unsupported UI add-ons inert.
std::atomic<uint32_t> psp_icon_gen{0};
uint32_t icons_glyph_table() { return 0; }
int icons_glyph_of(uint32_t) { return 0; }
uint32_t icons_text(uint32_t) { return 0; }
int icons_slot_page(int) { return -1; }
int icons_page_of(const char*, const char*) { return -1; }
int icons_pages_n() { return 0; }
std::string icons_page_core(int, bool) { return {}; }
uint32_t icons_epoch(int) { return 0; }
void icons_bound(int) {}
bool icons_compose(int, uint32_t, int, int, int, int, const uint32_t*, bool, int* ow, int* oh, const uint32_t** opx) {
    if (ow) *ow = 0; if (oh) *oh = 0; if (opx) *opx = nullptr; return false;
}
bool icons_compose_as(int, uint32_t, int, int, int, int, const uint32_t*, bool, int, int) { return false; }
void psp_cheat_menu() {}
int psp_cheat_take() { return 0; }
void psp_cheat_done() {}
int psp_ui_activity() { return 0; }
void psp_voice_store(const std::string&) {}
void net_online_set_players(int) {}
bool bmk_on() { return false; }
