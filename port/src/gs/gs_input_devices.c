#include "gs_input_devices.h"

typedef struct PortOpenDevice {
    SDL_JoystickID id;
    SDL_Gamepad *pad;
} PortOpenDevice;

static PortOpenDevice sOpen[PORT_DEVICES_CAPACITY];
static SDL_JoystickID sIds[PORT_DEVICES_CAPACITY];
static int sIdCount;
static int sInitialized;

void PortDevices_Init(void) {
    if (sInitialized) {
        return;
    }
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    sInitialized = 1;
}

int PortDevices_Initialized(void) {
    return sInitialized;
}

void PortDevices_Refresh(int virtualOnly) {
    SDL_JoystickID *ids;
    int n = 0, i, k;

    if (!sInitialized) {
        PortDevices_Init();
    }
    ids = SDL_GetGamepads(&n);
    sIdCount = 0;
    for (i = 0; ids != NULL && i < n && sIdCount < PORT_DEVICES_CAPACITY; i++) {
        if (virtualOnly && !SDL_IsJoystickVirtual(ids[i])) {
            continue;
        }
        sIds[sIdCount++] = ids[i];
    }
    SDL_free(ids);

    for (k = 0; k < PORT_DEVICES_CAPACITY; k++) {
        for (i = 0; i < sIdCount && sIds[i] != sOpen[k].id; i++) {
        }
        if (sOpen[k].pad != NULL && i == sIdCount) {
            SDL_CloseGamepad(sOpen[k].pad);
            sOpen[k].pad = NULL;
        }
    }
    for (i = 0; i < sIdCount; i++) {
        for (k = 0; k < PORT_DEVICES_CAPACITY && !(sOpen[k].pad != NULL && sOpen[k].id == sIds[i]); k++) {
        }
        if (k == PORT_DEVICES_CAPACITY) {
            for (k = 0; k < PORT_DEVICES_CAPACITY && sOpen[k].pad != NULL; k++) {
            }
            if (k < PORT_DEVICES_CAPACITY) {
                sOpen[k].id = sIds[i];
                sOpen[k].pad = SDL_OpenGamepad(sIds[i]);
            }
        }
    }
}

int PortDevices_Count(void) {
    return sIdCount;
}

SDL_JoystickID PortDevices_IDAt(int slot) {
    return slot >= 0 && slot < sIdCount ? sIds[slot] : 0;
}

SDL_Gamepad *PortDevices_PadForSlot(int slot) {
    int k;
    if (slot < 0 || slot >= sIdCount) {
        return NULL;
    }
    for (k = 0; k < PORT_DEVICES_CAPACITY; k++) {
        if (sOpen[k].pad != NULL && sOpen[k].id == sIds[slot]) {
            return sOpen[k].pad;
        }
    }
    return NULL;
}

SDL_Gamepad *PortDevices_PadAt(int index) {
    return index >= 0 && index < PORT_DEVICES_CAPACITY ? sOpen[index].pad : NULL;
}

SDL_JoystickID PortDevices_PadIdAt(int index) {
    return index >= 0 && index < PORT_DEVICES_CAPACITY ? sOpen[index].id : 0;
}
