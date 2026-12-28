// src/kaze_common.h
// Shared constants, types, and canonical paths for kaze.

#ifndef KAZE_COMMON_H
#define KAZE_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KAZE_VERSION "0.1.0"

// Canonical runtime paths.
#define KAZE_CONFIG_DIR   "/Library/Application Support/kaze"
#define KAZE_CONFIG_PATH  "/Library/Application Support/kaze/curve.conf"
#define KAZE_STATE_PATH   "/var/run/kaze.state"

// Curve limits.
#define KAZE_MIN_POINTS         2
#define KAZE_MAX_POINTS         10
#define KAZE_TEMP_MIN_C         30.0
#define KAZE_TEMP_MAX_C         95.0
#define KAZE_GRAPH_TEMP_MIN_C   35.0
#define KAZE_GRAPH_TEMP_MAX_C   90.0
#define KAZE_TARGET_CEILING_C   80.0

// Control loop & thermal safety parameters.
#define KAZE_POLL_INTERVAL_MS   1500
#define KAZE_TAU_RISE_S         2.5
#define KAZE_TAU_FALL_S         10.0
#define KAZE_EMERGENCY_BYPASS_C 82.0
#define KAZE_HARD_FLOOR_START_C 88.0
#define KAZE_HARD_FLOOR_FULL_C  93.0
#define KAZE_RPM_DEADBAND       40.0
#define KAZE_SENSOR_MIN_C       5.0
#define KAZE_SENSOR_MAX_C       125.0
#define KAZE_MAX_SENSOR_ERRORS  3
#define KAZE_MAX_SENSORS        128
#define KAZE_STATE_STALE_S      8
#define KAZE_MAX_CONFIG_BYTES   4096

typedef enum {
    KAZE_MODE_CURVE = 0,
    KAZE_MODE_AUTO  = 1
} kaze_mode_t;

typedef enum {
    KAZE_PRESET_EARLY = 0,
    KAZE_PRESET_QUIET = 1,
    KAZE_PRESET_COOL  = 2
} kaze_preset_t;

typedef struct {
    double temp_c;
    double pct;
} kaze_point_t;

typedef struct {
    kaze_mode_t  mode;
    bool         show_temp_in_bar;
    int          count;
    kaze_point_t pts[KAZE_MAX_POINTS];
} kaze_config_t;

typedef struct {
    int64_t     timestamp_s;
    kaze_mode_t mode;
    double      cpu_max_c;
    double      gpu_max_c;
    double      hot_c;
    double      smooth_c;
    char        hot_sensor[8];
    double      fan_rpm;
    double      fan_min_rpm;
    double      fan_max_rpm;
    double      target_rpm;
    int         fan_pct;
    int         target_pct;
    int         smc_mode;       // 0 = auto, 1 = manual, -1 = unknown
    uint32_t    clash_reasserts; // Count of external F0Md resets overridden
    bool        failsafe_active;
} kaze_state_t;

#endif // KAZE_COMMON_H
