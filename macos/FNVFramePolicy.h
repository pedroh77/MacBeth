#pragma once

// Sample one completed scene buffer every four real frames. An occasional hitch or
// idle menu must not switch settings. Recovery requires a larger, sustained margin.
typedef struct {
    unsigned level, over, under;
    double average;
} FNVFrameBudget;

static inline unsigned fnv_budget_update(FNVFrameBudget *state, double gpu_ms, int target) {
    if (target <= 0 || !(gpu_ms > 0 && gpu_ms < 250)) return state->level;
    double load = gpu_ms * target / 1000.0;
    state->average = state->average ? state->average * 0.875 + load * 0.125 : load;
    state->over = state->average > 0.93 ? state->over + 1 : 0;
    state->under = state->average < 0.68 ? state->under + 1 : 0;
    if (state->over >= 24 && state->level < 2) {
        state->level++;
        state->over = 0;
    } else if (state->under >= 120 && state->level) {
        state->level--;
        state->under = 0;
    }
    return state->level;
}

// Limit auto 4x to an output cadence that leaves room for 30 real frames/s.
// Once demoted, require two seconds of headroom at 60 real frames/s to recover.
typedef struct { unsigned slow, fast; int reduced; } FNVFrameMultiplier;

static inline int fnv_auto_multiplier(FNVFrameMultiplier *state, double min_duration, double dt) {
    if (min_duration > 1.0 / 120.0) {
        *state = (FNVFrameMultiplier){0};
        return 2;
    }
    if (!(dt > 0 && dt < 0.1)) {
        state->slow = state->fast = 0;
    } else {
        state->slow = dt > 1.0 / 28.0 ? state->slow + 1 : 0;
        state->fast = dt < 1.0 / 36.0 ? state->fast + 1 : 0;
        if (state->slow >= 12) state->reduced = 1;
        if (state->fast >= 120) state->reduced = 0;
    }
    return state->reduced ? 2 : 4;
}
