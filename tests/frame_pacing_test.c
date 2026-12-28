// Unified frame pacing coordinator and adaptive controller unit tests.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "FNVFramePacing.h"

static int near(double a, double b) { return fabs(a - b) < 1e-12; }

static void test_parse_mode(void) {
    assert(fnv_pacing_parse_mode(NULL) == FNV_PACING_DEFAULT);
    assert(fnv_pacing_parse_mode("") == FNV_PACING_DEFAULT);
    assert(fnv_pacing_parse_mode("unknown") == FNV_PACING_DEFAULT);
    assert(fnv_pacing_parse_mode("cpu") == FNV_PACING_CPU);
    assert(fnv_pacing_parse_mode("native") == FNV_PACING_NATIVE);
    assert(fnv_pacing_parse_mode("adaptive") == FNV_PACING_ADAPTIVE);
}

static void test_resolve_exhaustive(void) {
    static const FNVPacingMode modes[4] = {
        FNV_PACING_DEFAULT, FNV_PACING_CPU, FNV_PACING_NATIVE, FNV_PACING_ADAPTIVE
    };
    static const int fps_values[4] = { 0, 60, 90, 120 };
    static const int hz_values[2] = { 60, 120 };
    static const int fg_values[5] = { 0, 2, 3, 4, 5 };

    for (unsigned mi = 0; mi < 4; mi++) {
        for (unsigned fi = 0; fi < 4; fi++) {
            for (unsigned hi = 0; hi < 2; hi++) {
                for (int vsync = 0; vsync <= 1; vsync++) {
                    for (unsigned gi = 0; gi < 5; gi++) {
                        for (int override = 0; override <= 1; override++) {
                            for (int api = 0; api <= 1; api++) {
                                FNVPacingInput in = {
                                    .mode = modes[mi],
                                    .user_max_fps = fps_values[fi],
                                    .refresh_hz = hz_values[hi],
                                    .vsync_on = vsync,
                                    .fg_mode = fg_values[gi],
                                    .backend_cap_override = override,
                                    .backend_supports_api = api,
                                    .adaptive_target_fps = 0,
                                };
                                FNVPacingPlan p = fnv_pacing_resolve(&in);
                                int cap = in.user_max_fps > 0 ? in.user_max_fps : 0;

                                FNVPacerOwner expected;
                                if (in.fg_mode > 0) expected = FNV_PACER_FG;
                                else if (in.vsync_on) expected = FNV_PACER_BACKEND;
                                else if (cap <= 0) expected = FNV_PACER_NONE;
                                else if (in.backend_cap_override) expected = FNV_PACER_BACKEND;
                                else if ((in.mode == FNV_PACING_NATIVE ||
                                          in.mode == FNV_PACING_ADAPTIVE) &&
                                         in.backend_supports_api)
                                    expected = FNV_PACER_NATIVE;
                                else expected = FNV_PACER_CPU;
                                assert(p.owner == expected);

                                // Strictly one owner: no foreign pacing flags may be set.
                                assert(!(p.use_cpu_wait && p.use_fg_wait));
                                assert(!(p.pp_cpu_paced && p.use_fg_wait));
                                assert(!(p.native_max_fps > 0 && p.owner != FNV_PACER_NATIVE));
                                assert(!p.use_cpu_wait || p.owner == FNV_PACER_CPU);
                                assert(!p.pp_cpu_paced || p.owner == FNV_PACER_CPU);
                                assert(!p.use_fg_wait || p.owner == FNV_PACER_FG);

                                // Latency default is 2 only for eligible native pacing.
                                assert((p.default_max_latency == 2) ==
                                       (p.owner == FNV_PACER_NATIVE));
                                if (p.owner == FNV_PACER_NATIVE) {
                                    assert((in.mode == FNV_PACING_NATIVE ||
                                            in.mode == FNV_PACING_ADAPTIVE) &&
                                           in.backend_supports_api && !in.vsync_on &&
                                           in.fg_mode == 0 && !in.backend_cap_override &&
                                           cap > 0);
                                    assert(p.native_max_fps == p.target_fps &&
                                           p.target_fps > 0);
                                    assert(p.use_cpu_wait == 0 &&
                                           p.use_fg_wait == 0 &&
                                           p.pp_cpu_paced == 0);
                                } else if (p.owner == FNV_PACER_CPU) {
                                    assert(p.use_cpu_wait == 1 && p.pp_cpu_paced == 1);
                                    assert(p.native_max_fps == 0 &&
                                           p.default_max_latency == 0 &&
                                           p.use_fg_wait == 0);
                                    assert(p.target_fps == cap);
                                } else if (p.owner == FNV_PACER_FG) {
                                    assert(p.native_max_fps == 0 &&
                                           p.use_cpu_wait == 0 &&
                                           p.pp_cpu_paced == 0);
                                    assert(p.use_fg_wait == (in.fg_mode >= 3 ? 1 : 0));
                                    assert(p.fg_mult == (in.fg_mode == 4 ? 4 : 2));
                                } else if (p.owner == FNV_PACER_BACKEND) {
                                    assert(p.native_max_fps == 0 &&
                                           p.use_cpu_wait == 0 &&
                                           p.use_fg_wait == 0 &&
                                           p.pp_cpu_paced == 0 &&
                                           p.default_max_latency == 0);
                                } else {
                                    assert(p.target_fps == 0 && p.native_max_fps == 0 &&
                                           p.use_cpu_wait == 0 && p.use_fg_wait == 0 &&
                                           p.pp_cpu_paced == 0 && p.fg_mult == 0 &&
                                           p.fg_real_target_fps == 0 &&
                                           p.default_max_latency == 0 &&
                                           p.min_duration == 0.0 &&
                                           p.present_duration == 0.0);
                                }
                                assert(p.min_duration >= 0.0);
                                assert(p.present_duration >= 0.0);
                                assert(p.present_duration <= p.min_duration + 1e-12);
                            }
                        }
                    }
                }
            }
        }
    }
}

static void test_fg_real_targets(void) {
    struct { int cap, fg, expect; } cases[] = {
        { 60, 2, 30 }, { 90, 2, 45 }, { 120, 2, 60 }, { 120, 4, 30 },
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        FNVPacingInput in = {
            .mode = FNV_PACING_NATIVE,
            .user_max_fps = cases[i].cap,
            .refresh_hz = 120,
            .vsync_on = 1,
            .fg_mode = cases[i].fg,
            .backend_cap_override = 1,
            .backend_supports_api = 1,
            .adaptive_target_fps = 0,
        };
        FNVPacingPlan p = fnv_pacing_resolve(&in);
        assert(p.owner == FNV_PACER_FG);
        assert(p.target_fps == cases[i].cap);
        assert(p.fg_real_target_fps == cases[i].expect);
        assert(p.native_max_fps == 0);
        assert(p.use_cpu_wait == 0);
        assert(p.pp_cpu_paced == 0);
        assert(p.default_max_latency == 0);
        assert(p.use_fg_wait == (cases[i].fg >= 3 ? 1 : 0));
    }
}

static void test_default_latency(void) {
    FNVPacingInput base = {
        .mode = FNV_PACING_NATIVE,
        .user_max_fps = 60,
        .refresh_hz = 60,
        .vsync_on = 0,
        .fg_mode = 0,
        .backend_cap_override = 0,
        .backend_supports_api = 1,
        .adaptive_target_fps = 0,
    };
    FNVPacingInput in = base;
    assert(fnv_pacing_resolve(&in).default_max_latency == 2);
    in.mode = FNV_PACING_ADAPTIVE;
    assert(fnv_pacing_resolve(&in).default_max_latency == 2);

    in = base;
    in.mode = FNV_PACING_DEFAULT;
    assert(fnv_pacing_resolve(&in).default_max_latency == 0);
    in = base;
    in.mode = FNV_PACING_CPU;
    assert(fnv_pacing_resolve(&in).default_max_latency == 0);
    in = base;
    in.backend_supports_api = 0;
    assert(fnv_pacing_resolve(&in).default_max_latency == 0);
    in = base;
    in.mode = FNV_PACING_ADAPTIVE;
    in.backend_supports_api = 0;
    assert(fnv_pacing_resolve(&in).default_max_latency == 0);
    in = base;
    in.vsync_on = 1;
    assert(fnv_pacing_resolve(&in).default_max_latency == 0);
    in = base;
    in.backend_cap_override = 1;
    assert(fnv_pacing_resolve(&in).default_max_latency == 0);
    in = base;
    in.fg_mode = 2;
    assert(fnv_pacing_resolve(&in).default_max_latency == 0);
    in = base;
    in.user_max_fps = 0;
    assert(fnv_pacing_resolve(&in).default_max_latency == 0);
}

static void check_tiers(int cap, int hz, const int *want, int want_count) {
    int out[8] = {0};
    int count = fnv_adaptive_build_tiers(cap, hz, out);
    assert(count == want_count);
    for (int i = 0; i < count; i++) {
        assert(out[i] == want[i]);
        if (i > 0) assert(out[i] < out[i - 1]);
    }
    FNVAdaptivePacing s;
    fnv_adaptive_reset(&s, cap, hz);
    assert(s.tier_count == want_count && s.tier_idx == 0 && s.warmup_frames == 30);
    assert(s.tiers[0] == want[0]);
    assert(fnv_adaptive_target(&s) == want[0]);
}

static void test_tiers(void) {
    static const int t120120[] = { 120, 90, 80, 60 };
    static const int t90120[] = { 90, 80, 60 };
    static const int t60120[] = { 60 };
    static const int t6060[] = { 60, 30 };
    static const int t12060[] = { 60, 30 };
    check_tiers(120, 120, t120120, 4);
    check_tiers(90, 120, t90120, 3);
    check_tiers(60, 120, t60120, 1);
    check_tiers(60, 60, t6060, 2);
    check_tiers(120, 60, t12060, 2);
}

static void test_warmup_and_step_down(void) {
    FNVAdaptivePacing s;
    fnv_adaptive_reset(&s, 120, 120);
    for (int i = 0; i < 30; i++)
        assert(fnv_adaptive_update(&s, 25.0, 0.0, 16.67) == 120);
    assert(s.warmup_frames == 0 && s.tier_idx == 0 && s.ema_ms == 0.0);

    // Sustained overload walks down 120 -> 90 -> 80 -> 60 and stops.
    int transitions[8];
    int ntrans = 1;
    transitions[0] = fnv_adaptive_target(&s);
    for (int i = 0; i < 500 && s.tiers[s.tier_idx] != 60; i++) {
        int t = fnv_adaptive_update(&s, 25.0, 0.0, 16.67);
        if (t != transitions[ntrans - 1]) {
            transitions[ntrans++] = t;
        }
    }
    assert(ntrans == 4);
    assert(transitions[0] == 120 && transitions[1] == 90 &&
           transitions[2] == 80 && transitions[3] == 60);
    for (int i = 0; i < 300; i++)
        assert(fnv_adaptive_update(&s, 25.0, 0.0, 16.67) == 60);
}

static void test_hysteresis_band(void) {
    FNVAdaptivePacing s;
    fnv_adaptive_reset(&s, 120, 120);
    s.warmup_frames = 0;
    s.tier_idx = 2; // 80 fps, budget 12.5 ms
    s.ema_ms = 10.2;
    for (int i = 0; i < 600; i++) // ~10 s
        assert(fnv_adaptive_update(&s, 10.2, 0.0, 16.67) == 80);
    assert(s.tier_idx == 2);
}

static void test_step_up_requires_3s(void) {
    FNVAdaptivePacing s;
    fnv_adaptive_reset(&s, 120, 120);
    s.warmup_frames = 0;
    s.tier_idx = 3; // 60 fps
    s.ema_ms = 6.0;
    for (int i = 0; i < 60; i++) // 1.0 s total must not step up yet
        assert(fnv_adaptive_update(&s, 6.0, 0.0, 16.67) == 60);
    assert(s.tier_idx == 3);
    for (int i = 60; i < 179; i++) // 2.983 s total still must hold
        assert(fnv_adaptive_update(&s, 6.0, 0.0, 16.67) == 60);
    assert(s.tier_idx == 3);
    // Frame 180 crosses the 3.0 s requirement.
    assert(fnv_adaptive_update(&s, 6.0, 0.0, 16.67) == 80);
    assert(s.tier_idx == 2);
}

static void test_wait_free_recovery(void) {
    FNVAdaptivePacing s;
    fnv_adaptive_reset(&s, 120, 120);
    s.warmup_frames = 0;
    s.tier_idx = 3; // start at 60 fps with a tied-over EMA
    s.ema_ms = 16.5;
    int transitions[8];
    int ntrans = 1;
    transitions[0] = fnv_adaptive_target(&s);
    for (int i = 0; i < 800; i++) { // 13.3 s of low CPU/GPU work at 60 Hz wall
        int t = fnv_adaptive_update(&s, 6.0, 4.0, 16.67);
        if (t != transitions[ntrans - 1]) transitions[ntrans++] = t;
    }
    assert(ntrans == 4);
    assert(transitions[0] == 60 && transitions[1] == 80 &&
           transitions[2] == 90 && transitions[3] == 120);
    assert(s.tier_idx == 0 && fnv_adaptive_target(&s) == 120);
}

static void test_outlier_exclusion(void) {
    FNVAdaptivePacing s;
    fnv_adaptive_reset(&s, 120, 120);
    s.warmup_frames = 0;
    for (int i = 0; i < 20; i++)
        assert(fnv_adaptive_update(&s, 20.0, 0.0, 16.67) == 120);
    assert(s.over_sec > 0.3 && s.tier_idx == 0);

    // 400 ms wall stall is excluded and resets the overload streak.
    double ema_before = s.ema_ms;
    assert(fnv_adaptive_update(&s, 20.0, 0.0, 400.0) == 120);
    assert(s.tier_idx == 0 && s.over_sec == 0.0 && s.under_sec == 0.0);
    assert(near(s.ema_ms, ema_before));
    for (int i = 0; i < 20; i++)
        assert(fnv_adaptive_update(&s, 20.0, 0.0, 16.67) == 120);
    for (int i = 0; i < 10; i++)
        fnv_adaptive_update(&s, 20.0, 0.0, 16.67);
    assert(s.tier_idx == 1 && fnv_adaptive_target(&s) == 90);

    // 180 ms CPU spike and 180 ms GPU spike are likewise excluded.
    fnv_adaptive_reset(&s, 120, 120);
    s.warmup_frames = 0;
    for (int i = 0; i < 20; i++) fnv_adaptive_update(&s, 20.0, 0.0, 16.67);
    assert(fnv_adaptive_update(&s, 180.0, 0.0, 16.67) == 120);
    assert(s.tier_idx == 0 && s.over_sec == 0.0 && s.under_sec == 0.0);
    for (int i = 0; i < 20; i++) fnv_adaptive_update(&s, 20.0, 0.0, 16.67);
    assert(fnv_adaptive_update(&s, 5.0, 180.0, 16.67) == 120);
    assert(s.tier_idx == 0 && s.over_sec == 0.0 && s.under_sec == 0.0);
}

static void test_refresh_change(void) {
    FNVAdaptivePacing s;
    fnv_adaptive_reset(&s, 120, 120);
    assert(fnv_adaptive_target(&s) == 120 && s.tier_count == 4);
    fnv_adaptive_reset(&s, 120, 60);
    assert(fnv_adaptive_target(&s) == 60 && s.tier_count == 2);
    assert(s.tiers[0] == 60 && s.tiers[1] == 30);
    fnv_adaptive_reset(&s, 120, 120);
    assert(fnv_adaptive_target(&s) == 120 && s.tier_count == 4);
    assert(s.tiers[0] == 120 && s.tiers[1] == 90 &&
           s.tiers[2] == 80 && s.tiers[3] == 60);
}

int main(void) {
    test_parse_mode();
    test_resolve_exhaustive();
    test_fg_real_targets();
    test_default_latency();
    test_tiers();
    test_warmup_and_step_down();
    test_hysteresis_band();
    test_step_up_requires_3s();
    test_wait_free_recovery();
    test_outlier_exclusion();
    test_refresh_change();
    printf("frame pacing tests passed\n");
    return 0;
}
