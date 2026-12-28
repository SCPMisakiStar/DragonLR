/* Host test of the Core runtime lifecycle model (no Android, no SDL). */
#include "core_runtime.h"
#include <assert.h>
#include <pthread.h>
#include <stdio.h>

static void *hammer(void *arg) {
    int i;
    (void)arg;
    for (i = 0; i < 2000; i++) {
        CoreRuntime_AppPause(i & 1);
        CoreRuntime_Surface((i >> 1) & 1, "test");
        CoreRuntime_MemoryPressure(1);
        CoreRuntime_Thermal(i % 7);
    }
    return NULL;
}

int main(void) {
    CoreSnapshot s;
    pthread_t t[4];
    int i;

    CoreRuntime_Snapshot(&s);
    assert(s.state == CORE_UNINITIALIZED);

    CoreRuntime_Init();
    CoreRuntime_Init(); /* idempotent */
    CoreRuntime_Snapshot(&s);
    assert(s.state == CORE_READY);

    CoreRuntime_AppPause(1);
    CoreRuntime_Snapshot(&s);
    assert(s.state == CORE_PAUSED && s.pauseCount == 1);
    CoreRuntime_AppPause(1); /* duplicate */
    CoreRuntime_Snapshot(&s);
    assert(s.state == CORE_PAUSED && s.pauseCount == 1 && s.duplicateEvents == 1);

    /* pause and surface are independent: a surface can come while paused, and be lost while running */
    CoreRuntime_Surface(1, "test");
    CoreRuntime_Snapshot(&s);
    assert(s.state == CORE_PAUSED && s.surfaceAvailable && s.surfaceGeneration == 1);
    CoreRuntime_AppPause(0);
    CoreRuntime_Surface(0, "test");
    CoreRuntime_Surface(1, "test");
    CoreRuntime_Snapshot(&s);
    assert(s.state == CORE_READY && s.surfaceAvailable && s.surfaceGeneration == 2 && s.surfaceLostCount == 1);
    CoreRuntime_Surface(1, "test"); /* the same surface again: the generation does not move */
    CoreRuntime_Snapshot(&s);
    assert(s.surfaceGeneration == 2);

    for (i = 0; i < 4; i++) { pthread_create(&t[i], NULL, hammer, NULL); }
    for (i = 0; i < 4; i++) { pthread_join(t[i], NULL); }
    CoreRuntime_Snapshot(&s);
    assert(s.state == CORE_READY || s.state == CORE_PAUSED);
    assert(s.pauseCount >= s.resumeCount && s.pauseCount - s.resumeCount <= 1 + 0u);

    CoreRuntime_Stop("test");
    CoreRuntime_Stop("again"); /* idempotent */
    CoreRuntime_AppPause(0);   /* late: ignored */
    CoreRuntime_Surface(1, "late");
    CoreRuntime_Snapshot(&s);
    assert(s.state == CORE_STOPPING && s.lateEvents >= 2);
    puts("core runtime: ok");
    return 0;
}
