#pragma once

// The FME projection hooks publish their depth convention once per process.
// Presentation can run before the guest creates a camera.
static inline int fnv_scene_depth_reversed(void) {
#ifdef WITH_FME
    extern int fme_render_depth_reversed(void);
    return fme_render_depth_reversed();
#else
    return 0;
#endif
}
