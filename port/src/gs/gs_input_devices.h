#ifndef GS_INPUT_DEVICES_H
#define GS_INPUT_DEVICES_H

#include <SDL3/SDL.h>

#define PORT_DEVICES_CAPACITY 8

void PortDevices_Lock(void);
void PortDevices_Unlock(void);
void PortDevices_Init(void);
void PortDevices_Shutdown(void);
int PortDevices_Initialized(void);
int PortDevices_RefreshPending(void);
void PortDevices_Refresh(int virtualOnly);
SDL_Gamepad *PortDevices_PadForSlot(int slot);
SDL_Gamepad *PortDevices_PadAt(int index);

#endif
