#pragma once
#include <stdint.h>

void fnv_post_process_prepare(void);
int fnv_pp_claim_cpu_cap(void);
void fnv_pp_wait(void);
void fnv_pp_set_native_pacing(int enabled);
void fnv_pp_set_pacing_state(int native_enabled, int target_fps, int track_gpu);
uint32_t fnv_pp_take_gpu_us(void);

// Optional C present hook registered with mtld3d_set_present_hook.
// Phase 0 (pre-commit):
//   0 -> declined (no post-processing active; fall back to mtld3d native present)
//   1 -> encoded into cmd_buf + presented drawable (unpaced)
//   2 -> encoded into cmd_buf + presented drawable (paced)
//   3 -> encoded LSFG interpolated frame into cmd_buf + presented drawable;
//        mtld3d will invoke phase 1 after committing cmd_buf to present the real frame.
// Phase 1 (post-commit, outside PresentState lock):
//   acquires second drawable from layer, encodes real frame into a fresh command buffer,
//   and commits it.
int fnv_mtld3d_present_hook(
    uint32_t phase,
    void *device,
    void *queue,
    void *cmd_buf,
    void *layer,
    void *drawable,
    void *source_tex,
    uint64_t seq,
    void *userdata);
