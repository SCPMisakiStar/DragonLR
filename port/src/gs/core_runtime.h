/* Core runtime: the lifecycle of the game as the Core sees it, kept apart from Android and SDL.
   First slice of docs/port/android_core_runtime_contracts.md: OBSERVATIONAL. It records what the platform reports (the app
   going to the background and back, the window/surface appearing and disappearing, memory pressure, thermal status, the
   request to stop) in one place with a small, checked state model, and logs every transition. It changes nothing in how the
   game runs: the existing paths (plat_stub.c's pause wait, the cache trim, the thermal cap) keep doing what they did.

   Pause and surface are independent: a resumed Activity does not always have a surface, and a surface can exist while the
   app is paused for a moment. `surface generation` grows every time a surface becomes available, so a consumer can tell
   "the same surface" from "a new one" without holding any platform handle here.

   Thread rules: every entry point may be called from any thread (the Android UI thread, the game thread, the render thread,
   the cache-trim worker). One mutex guards a few integers; nothing here allocates; logging happens after the unlock; none of
   it is on a per-frame path (calls come with Activity lifecycle events). Snapshot reads are consistent. */
#ifndef CORE_RUNTIME_H
#define CORE_RUNTIME_H
#include <stdint.h>

typedef enum {
    CORE_UNINITIALIZED = 0,
    CORE_INITIALIZING,
    CORE_READY,    /* running in the foreground */
    CORE_PAUSED,   /* the app is in the background (Android's onPause .. onResume) */
    CORE_STOPPING, /* a stop was asked for: no new work should start */
    CORE_STOPPED
} CoreState;

typedef struct {
    CoreState state;
    int surfaceAvailable;     /* the window/surface as SDL last reported it */
    uint32_t surfaceGeneration; /* +1 each time a surface becomes available (0: none yet) */
    uint32_t pauseCount, resumeCount, surfaceLostCount, memoryPressureCount;
    uint32_t duplicateEvents; /* events that did not change anything (a pause while paused, ...): worth a look if it grows */
    uint32_t lateEvents;      /* events that arrived after the stop was asked for */
    int thermalStatus;        /* PowerManager.THERMAL_STATUS_*: 0 none .. 3 severe .. 6 shutdown */
} CoreSnapshot;

const char *CoreRuntime_StateName(CoreState state);
void CoreRuntime_Init(void);                 /* idempotent; every other entry point calls it first */
void CoreRuntime_AppPause(int paused);       /* 1: the app went to the background; 0: it is back */
void CoreRuntime_Surface(int available, const char *why); /* the window/surface appeared (1) or went away (0) */
void CoreRuntime_MemoryPressure(int level);  /* a request to release memory (level: 1 trim, 2 low-memory event) */
void CoreRuntime_Thermal(int status);
void CoreRuntime_Stop(const char *why);      /* idempotent; the owners still stop their own threads */
void CoreRuntime_Snapshot(CoreSnapshot *out);

#endif
