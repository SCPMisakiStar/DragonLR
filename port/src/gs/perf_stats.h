/* Performance statistics: how long the game's tick, the render thread's frame and the picture interval really are on
   this phone. Off by default; the setting "perf_log" (launcher: Opciones > Rendimiento) turns it on at once. Every two seconds each
   channel writes one line to the log:
       perf: <channel> n=<samples> avg=<ms> max=<ms> bins(<8,<17,<25,<34,<50,>=50 ms)=a/b/c/d/e/f
   Each channel is written by one thread only (no locks), so it costs a clock read and a few adds per sample.
   Integer arithmetic only (plat_stub.c, which calls it, is built with the game's software float). */
#ifndef PERF_STATS_H
#define PERF_STATS_H
#include <stdint.h>

enum {
    PERF_TICK,      /* game thread: time between two vertical-blank waits finishing (a fight tick is two blanks) */
    PERF_WORK,      /* game thread: of that, the time not spent waiting, i.e. the game's own work */
    PERF_FRAME_END, /* render thread: GsGpu_FrameEnd, replaying and presenting one picture */
    PERF_PICTURE,   /* render thread: time between two FrameEnd calls */
    PERF_CHANNELS
};

void Port_PerfSample(int channel, uint64_t ns);

#endif
