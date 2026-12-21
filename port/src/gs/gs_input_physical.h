#ifndef GS_INPUT_PHYSICAL_H
#define GS_INPUT_PHYSICAL_H

#include <SDL3/SDL.h>

typedef struct PortPhysicalState {
    int connected;
    int canVibrate;
    int buttons[SDL_GAMEPAD_BUTTON_COUNT];
    int axes[SDL_GAMEPAD_AXIS_COUNT];
} PortPhysicalState;

/* Captures one coherent, read-only snapshot of a physical SDL gamepad.
   A NULL device produces a disconnected, zeroed state. */
void PortPhysical_ReadGamepad(SDL_Gamepad *gamepad, PortPhysicalState *out);

#endif
