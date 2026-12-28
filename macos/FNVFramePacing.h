#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

// Unified frame-pacing coordinator shared by the mtld3d bridge, the Metal
// post-process present hook, and the window screen-change callback.
// Header-only C99 (also valid under Objective-C ARC).

typedef enum {
    FNV_PACING_DEFAULT = 0,
    FNV_PACING_CPU = 1,
    FNV_PACING_NATIVE = 2,
    FNV_PACING_ADAPTIVE = 3
} FNVPacingMode;

static inline FNVPacingMode fnv_pacing_parse_mode(const char *env) {
    if (!env) return FNV_PACING_DEFAULT;
    if (!strcmp(env, "cpu")) return FNV_PACING_CPU;
    if (!strcmp(env, "native")) return FNV_PACING_NATIVE;
    if (!strcmp(env, "adaptive")) return FNV_PACING_ADAPTIVE;
    return FNV_PACING_DEFAULT;
}

typedef enum {
    FNV_PACER_NONE = 0,
    FNV_PACER_CPU = 1,
    FNV_PACER_NATIVE = 2,
    FNV_PACER_BACKEND = 3,
    FNV_PACER_FG = 4
} FNVPacerOwner;

typedef struct {
    FNVPacingMode mode;
    int user_max_fps;
    int refresh_hz;
    int vsync_on;
    int fg_mode;
    int backend_cap_override;
    int backend_supports_api;
    int adaptive_target_fps;
} FNVPacingInput;

typedef struct {
    FNVPacerOwner owner;
    int target_fps;
    int native_max_fps;
    int use_cpu_wait;
    int use_fg_wait;
    int pp_cpu_paced;
    int fg_mult;
    int fg_real_target_fps;
    int default_max_latency;
    double min_duration;
    double present_duration;
} FNVPacingPlan;

static inline FNVPacingPlan fnv_pacing_resolve(const FNVPacingInput *in) {
    FNVPacingPlan p = {0};
    int ref_hz = in->refresh_hz > 0 ? in->refresh_hz : 60;
    int cap = in->user_max_fps > 0 ? in->user_max_fps : 0;

    // Precedence below yields strictly one pacing owner per frame.
    if (in->fg_mode > 0) {
        p.owner = FNV_PACER_FG;
        p.fg_mult = in->fg_mode == 4 ? 4 : 2;
        p.native_max_fps = 0;
        p.use_cpu_wait = 0;
        p.use_fg_wait = in->fg_mode >= 3 ? 1 : 0;
        p.pp_cpu_paced = 0;
        double vsync_dur = in->vsync_on ? 1.0 / (double)ref_hz : 0.0;
        double cap_dur = cap > 0 ? 1.0 / (double)cap : 0.0;
        p.min_duration = cap_dur > vsync_dur ? cap_dur : vsync_dur;
        p.target_fps = cap > 0 ? cap : (in->vsync_on ? ref_hz : 0);
        p.fg_real_target_fps = p.target_fps > 0
            ? (p.target_fps / p.fg_mult > 0 ? p.target_fps / p.fg_mult : 1)
            : 0;
        p.present_duration = p.min_duration;
        if (ref_hz > 0 && p.min_duration > 0.002) {
            int rate = (cap > 0 && (!in->vsync_on || cap < ref_hz)) ? cap : ref_hz;
            if (rate > 0 && (ref_hz % rate == 0 || (2 * ref_hz) % rate == 0))
                p.present_duration -= fmin(0.0007, p.min_duration * 0.07);
        }
        return p;
    }

    if (in->vsync_on) {
        p.owner = FNV_PACER_BACKEND;
        p.target_fps = (cap > 0 && cap < ref_hz) ? cap : ref_hz;
        double vsync_dur = 1.0 / (double)ref_hz;
        double cap_dur = cap > 0 ? 1.0 / (double)cap : 0.0;
        p.min_duration = cap_dur > vsync_dur ? cap_dur : vsync_dur;
        p.present_duration = p.min_duration -
            ((p.min_duration > 0.002 && p.target_fps > 0 && ref_hz % p.target_fps == 0)
                 ? 0.0005 : 0.0);
        return p;
    }

    if (cap <= 0) return p; // FNV_PACER_NONE, all zero

    if (in->backend_cap_override) {
        p.owner = FNV_PACER_BACKEND;
        p.target_fps = cap;
        p.min_duration = 1.0 / (double)cap;
        p.present_duration = p.min_duration -
            ((p.min_duration > 0.002 && ref_hz % cap == 0) ? 0.0005 : 0.0);
        return p;
    }

    if ((in->mode == FNV_PACING_NATIVE || in->mode == FNV_PACING_ADAPTIVE) &&
        in->backend_supports_api) {
        int eff_fps = (in->mode == FNV_PACING_ADAPTIVE &&
                       in->adaptive_target_fps > 0 &&
                       in->adaptive_target_fps <= cap)
            ? in->adaptive_target_fps : cap;
        p.owner = FNV_PACER_NATIVE;
        p.target_fps = eff_fps;
        p.native_max_fps = eff_fps;
        p.default_max_latency = 2;
        p.min_duration = 1.0 / (double)eff_fps;
        p.present_duration = p.min_duration -
            ((p.min_duration > 0.002 && ref_hz % eff_fps == 0) ? 0.0005 : 0.0);
        return p;
    }

    p.owner = FNV_PACER_CPU;
    p.target_fps = cap;
    p.use_cpu_wait = 1;
    p.pp_cpu_paced = 1;
    p.min_duration = 1.0 / (double)cap;
    p.present_duration = p.min_duration -
        ((p.min_duration > 0.002 && ref_hz % cap == 0) ? 0.0005 : 0.0);
    return p;
}

// Adaptive refresh-aware controller: walks a per-refresh ladder of FPS tiers
// downward on sustained overload and slowly back up when there is headroom.
typedef struct {
    int tiers[8];
    int tier_count;
    int tier_idx;
    int user_cap;
    int refresh_hz;
    int warmup_frames;
    double ema_ms;
    double over_sec;
    double under_sec;
    double cooldown_sec;
} FNVAdaptivePacing;

static inline void fnv_adaptive_tier_add(int out[8], int *count, int value, int ceil_fps) {
    if (value <= 0 || value > ceil_fps || *count >= 8) return;
    if (*count > 0 && value >= out[*count - 1]) return;
    out[*count] = value;
    (*count)++;
}

static inline int fnv_adaptive_build_tiers(int user_cap, int refresh_hz, int out[8]) {
    int hz = refresh_hz > 0 ? refresh_hz : 60;
    int cap = user_cap > 0 ? user_cap : hz;
    int ceil_fps = cap < hz ? cap : hz;
    if (ceil_fps <= 0) ceil_fps = 60;
    int count = 0;
    if (hz >= 100) {
        const int candidates[5] = { ceil_fps, 120, 90, 80, 60 };
        for (int i = 0; i < 5; i++) {
            int v = candidates[i];
            if (v < 30 && ceil_fps >= 30) continue;
            fnv_adaptive_tier_add(out, &count, v, ceil_fps);
        }
    } else {
        fnv_adaptive_tier_add(out, &count, ceil_fps, ceil_fps);
        const int divisors[3] = { 2, 3, 4 };
        for (int i = 0; i < 3; i++) {
            int d = divisors[i];
            if (hz % d == 0) {
                int v = hz / d;
                if (v >= 30 && v < ceil_fps)
                    fnv_adaptive_tier_add(out, &count, v, ceil_fps);
            }
        }
    }
    if (count == 0) {
        out[0] = ceil_fps;
        count = 1;
    }
    return count;
}

static inline void fnv_adaptive_reset(FNVAdaptivePacing *s, int user_cap, int refresh_hz) {
    memset(s, 0, sizeof *s);
    s->user_cap = user_cap;
    s->refresh_hz = refresh_hz;
    s->tier_count = fnv_adaptive_build_tiers(user_cap, refresh_hz, s->tiers);
    s->tier_idx = 0;
    s->warmup_frames = 30;
}

static inline int fnv_adaptive_target(const FNVAdaptivePacing *s) {
    return s->tier_count > 0 ? s->tiers[s->tier_idx] : 0;
}

static inline int fnv_adaptive_update(FNVAdaptivePacing *s, double cpu_work_ms,
                                      double gpu_work_ms, double wall_interval_ms) {
    if (s->tier_count <= 0) return 0;
    if (s->warmup_frames > 0) {
        s->warmup_frames--;
        return s->tiers[s->tier_idx];
    }
    // Exclude loading/shader spikes and invalid samples; break any streak.
    if (!(cpu_work_ms > 0.0) || cpu_work_ms > 100.0 ||
        gpu_work_ms < 0.0 || gpu_work_ms > 100.0 || wall_interval_ms > 250.0) {
        s->over_sec = 0.0;
        s->under_sec = 0.0;
        return s->tiers[s->tier_idx];
    }
    double cost_ms = gpu_work_ms > cpu_work_ms ? gpu_work_ms : cpu_work_ms;
    s->ema_ms = s->ema_ms > 0.0
        ? (s->ema_ms * 0.875 + cost_ms * 0.125) : cost_ms;

    double dt = wall_interval_ms / 1000.0;
    if (!(dt > 0.0)) dt = 1.0 / (double)s->tiers[s->tier_idx];
    if (dt > 0.1) dt = 0.1;

    if (s->cooldown_sec > 0.0) {
        s->cooldown_sec -= dt;
        if (s->cooldown_sec < 0.0) s->cooldown_sec = 0.0;
        return s->tiers[s->tier_idx];
    }

    double budget_ms = 1000.0 / (double)s->tiers[s->tier_idx];
    if (s->tier_idx + 1 < s->tier_count && s->ema_ms > budget_ms * 0.95)
        s->over_sec += dt;
    else
        s->over_sec = 0.0;
    if (s->tier_idx > 0 &&
        s->ema_ms < (1000.0 / (double)s->tiers[s->tier_idx - 1]) * 0.90)
        s->under_sec += dt;
    else
        s->under_sec = 0.0;

    if (s->over_sec >= 0.5) {
        s->tier_idx++;
        s->over_sec = 0.0;
        s->under_sec = 0.0;
        s->cooldown_sec = 1.0;
    } else if (s->under_sec >= 3.0) {
        s->tier_idx--;
        s->over_sec = 0.0;
        s->under_sec = 0.0;
        s->cooldown_sec = 1.0;
    }
    return s->tiers[s->tier_idx];
}
