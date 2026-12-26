#include "loader_input.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <stdio.h>

namespace {

std::atomic<bool> sGameRunning(false);
std::mutex sPadLock;
SDL_Joystick *sPad = NULL;

SDL_Joystick *touch_pad(void) {
    if (!sGameRunning.load(std::memory_order_acquire)) {
        return NULL;
    }
    if (sPad == NULL && SDL_WasInit(SDL_INIT_GAMEPAD)) {
        SDL_VirtualJoystickDesc desc;
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
        desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.name = "Touch controls";
        SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
        sPad = id != 0 ? SDL_OpenJoystick(id) : NULL;
        if (sPad != NULL) {
            SDL_SetJoystickVirtualAxis(sPad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
            SDL_SetJoystickVirtualAxis(sPad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN);
        } else {
            fprintf(stderr, "bt3: no touch controller: %s\n", SDL_GetError());
        }
    }
    return sPad;
}

} // namespace

void Android_InputSetGameRunning(bool running) {
    /* Drain any in-flight JNI input call before the native game begins teardown. */
    std::lock_guard<std::mutex> lock(sPadLock);
    sGameRunning.store(running, std::memory_order_release);
}

bool Android_InputIsGameRunning(void) {
    return sGameRunning.load(std::memory_order_acquire);
}

void Android_InputButton(jint button, jboolean down) {
    if (button < 0 || button >= SDL_GAMEPAD_BUTTON_COUNT) {
        return;
    }
    std::lock_guard<std::mutex> lock(sPadLock);
    if (SDL_Joystick *pad = touch_pad()) {
        SDL_SetJoystickVirtualButton(pad, button, down == JNI_TRUE);
    }
}

void Android_InputAxis(jint axis, jint value) {
    if (axis < 0 || axis >= SDL_GAMEPAD_AXIS_COUNT) {
        return;
    }
    const Sint16 axisValue = (Sint16)std::clamp(value, (jint)SDL_JOYSTICK_AXIS_MIN,
            (jint)SDL_JOYSTICK_AXIS_MAX);
    std::lock_guard<std::mutex> lock(sPadLock);
    if (SDL_Joystick *pad = touch_pad()) {
        SDL_SetJoystickVirtualAxis(pad, axis, axisValue);
    }
}
