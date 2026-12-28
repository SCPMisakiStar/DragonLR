#include "perf_stats.h"
#include <stdio.h>
#include <time.h>
#include "ui.h"

typedef struct {
    uint64_t windowStart, sum, max;
    uint32_t n, bin[6];
    uint32_t sinceCheck;
    int on;
} PerfChannel;

static PerfChannel sCh[PERF_CHANNELS];
static const char *const kName[PERF_CHANNELS] = {"tick", "work", "frame_end", "picture"};

static uint64_t perf_now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void Port_PerfSample(int channel, uint64_t ns) {
    PerfChannel *c;
    uint64_t now, ms10;
    int b;

    if (channel < 0 || channel >= PERF_CHANNELS) {
        return;
    }
    c = &sCh[channel];
    if (!c->on) {
        if ((c->sinceCheck++ & 127u) != 0) {
            return; /* off: look at the setting now and then only */
        }
        c->on = Port_Setting("perf_log", 0) != 0;
        if (!c->on) {
            return;
        }
        c->windowStart = 0;
    }
    now = perf_now();
    if (c->windowStart == 0) {
        c->windowStart = now;
        c->sum = c->max = 0;
        c->n = 0;
        for (b = 0; b < 6; b++) {
            c->bin[b] = 0;
        }
    }
    ms10 = ns / 100000ull; /* tenths of a millisecond */
    c->bin[ms10 < 80 ? 0 : ms10 < 170 ? 1 : ms10 < 250 ? 2 : ms10 < 340 ? 3 : ms10 < 500 ? 4 : 5]++;
    c->sum += ns;
    c->n++;
    if (ns > c->max) {
        c->max = ns;
    }
    if (now - c->windowStart >= 2000000000ull) {
        uint64_t avg = c->n != 0 ? c->sum / c->n / 10000ull : 0, mx = c->max / 10000ull; /* hundredths of a ms */
        fprintf(stderr, "perf: %s n=%u avg=%u.%02u max=%u.%02u bins(<8,<17,<25,<34,<50,>=50 ms)=%u/%u/%u/%u/%u/%u\n", kName[channel], c->n,
                (unsigned)(avg / 100), (unsigned)(avg % 100), (unsigned)(mx / 100), (unsigned)(mx % 100), c->bin[0], c->bin[1],
                c->bin[2], c->bin[3], c->bin[4], c->bin[5]);
        c->windowStart = 0;
        c->on = Port_Setting("perf_log", 0) != 0; /* (a window ends: the switch is looked at again) */
    }
}
