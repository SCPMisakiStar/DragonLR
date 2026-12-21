#ifndef SYS_JOB_H
#define SYS_JOB_H

#include "types.h"
#include "sys/queue.h"

/* Eight battle jobs plus the old queue entry while a running job replaces itself. */
#define JOB_MAX 9

/* A queued job: any object whose second word is its step function. */
typedef struct Job {
    /* 0x00 */ s32 unk0;
    /* 0x04 */ s32 (*step)(struct Job *job); /* called once per frame; returns 1 when the job is finished */
} Job;

extern Queue *gJobQueue;

void Job_Clear(void);
/* Returns 1 when the scheduler queue is ready, or 0 when its allocations fail. */
s32 Job_Init(void);
void Job_Destroy(void);
s32 Job_Run(void);
/* Returns 1 if stepped immediately, 0 if queued behind another job, or -1 if insertion failed. */
s32 Job_Push(Job *job);
s32 Job_GetCount(void);

#endif
