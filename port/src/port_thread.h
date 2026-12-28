/* Names the calling thread (shown by Perfetto, simpleperf and `ps -T`; Linux keeps 15 characters) and logs its TID, so a
   trace track maps back to the place that created it. Header-only: every engine-owned thread calls it first thing. */
#ifndef PORT_THREAD_H
#define PORT_THREAD_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/syscall.h>

static inline void Port_ThreadName(const char *name) {
    pthread_setname_np(pthread_self(), name);
    fprintf(stderr, "bt3: thread %s tid=%ld\n", name, (long)syscall(SYS_gettid));
}

#endif
