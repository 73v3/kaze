// src/kaze_smc.h
// Minimal pure-C AppleSMC client for reading CPU/GPU temperatures and controlling fans.

#ifndef KAZE_SMC_H
#define KAZE_SMC_H

#include "kaze_common.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    KAZE_SENSOR_CPU = 0,
    KAZE_SENSOR_GPU = 1
} kaze_sensor_kind_t;

typedef struct {
    uint32_t           key;
    char               name[5];
    uint32_t           data_size;
    uint32_t           data_type;
    kaze_sensor_kind_t kind;
} kaze_smc_sensor_t;

typedef struct {
    uint32_t          conn; // io_connect_t
    bool              open;
    int               fan_count;
    double            fan_min_rpm;
    double            fan_max_rpm;
    uint32_t          fan_ac_type;
    uint32_t          fan_ac_size;
    uint32_t          fan_tg_type;
    uint32_t          fan_tg_size;
    bool              has_f0md;
    uint32_t          f0md_size;
    bool              has_fs_force;
    uint32_t          fs_force_size;
    int               sensor_count;
    kaze_smc_sensor_t sensors[KAZE_MAX_SENSORS];
} kaze_smc_t;

typedef struct {
    double cpu_max_c;
    double gpu_max_c;
    double hot_c;
    char   hot_sensor[8];
    bool   has_cpu;
    bool   has_gpu;
} kaze_temps_t;

typedef struct {
    double actual_rpm;
    double target_rpm;
    double min_rpm;
    double max_rpm;
    int    mode; // 0 = auto, 1 = manual, -1 = unknown
} kaze_fan_t;

// Open AppleSMC, discover fan range and live CPU/GPU thermal keys once.
bool kaze_smc_open(kaze_smc_t *smc);

// Close the AppleSMC connection.
void kaze_smc_close(kaze_smc_t *smc);

// Read hottest CPU and GPU core temperatures across cached SMC keys.
bool kaze_smc_read_temps(const kaze_smc_t *smc, kaze_temps_t *out);

// Read current fan telemetry (actual RPM, target RPM, mode).
bool kaze_smc_read_fan(const kaze_smc_t *smc, kaze_fan_t *out);

// Set fan 0 to manual mode and write target RPM (clamped to [min_rpm, max_rpm]).
// Requires root privileges.
bool kaze_smc_set_fan_manual(const kaze_smc_t *smc, double target_rpm);

// Return fan 0 to macOS Automatic mode (F0Md = 0). Requires root privileges.
bool kaze_smc_set_fan_auto(const kaze_smc_t *smc);

#endif // KAZE_SMC_H
