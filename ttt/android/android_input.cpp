#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdlib>
#include <array>
#include <mutex>
#include <vector>
#include <cmath>

namespace {
std::mutex local_input_mutex;
bool local_join_enabled = false;
bool local_manual_enabled = false;
std::array<SDL_JoystickID, 4> local_player_devices{{0, 0, 0, 0}};

std::vector<SDL_JoystickID> current_gamepads() {
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    std::vector<SDL_JoystickID> result;
    if (ids && count > 0) result.assign(ids, ids + count);
    if (ids) SDL_free(ids);
    return result;
}
bool gamepad_pressed(SDL_JoystickID id) {
    SDL_Gamepad* pad = SDL_OpenGamepad(id);
    if (!pad) return false;
    bool pressed = false;
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && !pressed; ++b)
        pressed = SDL_GetGamepadButton(pad, (SDL_GamepadButton)b);
    if (!pressed) {
        constexpr Sint16 deadzone = 12000;
        for (int a = 0; a < SDL_GAMEPAD_AXIS_COUNT && !pressed; ++a)
            pressed = std::abs((int)SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)a)) > deadzone;
    }
    SDL_CloseGamepad(pad);
    return pressed;
}
int family_for(SDL_JoystickID id) {
    SDL_Gamepad* pad = SDL_OpenGamepad(id);
    if (!pad) return 3;
    const SDL_GamepadType type = SDL_GetGamepadType(pad);
    SDL_CloseGamepad(pad);
    if (type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5) return 2;
    if (type == SDL_GAMEPAD_TYPE_XBOX360 || type == SDL_GAMEPAD_TYPE_XBOXONE) return 1;
    return 3;
}
bool key_down(SDL_Scancode key) {
    int count = 0;
    const bool* state = SDL_GetKeyboardState(&count);
    return state && key >= 0 && key < count && state[key];
}
bool any_gamepad_button(SDL_GamepadButton button) {
    const auto ids = current_gamepads();
    for (SDL_JoystickID id : ids) {
        SDL_Gamepad* pad = SDL_OpenGamepad(id);
        if (!pad) continue;
        const bool down = SDL_GetGamepadButton(pad, button);
        SDL_CloseGamepad(pad);
        if (down) return true;
    }
    return false;
}
float axis_value(SDL_GamepadAxis axis) {
    const auto ids = current_gamepads();
    if (ids.empty()) return 0.0f;
    SDL_Gamepad* pad = SDL_OpenGamepad(ids.front());
    if (!pad) return 0.0f;
    const float value = (float)SDL_GetGamepadAxis(pad, axis) / 32767.0f;
    SDL_CloseGamepad(pad);
    return value;
}
}

void psp_local_join(int on) {
    std::lock_guard<std::mutex> lock(local_input_mutex);
    if (local_join_enabled != (on != 0)) local_player_devices.fill(0);
    local_join_enabled = on != 0;
    local_manual_enabled = false;
}
void psp_local_manual(int on) {
    std::lock_guard<std::mutex> lock(local_input_mutex);
    local_manual_enabled = on != 0;
}
int psp_local_free_pressed() {
    std::lock_guard<std::mutex> lock(local_input_mutex);
    if (!local_join_enabled) return -1;
    const auto ids = current_gamepads();
    for (size_t i = 0; i < ids.size(); ++i) {
        bool assigned = false;
        for (SDL_JoystickID id : local_player_devices) if (id == ids[i]) assigned = true;
        if (!assigned && gamepad_pressed(ids[i])) return (int)i;
    }
    return -1;
}
void psp_local_assign(int device, int player) {
    if (player < 0 || player >= 4) return;
    std::lock_guard<std::mutex> lock(local_input_mutex);
    const auto ids = current_gamepads();
    if (device < 0 || (size_t)device >= ids.size()) return;
    for (SDL_JoystickID& id : local_player_devices) if (id == ids[(size_t)device]) id = 0;
    local_player_devices[(size_t)player] = ids[(size_t)device];
}
void psp_local_release(int player) {
    if (player < 0 || player >= 4) return;
    std::lock_guard<std::mutex> lock(local_input_mutex);
    local_player_devices[(size_t)player] = 0;
}
void psp_local_remap(const int* map) {
    if (!map) return;
    std::lock_guard<std::mutex> lock(local_input_mutex);
    const auto old = local_player_devices;
    local_player_devices.fill(0);
    for (int i = 0; i < 4; ++i)
        if (old[(size_t)i] != 0 && map[i] >= 0 && map[i] < 4)
            local_player_devices[(size_t)map[i]] = old[(size_t)i];
}
int psp_local_dev(int player, int* family) {
    if (player < 0 || player >= 4) return -1;
    std::lock_guard<std::mutex> lock(local_input_mutex);
    const SDL_JoystickID id = local_player_devices[(size_t)player];
    if (id == 0) return -1;
    if (family) *family = family_for(id);
    const auto ids = current_gamepads();
    for (size_t i = 0; i < ids.size(); ++i) if (ids[i] == id) return (int)i;
    return -1;
}

// SDL3-backed controls for the viewer and pause state.
bool psp_input_pad() { return !current_gamepads().empty(); }
float psp_input_rotate() {
    float v = axis_value(SDL_GAMEPAD_AXIS_RIGHTX);
    if (std::abs(v) < 0.15f) return 0.0f;
    return v;
}
void psp_input_viewer(float* ax, float* ay, float* zoom, int* wheel, int* wasd, int* dirs) {
    if (ax) *ax = axis_value(SDL_GAMEPAD_AXIS_RIGHTX);
    if (ay) *ay = axis_value(SDL_GAMEPAD_AXIS_RIGHTY);
    if (zoom) *zoom = axis_value(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) - axis_value(SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    if (wheel) *wheel = 0;
    if (wasd) *wasd = (key_down(SDL_SCANCODE_W) ? 1 : 0) | (key_down(SDL_SCANCODE_S) ? 2 : 0) |
                      (key_down(SDL_SCANCODE_A) ? 4 : 0) | (key_down(SDL_SCANCODE_D) ? 8 : 0);
    if (dirs) *dirs = (key_down(SDL_SCANCODE_UP) ? 1 : 0) | (key_down(SDL_SCANCODE_DOWN) ? 2 : 0) |
                      (key_down(SDL_SCANCODE_LEFT) ? 4 : 0) | (key_down(SDL_SCANCODE_RIGHT) ? 8 : 0);
}
int psp_input_cam(int player) {
    if (player < 0 || player > 3) return 0;
    return 0; // Camera-specific actions are not yet exposed by the Android binding map.
}
int input_start_held() {
    return key_down(SDL_SCANCODE_ESCAPE) || key_down(SDL_SCANCODE_RETURN) ||
           any_gamepad_button(SDL_GAMEPAD_BUTTON_START);
}
int input_charge_held() {
    return key_down(SDL_SCANCODE_LSHIFT) || key_down(SDL_SCANCODE_RSHIFT) ||
           any_gamepad_button(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
}
int input_wheel_on() { return 0; }
int input_wheel_open() { return 0; }
int input_wheel_page() { return 0; }
int input_wheel_dev() { return -1; }
uint32_t input_wheel_code(int) { return 0; }
uint32_t input_pd_code(int) { return 0; }
