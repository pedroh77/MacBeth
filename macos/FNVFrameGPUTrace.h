#pragma once
#include "../upstream/recomp/host/FNVFrameTrace.h"

#ifdef __OBJC__
// The scene buffer includes game draws, and a present buffer can include other effects.
// Keep their durations separate. Metal timestamps may be unavailable on failed submissions.
static inline void fnv_trace_gpu(id<MTLCommandBuffer> cb, const char *stage, uint64_t seq, int slot) {
    if (!fnv_frame_trace()) return;
    [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
        double start = done.GPUStartTime, end = done.GPUEndTime;
        fprintf(stderr, "[mb-frame] %s seq=%llu slot=%d gpu_ms=%.5f end=%.9f\n", stage,
                (unsigned long long)seq, slot, start > 0 && end > start ? (end-start)*1000 : -1, end);
    }];
}
#endif
