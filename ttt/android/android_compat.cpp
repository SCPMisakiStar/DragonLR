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
void psp_cheat_menu() {}
int psp_cheat_take() { return 0; }
void psp_cheat_done() {}
void psp_voice_store(const std::string&) {}
void net_online_set_players(int) {}
bool bmk_on() { return false; }
