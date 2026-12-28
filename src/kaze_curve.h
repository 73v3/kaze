// src/kaze_curve.h
// Smooth monotone cubic Hermite (PCHIP) fan ramp, asymmetric smoothing, and config/state I/O.

#ifndef KAZE_CURVE_H
#define KAZE_CURVE_H

#include "kaze_common.h"

#include <stdbool.h>

typedef struct {
    double window[KAZE_AVG_WINDOW_SAMPLES];
    int    window_count;
    int    window_idx;
    double smooth_c;
    double held_c;
    int    emergency_streak;
    bool   initialised;
} kaze_smoother_t;

// Populate config with one of the built-in presets.
void kaze_config_preset(kaze_config_t *cfg, kaze_preset_t preset);

// Clamp, sort by temp_c, enforce minimum point spacing, and clamp count.
void kaze_config_normalise(kaze_config_t *cfg, double min_pct);

// Evaluate the smooth monotone PCHIP fan curve at temp_c.
// Returns percentage in [min_pct, 100.0].
double kaze_curve_eval(const kaze_config_t *cfg, double temp_c, double min_pct);

// Apply hard thermal failsafe floor above KAZE_HARD_FLOOR_START_C.
double kaze_apply_safety_floor(double curve_pct, double raw_hot_c);

// Update 5-second rolling mean + calm asymmetric EMA + downward hysteresis.
double kaze_smoother_step(kaze_smoother_t *sm, double raw_hot_c, double dt_s);

// Ease-out slew-rate limiter so fan RPM glides smoothly instead of revving abruptly.
double kaze_rpm_glide(double current_rpm, double desired_rpm, double dt_s,
                      bool emergency, double min_rpm, double max_rpm);

// Convert percentage (RPM / Max RPM * 100) to clamped target RPM.
double kaze_pct_to_rpm(double pct, double min_rpm, double max_rpm);

// Convert actual RPM to rounded integer percentage (RPM / Max RPM * 100).
int kaze_rpm_to_pct(double rpm, double max_rpm);

// Compute hardware minimum percentage (ceil(min_rpm / max_rpm * 100), floored to 20% fallback).
double kaze_min_pct_for_fan(double min_rpm, double max_rpm);

// Read curve config safely (O_NOFOLLOW, size bounded). Returns false if missing/invalid.
bool kaze_config_load(const char *path, kaze_config_t *cfg, double min_pct);

// Write curve config atomically via temp file + rename.
bool kaze_config_save(const char *path, const kaze_config_t *cfg, double min_pct);

// Write daemon telemetry state atomically via temp file + rename.
bool kaze_state_write(const char *path, const kaze_state_t *st);

// Read daemon telemetry state. Returns false if missing or unparseable.
bool kaze_state_read(const char *path, kaze_state_t *st);

#endif // KAZE_CURVE_H
