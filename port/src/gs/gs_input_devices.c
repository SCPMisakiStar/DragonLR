#include "gs_input_devices.h"

typedef struct PortOpenDevice {
    SDL_JoystickID id;
    SDL_Gamepad *pad;
} PortOpenDevice;

static PortOpenDevice sOpen[PORT_DEVICES_CAPACITY];
/* A configured player slot is a stable position, not SDL's current enumeration index.
   Empty slots remain empty when another controller disconnects. */
static SDL_JoystickID sIds[PORT_DEVICES_CAPACITY];
static int sInitialized;

static int id_in_list(SDL_JoystickID id, const SDL_JoystickID *ids, int count) {
    int i;
    for (i = 0; i < count; i++) {
        if (ids[i] == id) {
            return 1;
        }
    }
    return 0;
}

static int id_in_slots(SDL_JoystickID id) {
    int i;
    for (i = 0; i < PORT_DEVICES_CAPACITY; i++) {
        if (sIds[i] == id) {
            return 1;
        }
    }
    return 0;
}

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
    SDL_JoystickID *listed;
    SDL_JoystickID ids[PORT_DEVICES_CAPACITY];
    int count = 0, n = 0, i, k;

    if (!sInitialized) {
        PortDevices_Init();
    }
    listed = SDL_GetGamepads(&n);
    for (i = 0; listed != NULL && i < n && count < PORT_DEVICES_CAPACITY; i++) {
        if (virtualOnly && !SDL_IsJoystickVirtual(listed[i])) {
            continue;
        }
        ids[count++] = listed[i];
    }
    SDL_free(listed);

    /* Retire disconnected devices without shifting the remaining players' slots. */
    for (k = 0; k < PORT_DEVICES_CAPACITY; k++) {
        if (sIds[k] != 0 && !id_in_list(sIds[k], ids, count)) {
            SDL_JoystickID removed = sIds[k];
            sIds[k] = 0;
            for (i = 0; i < PORT_DEVICES_CAPACITY; i++) {
                if (sOpen[i].pad != NULL && sOpen[i].id == removed) {
                    SDL_CloseGamepad(sOpen[i].pad);
                    sOpen[i].pad = NULL;
                    sOpen[i].id = 0;
                }
            }
        }
    }

    /* New devices occupy free slots; already connected devices keep their assignments. */
    for (i = 0; i < count; i++) {
        if (!id_in_slots(ids[i])) {
            for (k = 0; k < PORT_DEVICES_CAPACITY && sIds[k] != 0; k++) {
            }
            if (k < PORT_DEVICES_CAPACITY) {
                sIds[k] = ids[i];
            }
        }
    }

    /* Open by stable slot. Failed opens are retried on the next refresh. */
    for (k = 0; k < PORT_DEVICES_CAPACITY; k++) {
        if (sIds[k] == 0) {
            continue;
        }
        for (i = 0; i < PORT_DEVICES_CAPACITY; i++) {
            if (sOpen[i].pad != NULL && sOpen[i].id == sIds[k]) {
                break;
            }
        }
        if (i == PORT_DEVICES_CAPACITY) {
            for (i = 0; i < PORT_DEVICES_CAPACITY && sOpen[i].pad != NULL; i++) {
            }
            if (i < PORT_DEVICES_CAPACITY) {
                sOpen[i].id = sIds[k];
                sOpen[i].pad = SDL_OpenGamepad(sIds[k]);
                if (sOpen[i].pad == NULL) {
                    sOpen[i].id = 0;
                }
            }
        }
    }
}

SDL_Gamepad *PortDevices_PadForSlot(int slot) {
    int k;
    if (slot < 0 || slot >= PORT_DEVICES_CAPACITY || sIds[slot] == 0) {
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
