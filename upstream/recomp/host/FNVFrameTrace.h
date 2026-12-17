#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>

// Diagnostic only. Read once per thread so the disabled path needs no lock, timestamp or callback.
static inline int fnv_frame_trace(void) {
    static _Thread_local int enabled = -1;
    if (enabled < 0) {
        const char *v = getenv("FNV_FRAME_TRACE");
        enabled = v && *v == '1';
    }
    return enabled;
}

static inline uint64_t trace_clock_ns(int thread_cpu) {
#ifdef __APPLE__
    return clock_gettime_nsec_np(thread_cpu ? CLOCK_THREAD_CPUTIME_ID : CLOCK_UPTIME_RAW);
#else
    struct timespec ts;
    if (clock_gettime(thread_cpu ? CLOCK_THREAD_CPUTIME_ID : CLOCK_MONOTONIC, &ts)) return 0;
    return (uint64_t)ts.tv_sec * 1000000000ull + ts.tv_nsec;
#endif
}
