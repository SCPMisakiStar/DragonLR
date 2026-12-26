#include <string.h>
#include "gs_input_physical.h"

void PortPhysical_ReadGamepad(SDL_Gamepad *gamepad, PortPhysicalState *out) {
    int i;

    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (gamepad == NULL) {
        return;
    }

    out->connected = 1;
    out->canVibrate = SDL_GetBooleanProperty(SDL_GetGamepadProperties(gamepad),
                                              SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
    for (i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; i++) {
        out->buttons[i] = SDL_GetGamepadButton(gamepad, (SDL_GamepadButton)i) != 0;
    }
    for (i = 0; i < SDL_GAMEPAD_AXIS_COUNT; i++) {
        out->axes[i] = SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)i);
    }
}
