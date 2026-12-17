#include "gs_input_devices.h"

#include <pthread.h>

typedef struct PortOpenDevice {
    SDL_JoystickID id;
    SDL_Gamepad *pad;
} PortOpenDevice;

static PortOpenDevice sOpen[PORT_DEVICES_CAPACITY];
/* A configured player slot is a stable position, not SDL's current enumeration index.
   Empty slots remain empty when another controller disconnects. */
static SDL_JoystickID sIds[PORT_DEVICES_CAPACITY];
static int sInitialized;
static pthread_mutex_t sDeviceLock = PTHREAD_MUTEX_INITIALIZER;
static int sRefreshPending = 1;
static int sWatchInstalled;

void PortDevices_Lock(void) {
    pthread_mutex_lock(&sDeviceLock);
}

void PortDevices_Unlock(void) {
    pthread_mutex_unlock(&sDeviceLock);
}

static bool SDLCALL device_event_watch(void *userdata, SDL_Event *event) {
    (void)userdata;
    if (event->type == SDL_EVENT_GAMEPAD_ADDED || event->type == SDL_EVENT_GAMEPAD_REMOVED) {
        __atomic_store_n(&sRefreshPending, 1, __ATOMIC_RELEASE);
    }
    return true;
}

int PortDevices_RefreshPending(void) {
    return __atomic_load_n(&sRefreshPending, __ATOMIC_ACQUIRE) != 0;
}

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
    if (__atomic_load_n(&sInitialized, __ATOMIC_ACQUIRE)) {
        return;
    }
    if (SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        sWatchInstalled = SDL_AddEventWatch(device_event_watch, NULL);
        __atomic_store_n(&sRefreshPending, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&sInitialized, 1, __ATOMIC_RELEASE);
    }
}

int PortDevices_Initialized(void) {
    return __atomic_load_n(&sInitialized, __ATOMIC_ACQUIRE);
}

void PortDevices_Refresh(int virtualOnly) {
    SDL_JoystickID *listed;
    SDL_JoystickID ids[PORT_DEVICES_CAPACITY];
    int count = 0, n = 0, i, k;

    if (!sInitialized) {
        PortDevices_Init();
    }
    __atomic_exchange_n(&sRefreshPending, 0, __ATOMIC_ACQ_REL);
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

/* Stop observing and close owned physical gamepads after the renderer has stopped.
   The SDL gamepad subsystem is shared with Android's virtual touch controller, so
   this module deliberately does not call SDL_QuitSubSystem(). */
void PortDevices_Shutdown(void) {
    int i;

    PortDevices_Lock();
    if (sWatchInstalled) {
        SDL_RemoveEventWatch(device_event_watch, NULL);
        sWatchInstalled = 0;
    }
    for (i = 0; i < PORT_DEVICES_CAPACITY; i++) {
        if (sOpen[i].pad != NULL) {
            SDL_CloseGamepad(sOpen[i].pad);
            sOpen[i].pad = NULL;
        }
        sOpen[i].id = 0;
        sIds[i] = 0;
    }
    __atomic_store_n(&sInitialized, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&sRefreshPending, 1, __ATOMIC_RELEASE);
    PortDevices_Unlock();
}
