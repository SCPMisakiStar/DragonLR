#include "core_runtime.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

static pthread_mutex_t sLock = PTHREAD_MUTEX_INITIALIZER;
static CoreSnapshot sSnap;

const char *CoreRuntime_StateName(CoreState state) {
    switch (state) {
    case CORE_UNINITIALIZED: return "UNINITIALIZED";
    case CORE_INITIALIZING:  return "INITIALIZING";
    case CORE_READY:         return "READY";
    case CORE_PAUSED:        return "PAUSED";
    case CORE_STOPPING:      return "STOPPING";
    case CORE_STOPPED:       return "STOPPED";
    }
    return "?";
}

/* Must hold sLock. Returns whether the change is allowed by the model; the caller logs after the unlock. */
static int move_locked(CoreState to) {
    CoreState from = sSnap.state;
    int ok = 0;

    switch (from) {
    case CORE_UNINITIALIZED: ok = to == CORE_INITIALIZING; break;
    case CORE_INITIALIZING:  ok = to == CORE_READY || to == CORE_STOPPING; break;
    case CORE_READY:         ok = to == CORE_PAUSED || to == CORE_STOPPING; break;
    case CORE_PAUSED:        ok = to == CORE_READY || to == CORE_STOPPING; break;
    case CORE_STOPPING:      ok = to == CORE_STOPPED; break;
    case CORE_STOPPED:       ok = 0; break;
    }
    if (ok) {
        sSnap.state = to;
    }
    return ok;
}

void CoreRuntime_Init(void) {
    int first = 0;

    pthread_mutex_lock(&sLock);
    if (sSnap.state == CORE_UNINITIALIZED) {
        move_locked(CORE_INITIALIZING);
        move_locked(CORE_READY);
        first = 1;
    }
    pthread_mutex_unlock(&sLock);
    if (first) {
        fprintf(stderr, "bt3: core: lifecycle UNINITIALIZED -> READY\n");
    }
}

void CoreRuntime_AppPause(int paused) {
    CoreSnapshot s;
    int changed = 0, late = 0;

    CoreRuntime_Init();
    pthread_mutex_lock(&sLock);
    if (sSnap.state == CORE_STOPPING || sSnap.state == CORE_STOPPED) {
        sSnap.lateEvents++;
        late = 1;
    } else if (paused && sSnap.state == CORE_READY) {
        changed = move_locked(CORE_PAUSED);
        sSnap.pauseCount++;
    } else if (!paused && sSnap.state == CORE_PAUSED) {
        changed = move_locked(CORE_READY);
        sSnap.resumeCount++;
    } else {
        sSnap.duplicateEvents++; /* a pause while paused, or a resume while running */
    }
    s = sSnap;
    pthread_mutex_unlock(&sLock);
    if (changed) {
        fprintf(stderr, "bt3: core: lifecycle %s -> %s (pause %u, resume %u, surface %s gen %u)\n",
                paused ? "READY" : "PAUSED", CoreRuntime_StateName(s.state), s.pauseCount, s.resumeCount,
                s.surfaceAvailable ? "yes" : "no", s.surfaceGeneration);
    } else if (late) {
        fprintf(stderr, "bt3: core: app %s after the stop was asked for (ignored, late events %u)\n", paused ? "pause" : "resume", s.lateEvents);
    } else {
        fprintf(stderr, "bt3: core: app %s while already %s (duplicate events %u)\n", paused ? "pause" : "resume",
                CoreRuntime_StateName(s.state), s.duplicateEvents);
    }
}

void CoreRuntime_Surface(int available, const char *why) {
    CoreSnapshot s;
    int changed = 0;

    CoreRuntime_Init();
    pthread_mutex_lock(&sLock);
    if (sSnap.state == CORE_STOPPING || sSnap.state == CORE_STOPPED) {
        sSnap.lateEvents++;
    } else if ((available != 0) != (sSnap.surfaceAvailable != 0)) {
        sSnap.surfaceAvailable = available != 0;
        if (available) {
            sSnap.surfaceGeneration++;
        } else {
            sSnap.surfaceLostCount++;
        }
        changed = 1;
    } else {
        sSnap.duplicateEvents++;
    }
    s = sSnap;
    pthread_mutex_unlock(&sLock);
    if (changed) {
        fprintf(stderr, "bt3: core: surface %s (%s): generation %u, lost %u times, lifecycle %s\n",
                available ? "available" : "gone", why != NULL ? why : "?", s.surfaceGeneration, s.surfaceLostCount,
                CoreRuntime_StateName(s.state));
    }
}

void CoreRuntime_MemoryPressure(int level) {
    uint32_t n;

    CoreRuntime_Init();
    pthread_mutex_lock(&sLock);
    n = ++sSnap.memoryPressureCount;
    pthread_mutex_unlock(&sLock);
    fprintf(stderr, "bt3: core: memory pressure level %d (#%u)\n", level, n);
}

void CoreRuntime_Thermal(int status) {
    CoreRuntime_Init();
    pthread_mutex_lock(&sLock);
    sSnap.thermalStatus = status;
    pthread_mutex_unlock(&sLock);
}

void CoreRuntime_Stop(const char *why) {
    int first = 0;
    CoreState from;

    CoreRuntime_Init();
    pthread_mutex_lock(&sLock);
    from = sSnap.state;
    if (from != CORE_STOPPING && from != CORE_STOPPED) {
        move_locked(CORE_STOPPING);
        first = 1;
    }
    pthread_mutex_unlock(&sLock);
    if (first) {
        fprintf(stderr, "bt3: core: lifecycle %s -> STOPPING (%s)\n", CoreRuntime_StateName(from), why != NULL ? why : "?");
    }
}

void CoreRuntime_Snapshot(CoreSnapshot *out) {
    pthread_mutex_lock(&sLock);
    *out = sSnap;
    pthread_mutex_unlock(&sLock);
}
