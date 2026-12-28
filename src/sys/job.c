#include "common.h"
#include "sys/job.h"
#include "sys/heap.h"

/* libc */
extern void *memset(void *dst, s32 value, u32 size);

/* Drops every queued job. */
void Job_Clear(void) {
    if (gJobQueue != NULL) {
        Queue_Clear(gJobQueue);
    }
}

/* Allocates the job queue (room for JOB_MAX jobs) and empties it. */
s32 Job_Init(void) {
    Queue *queue;
    Queue *oldQueue;

    oldQueue = gJobQueue;
    queue = Heap_Alloc(sizeof(Queue), 0x20, 0, HEAP_ANY);
    if (queue == NULL) {
        return 0;
    }
    memset(queue, 0, sizeof(Queue));
    Queue_Init(queue, JOB_MAX);
    if (queue->nodes == NULL) {
        Heap_Free(queue);
        return 0;
    }
    gJobQueue = queue;
    if (oldQueue != NULL) {
        Queue_Destroy(oldQueue);
        Heap_Free(oldQueue);
    }
    return 1;
}

/* Frees the job queue. */
void Job_Destroy(void) {
    if (gJobQueue != NULL) {
        Queue_Destroy(gJobQueue);
        Heap_Free(gJobQueue);
        gJobQueue = NULL;
    }
}

/* Steps the oldest job and removes it when it reports 1; returns 0 when the queue was empty, 1 otherwise. */
s32 Job_Run(void) {
    Job *job;

    if (gJobQueue == NULL) {
        return 0;
    }
    job = Queue_Peek(gJobQueue);
    if (job == NULL) {
        return 0;
    }
    if (job->step(job) == 1) {
        Queue_Pop(gJobQueue);
    }
    return 1;
}

/* Queues a job; if nothing was ahead of it, steps it once right away and returns 1. */
s32 Job_Push(Job *job) {
    if (gJobQueue == NULL || job == NULL || Queue_Push(gJobQueue, job) == NULL) {
        return -1;
    }
    if (Queue_Count(gJobQueue) != 1) {
        return 0;
    }
    job->step(job);
    return 1;
}

/* Number of queued jobs. No callers. */
s32 Job_GetCount(void) {
    return Queue_Count(gJobQueue);
}
