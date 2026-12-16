#ifndef GS_INPUT_DEVICES_H
#define GS_INPUT_DEVICES_H

#include <SDL3/SDL.h>

#define PORT_DEVICES_CAPACITY 8

void PortDevices_Init(void);
int PortDevices_Initialized(void);
void PortDevices_Refresh(int virtualOnly);
int PortDevices_Count(void);
SDL_JoystickID PortDevices_IDAt(int slot);
SDL_Gamepad *PortDevices_PadForSlot(int slot);
SDL_Gamepad *PortDevices_PadAt(int index);

#endif
