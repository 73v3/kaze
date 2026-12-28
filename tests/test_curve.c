// tests/test_curve.c
// Unit tests for PCHIP monotonicity, early-kick-in defaults, asymmetric smoothing,
// hard thermal safety floor, and atomic config/state round-trips.

#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _POSIX_C_SOURCE 200809L
#endif

#include "../src/kaze_curve.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int approx(double a, double b, double eps) {
    return fabs(a - b) <= eps;
}

static void test_default_curve_monotone_and_smooth(void) {
    kaze_config_t cfg;
    kaze_config_preset(&cfg, KAZE_PRESET_EARLY);
    kaze_config_normalise(&cfg, 20.0);

    // Passes exactly through every control point.
    for (int i = 0; i < cfg.count; i++) {
        double v = kaze_curve_eval(&cfg, cfg.pts[i].temp_c, 20.0);
        assert(approx(v, cfg.pts[i].pct, 1e-6));
    }

    // Flat below first point and at 100% at/above 80 C.
    assert(approx(kaze_curve_eval(&cfg, 30.0, 20.0), 20.0, 1e-6));
    assert(approx(kaze_curve_eval(&cfg, 80.0, 20.0), 100.0, 1e-6));
    assert(approx(kaze_curve_eval(&cfg, 92.0, 20.0), 100.0, 1e-6));

    // Strictly non-decreasing and bounded in [20, 100] at 0.25 C steps (zero PCHIP overshoot).
    double prev = kaze_curve_eval(&cfg, 35.0, 20.0);
    for (double t = 35.25; t <= 90.0; t += 0.25) {
        double v = kaze_curve_eval(&cfg, t, 20.0);
        assert(v >= 20.0 - 1e-9 && v <= 100.0 + 1e-9);
        assert(v >= prev - 1e-9);
        prev = v;
    }

    // Early kick-in check: already noticeably above idle by 55 C, strong by 70 C.
    double at55 = kaze_curve_eval(&cfg, 55.0, 20.0);
    double at70 = kaze_curve_eval(&cfg, 70.0, 20.0);
    assert(at55 > 35.0 && at55 < 45.0);
    assert(at70 > 65.0 && at70 < 78.0);
}

static void test_pchip_no_overshoot_on_steep_step(void) {
    kaze_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = KAZE_MODE_CURVE;
    cfg.count = 4;
    cfg.pts[0] = (kaze_point_t){ 40.0, 20.0 };
    cfg.pts[1] = (kaze_point_t){ 50.0, 20.0 };
    cfg.pts[2] = (kaze_point_t){ 55.0, 95.0 };
    cfg.pts[3] = (kaze_point_t){ 80.0, 95.0 };
    kaze_config_normalise(&cfg, 20.0);

    for (double t = 40.0; t <= 80.0; t += 0.1) {
        double v = kaze_curve_eval(&cfg, t, 20.0);
        assert(v >= 20.0 - 1e-9 && v <= 95.0 + 1e-9);
    }
}

static void test_asymmetric_smoother_and_emergency_bypass(void) {
    kaze_smoother_t sm;
    memset(&sm, 0, sizeof(sm));

    double s0 = kaze_smoother_step(&sm, 50.0, 1.5);
    assert(approx(s0, 50.0, 1e-6));

    // Rising step: should move > 40% of the way in one 1.5 s tick (fast kick-in).
    double s_rise = kaze_smoother_step(&sm, 70.0, 1.5);
    assert(s_rise > 58.0 && s_rise < 62.0);

    // Falling step: should decay gently (< 20% of drop in one 1.5 s tick).
    double before_fall = s_rise;
    double s_fall = kaze_smoother_step(&sm, 45.0, 1.5);
    double drop_frac = (before_fall - s_fall) / (before_fall - 45.0);
    assert(drop_frac > 0.10 && drop_frac < 0.20);

    // Emergency bypass: spike >= 82 C snaps immediately without lag.
    double s_emg = kaze_smoother_step(&sm, 83.0, 1.5);
    assert(approx(s_emg, 83.0, 1e-6));
}

static void test_safety_floor(void) {
    // Below 88 C: untouched.
    assert(approx(kaze_apply_safety_floor(20.0, 80.0), 20.0, 1e-6));
    assert(approx(kaze_apply_safety_floor(20.0, 88.0), 20.0, 1e-6));
    // Between 88 C and 93 C: forces fan high even if user set curve to 20%.
    assert(kaze_apply_safety_floor(20.0, 90.5) >= 87.0);
    assert(approx(kaze_apply_safety_floor(20.0, 93.0), 100.0, 1e-6));
    assert(approx(kaze_apply_safety_floor(20.0, 99.0), 100.0, 1e-6));
}

static void test_rpm_conversions(void) {
    // M4 Mac mini range: 1000 .. 4900 RPM.
    assert(kaze_rpm_to_pct(1000.0, 4900.0) == 20);
    assert(kaze_rpm_to_pct(2450.0, 4900.0) == 50);
    assert(kaze_rpm_to_pct(4900.0, 4900.0) == 100);
    assert(approx(kaze_pct_to_rpm(20.0, 1000.0, 4900.0), 1000.0, 1e-6));
    assert(approx(kaze_pct_to_rpm(50.0, 1000.0, 4900.0), 2450.0, 1e-6));
    assert(approx(kaze_pct_to_rpm(100.0, 1000.0, 4900.0), 4900.0, 1e-6));
    assert(approx(kaze_min_pct_for_fan(1000.0, 4900.0), 20.0, 1e-6));
}

static void test_config_and_state_roundtrip(void) {
    const char *cfg_path = "/tmp/kaze_test_curve.conf";
    const char *st_path  = "/tmp/kaze_test.state";

    kaze_config_t orig;
    kaze_config_preset(&orig, KAZE_PRESET_COOL);
    orig.mode = KAZE_MODE_AUTO;
    orig.show_temp_in_bar = true;
    assert(kaze_config_save(cfg_path, &orig, 20.0));

    kaze_config_t loaded;
    assert(kaze_config_load(cfg_path, &loaded, 20.0));
    assert(loaded.mode == KAZE_MODE_AUTO);
    assert(loaded.show_temp_in_bar == true);
    assert(loaded.count == orig.count);
    for (int i = 0; i < orig.count; i++) {
        assert(approx(loaded.pts[i].temp_c, orig.pts[i].temp_c, 0.1));
        assert(approx(loaded.pts[i].pct, orig.pts[i].pct, 0.1));
    }

    kaze_state_t st_out;
    memset(&st_out, 0, sizeof(st_out));
    st_out.timestamp_s = 1798431000;
    st_out.mode = KAZE_MODE_CURVE;
    st_out.cpu_max_c = 64.5;
    st_out.gpu_max_c = 51.2;
    st_out.hot_c = 64.5;
    st_out.smooth_c = 63.1;
    snprintf(st_out.hot_sensor, sizeof(st_out.hot_sensor), "Tp3P");
    st_out.fan_rpm = 2450.0;
    st_out.fan_min_rpm = 1000.0;
    st_out.fan_max_rpm = 4900.0;
    st_out.target_rpm = 2500.0;
    st_out.fan_pct = 50;
    st_out.target_pct = 51;
    st_out.smc_mode = 1;
    st_out.clash_reasserts = 2;
    st_out.failsafe_active = false;

    assert(kaze_state_write(st_path, &st_out));
    kaze_state_t st_in;
    assert(kaze_state_read(st_path, &st_in));
    assert(st_in.timestamp_s == st_out.timestamp_s);
    assert(st_in.mode == KAZE_MODE_CURVE);
    assert(approx(st_in.cpu_max_c, 64.5, 0.1));
    assert(approx(st_in.gpu_max_c, 51.2, 0.1));
    assert(strcmp(st_in.hot_sensor, "Tp3P") == 0);
    assert(st_in.fan_pct == 50);
    assert(st_in.target_pct == 51);
    assert(st_in.smc_mode == 1);
    assert(st_in.clash_reasserts == 2);
    assert(!st_in.failsafe_active);

    unlink(cfg_path);
    unlink(st_path);
}

int main(void) {
    test_default_curve_monotone_and_smooth();
    test_pchip_no_overshoot_on_steep_step();
    test_asymmetric_smoother_and_emergency_bypass();
    test_safety_floor();
    test_rpm_conversions();
    test_config_and_state_roundtrip();
    printf("test_curve: all 6 tests passed\n");
    return 0;
}
