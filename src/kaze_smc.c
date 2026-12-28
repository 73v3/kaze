// src/kaze_smc.c
// Pure ISO C11 AppleSMC interface over macOS IOKit.

#include "kaze_smc.h"

#include <IOKit/IOKitLib.h>
#include <math.h>
#include <string.h>

// AppleSMC user client selectors and commands.
#define SMC_KERNEL_INDEX       2
#define SMC_CMD_READ_KEY       5
#define SMC_CMD_WRITE_KEY      6
#define SMC_CMD_KEY_FROM_INDEX 8
#define SMC_CMD_KEY_INFO       9

#define SMC_FOURCC(a, b, c, d) \
    (((uint32_t)(uint8_t)(a) << 24) | ((uint32_t)(uint8_t)(b) << 16) | \
     ((uint32_t)(uint8_t)(c) << 8)  |  (uint32_t)(uint8_t)(d))

#define SMC_TYPE_FLT   SMC_FOURCC('f', 'l', 't', ' ')
#define SMC_TYPE_SP78  SMC_FOURCC('s', 'p', '7', '8')
#define SMC_TYPE_FPE2  SMC_FOURCC('f', 'p', 'e', '2')
#define SMC_TYPE_UI8   SMC_FOURCC('u', 'i', '8', ' ')
#define SMC_TYPE_UI16  SMC_FOURCC('u', 'i', '1', '6')
#define SMC_TYPE_UI32  SMC_FOURCC('u', 'i', '3', '2')

#define SMC_KEY_COUNT  SMC_FOURCC('#', 'K', 'E', 'Y')
#define SMC_KEY_FNUM   SMC_FOURCC('F', 'N', 'u', 'm')
#define SMC_KEY_F0AC   SMC_FOURCC('F', '0', 'A', 'c')
#define SMC_KEY_F0MN   SMC_FOURCC('F', '0', 'M', 'n')
#define SMC_KEY_F0MX   SMC_FOURCC('F', '0', 'M', 'x')
#define SMC_KEY_F0TG   SMC_FOURCC('F', '0', 'T', 'g')
#define SMC_KEY_F0MD   SMC_FOURCC('F', '0', 'M', 'd')
#define SMC_KEY_FSFRC  SMC_FOURCC('F', 'S', '!', ' ')

typedef struct {
    uint8_t  major;
    uint8_t  minor;
    uint8_t  build;
    uint8_t  reserved;
    uint16_t release;
} smc_vers_t;

typedef struct {
    uint16_t version;
    uint16_t length;
    uint32_t cpu_p_limit;
    uint32_t gpu_p_limit;
    uint32_t mem_p_limit;
} smc_plimit_t;

typedef struct {
    uint32_t data_size;
    uint32_t data_type;
    uint8_t  data_attributes;
} smc_key_info_t;

typedef struct {
    uint32_t       key;
    smc_vers_t     vers;
    smc_plimit_t   p_limit;
    smc_key_info_t key_info;
    uint8_t        result;
    uint8_t        status;
    uint8_t        data8;
    uint32_t       data32;
    uint8_t        bytes[32];
} smc_key_data_t;

_Static_assert(sizeof(smc_key_data_t) == 80, "smc_key_data_t must match AppleSMC 80-byte ABI");

static void fourcc_to_str(uint32_t key, char out[5]) {
    out[0] = (char)((key >> 24) & 0xFFU);
    out[1] = (char)((key >> 16) & 0xFFU);
    out[2] = (char)((key >>  8) & 0xFFU);
    out[3] = (char)(key & 0xFFU);
    out[4] = '\0';
}

static bool smc_call(io_connect_t conn, const smc_key_data_t *in, smc_key_data_t *out) {
    size_t out_size = sizeof(*out);
    memset(out, 0, sizeof(*out));
    kern_return_t kr = IOConnectCallStructMethod(
        conn, SMC_KERNEL_INDEX, in, sizeof(*in), out, &out_size
    );
    return (kr == KERN_SUCCESS) && (out->result == 0);
}

static bool smc_get_key_info(io_connect_t conn, uint32_t key, uint32_t *size, uint32_t *type) {
    smc_key_data_t in;
    smc_key_data_t out;
    memset(&in, 0, sizeof(in));
    in.key = key;
    in.data8 = SMC_CMD_KEY_INFO;
    if (!smc_call(conn, &in, &out)) {
        return false;
    }
    if (size) *size = out.key_info.data_size;
    if (type) *type = out.key_info.data_type;
    return true;
}

static bool smc_read_raw(io_connect_t conn, uint32_t key, uint32_t size, uint8_t bytes[32]) {
    if (size == 0 || size > 32) {
        return false;
    }
    smc_key_data_t in;
    smc_key_data_t out;
    memset(&in, 0, sizeof(in));
    in.key = key;
    in.key_info.data_size = size;
    in.data8 = SMC_CMD_READ_KEY;
    if (!smc_call(conn, &in, &out)) {
        return false;
    }
    memcpy(bytes, out.bytes, size);
    return true;
}

static bool smc_write_raw(io_connect_t conn, uint32_t key, uint32_t size, const uint8_t *bytes) {
    if (size == 0 || size > 32) {
        return false;
    }
    smc_key_data_t in;
    smc_key_data_t out;
    memset(&in, 0, sizeof(in));
    in.key = key;
    in.key_info.data_size = size;
    in.data8 = SMC_CMD_WRITE_KEY;
    memcpy(in.bytes, bytes, size);
    return smc_call(conn, &in, &out);
}

static bool decode_float_value(uint32_t type, uint32_t size, const uint8_t *bytes, double *out_val) {
    if (type == SMC_TYPE_FLT && size == 4) {
        float f = 0.0f;
        memcpy(&f, bytes, sizeof(f));
        if (!isfinite(f)) return false;
        *out_val = (double)f;
        return true;
    }
    if (type == SMC_TYPE_SP78 && size == 2) {
        int16_t raw = (int16_t)(((uint16_t)bytes[0] << 8) | (uint16_t)bytes[1]);
        *out_val = (double)raw / 256.0;
        return true;
    }
    if (type == SMC_TYPE_FPE2 && size == 2) {
        uint16_t raw = (uint16_t)(((uint16_t)bytes[0] << 8) | (uint16_t)bytes[1]);
        *out_val = (double)raw / 4.0;
        return true;
    }
    return false;
}

static bool read_number_key(io_connect_t conn, uint32_t key, double *out_val,
                            uint32_t *out_type, uint32_t *out_size) {
    uint32_t sz = 0, ty = 0;
    uint8_t bytes[32];
    if (!smc_get_key_info(conn, key, &sz, &ty)) return false;
    if (!smc_read_raw(conn, key, sz, bytes)) return false;
    if (out_type) *out_type = ty;
    if (out_size) *out_size = sz;
    return decode_float_value(ty, sz, bytes, out_val);
}

static bool classify_temp_key(const char name[5], kaze_sensor_kind_t *kind) {
    if (name[0] != 'T') return false;
    // Apple Silicon CPU sensors: Tp* (P-cores), Te* (E-cores), TC* (CPU die/max).
    if (name[1] == 'p' || name[1] == 'e' || name[1] == 'C') {
        *kind = KAZE_SENSOR_CPU;
        return true;
    }
    // Apple Silicon & Intel GPU sensors: Tg* (GPU cores), TG* (Intel GPU die).
    if (name[1] == 'g' || name[1] == 'G') {
        *kind = KAZE_SENSOR_GPU;
        return true;
    }
    return false;
}

static int base62_rank(char c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'A' && c <= 'Z') return 10 + (int)(c - 'A');
    if (c >= 'a' && c <= 'z') return 36 + (int)(c - 'a');
    return -1;
}

static bool has_matching_key(const kaze_smc_sensor_t *arr, int count,
                             const char prefix[3], int target_rank) {
    for (int i = 0; i < count; i++) {
        if (arr[i].name[0] == prefix[0] &&
            arr[i].name[1] == prefix[1] &&
            arr[i].name[2] == prefix[2] &&
            base62_rank(arr[i].name[3]) == target_rank) {
            return true;
        }
    }
    return false;
}

static void add_filtered_group(kaze_smc_t *smc, const kaze_smc_sensor_t *cands,
                               int cand_count, kaze_sensor_kind_t kind) {
    // Detect Apple Silicon (min, live, peak-hold) consecutive base-62 triplets (e.g. Tp0a/Tp0b/Tp0c).
    // When triplets are present, select only the middle (live) register plus TCMb, excluding
    // transient peak-hold registers (e.g. Tp0c, Tp3P, Tp3X, TCMz) that spike 15-20 C above core temp.
    int triplet_mids = 0;
    for (int i = 0; i < cand_count; i++) {
        if (cands[i].kind != kind) continue;
        if (cands[i].name[1] == 'C') continue; // Cluster summary keys handled separately.
        int r = base62_rank(cands[i].name[3]);
        if (r > 0 &&
            has_matching_key(cands, cand_count, cands[i].name, r - 1) &&
            has_matching_key(cands, cand_count, cands[i].name, r + 1)) {
            triplet_mids++;
        }
    }

    for (int i = 0; i < cand_count && smc->sensor_count < KAZE_MAX_SENSORS; i++) {
        if (cands[i].kind != kind) continue;
        // Always exclude TCMz (hardware transient peak-hold summary).
        if (memcmp(cands[i].name, "TCMz", 4) == 0) continue;

        if (triplet_mids > 0) {
            if (memcmp(cands[i].name, "TCMb", 4) == 0) {
                smc->sensors[smc->sensor_count++] = cands[i];
                continue;
            }
            if (cands[i].name[1] == 'C') continue;
            int r = base62_rank(cands[i].name[3]);
            if (r > 0 &&
                has_matching_key(cands, cand_count, cands[i].name, r - 1) &&
                has_matching_key(cands, cand_count, cands[i].name, r + 1)) {
                smc->sensors[smc->sensor_count++] = cands[i];
            }
        } else {
            // M1/M2/Intel fallback where AppleSMC exposes one live key per core.
            smc->sensors[smc->sensor_count++] = cands[i];
        }
    }
}

static void discover_sensors(kaze_smc_t *smc) {
    uint32_t sz = 0, ty = 0;
    uint8_t bytes[32];
    if (!smc_get_key_info(smc->conn, SMC_KEY_COUNT, &sz, &ty) || sz != 4) {
        return;
    }
    if (!smc_read_raw(smc->conn, SMC_KEY_COUNT, 4, bytes)) {
        return;
    }
    uint32_t total = ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
                     ((uint32_t)bytes[2] <<  8) |  (uint32_t)bytes[3];
    if (total > 8192) total = 8192;

    kaze_smc_sensor_t cands[KAZE_MAX_SENSORS];
    int cand_count = 0;

    for (uint32_t i = 0; i < total && cand_count < KAZE_MAX_SENSORS; i++) {
        smc_key_data_t in;
        smc_key_data_t out;
        memset(&in, 0, sizeof(in));
        in.data8 = SMC_CMD_KEY_FROM_INDEX;
        in.data32 = i;
        if (!smc_call(smc->conn, &in, &out)) {
            continue;
        }
        char name[5];
        fourcc_to_str(out.key, name);
        kaze_sensor_kind_t kind = KAZE_SENSOR_CPU;
        if (!classify_temp_key(name, &kind)) {
            continue;
        }
        uint32_t ksz = 0, kty = 0;
        if (!smc_get_key_info(smc->conn, out.key, &ksz, &kty)) {
            continue;
        }
        if (kty != SMC_TYPE_FLT && kty != SMC_TYPE_SP78) {
            continue;
        }
        uint8_t raw[32];
        double val = 0.0;
        if (!smc_read_raw(smc->conn, out.key, ksz, raw)) {
            continue;
        }
        if (!decode_float_value(kty, ksz, raw, &val)) {
            continue;
        }
        // Register every finite CPU/GPU temp key even if currently 0 C (Apple Silicon
        // power-gates the GPU rail at idle, so Tg* reads 0.0 until the GPU wakes).
        if (val < -1.0 || val > KAZE_SENSOR_MAX_C) {
            continue;
        }
        kaze_smc_sensor_t *s = &cands[cand_count++];
        s->key = out.key;
        memcpy(s->name, name, sizeof(name));
        s->data_size = ksz;
        s->data_type = kty;
        s->kind = kind;
    }

    add_filtered_group(smc, cands, cand_count, KAZE_SENSOR_CPU);
    add_filtered_group(smc, cands, cand_count, KAZE_SENSOR_GPU);
}

bool kaze_smc_open(kaze_smc_t *smc) {
    memset(smc, 0, sizeof(*smc));

    CFMutableDictionaryRef matching = IOServiceMatching("AppleSMC");
    if (!matching) {
        return false;
    }
    io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, matching);
    if (!service) {
        return false;
    }
    io_connect_t conn = 0;
    kern_return_t kr = IOServiceOpen(service, mach_task_self(), 0, &conn);
    IOObjectRelease(service);
    if (kr != KERN_SUCCESS) {
        return false;
    }

    smc->conn = (uint32_t)conn;
    smc->open = true;

    // Fan count.
    uint32_t sz = 0, ty = 0;
    uint8_t bytes[32];
    if (smc_get_key_info(smc->conn, SMC_KEY_FNUM, &sz, &ty) &&
        sz == 1 && smc_read_raw(smc->conn, SMC_KEY_FNUM, 1, bytes)) {
        smc->fan_count = (int)bytes[0];
    }

    // Fan 0 range and key metadata.
    double ac = 0.0, tg = 0.0;
    (void)read_number_key(smc->conn, SMC_KEY_F0MN, &smc->fan_min_rpm, NULL, NULL);
    (void)read_number_key(smc->conn, SMC_KEY_F0MX, &smc->fan_max_rpm, NULL, NULL);
    (void)read_number_key(smc->conn, SMC_KEY_F0AC, &ac, &smc->fan_ac_type, &smc->fan_ac_size);
    (void)read_number_key(smc->conn, SMC_KEY_F0TG, &tg, &smc->fan_tg_type, &smc->fan_tg_size);

    if (smc_get_key_info(smc->conn, SMC_KEY_F0MD, &smc->f0md_size, &ty) && smc->f0md_size == 1) {
        smc->has_f0md = true;
    }
    if (smc_get_key_info(smc->conn, SMC_KEY_FSFRC, &smc->fs_force_size, &ty) && smc->fs_force_size == 2) {
        smc->has_fs_force = true;
    }

    discover_sensors(smc);
    return true;
}

void kaze_smc_close(kaze_smc_t *smc) {
    if (smc && smc->open) {
        IOServiceClose((io_connect_t)smc->conn);
        smc->conn = 0;
        smc->open = false;
    }
}

bool kaze_smc_read_temps(const kaze_smc_t *smc, kaze_temps_t *out) {
    if (!smc || !smc->open || !out || smc->sensor_count == 0) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->hot_sensor[0] = '-';
    out->hot_sensor[1] = '\0';

    uint8_t raw[32];
    for (int i = 0; i < smc->sensor_count; i++) {
        const kaze_smc_sensor_t *s = &smc->sensors[i];
        double val = 0.0;
        if (!smc_read_raw(smc->conn, s->key, s->data_size, raw)) {
            continue;
        }
        if (!decode_float_value(s->data_type, s->data_size, raw, &val)) {
            continue;
        }
        if (val < KAZE_SENSOR_MIN_C || val > KAZE_SENSOR_MAX_C) {
            continue;
        }
        if (s->kind == KAZE_SENSOR_CPU) {
            if (!out->has_cpu || val > out->cpu_max_c) {
                out->cpu_max_c = val;
                out->has_cpu = true;
            }
        } else {
            if (!out->has_gpu || val > out->gpu_max_c) {
                out->gpu_max_c = val;
                out->has_gpu = true;
            }
        }
        if (val > out->hot_c) {
            out->hot_c = val;
            memcpy(out->hot_sensor, s->name, 5);
        }
    }
    return out->has_cpu || out->has_gpu;
}

bool kaze_smc_read_fan(const kaze_smc_t *smc, kaze_fan_t *out) {
    if (!smc || !smc->open || !out || smc->fan_count < 1) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->min_rpm = smc->fan_min_rpm;
    out->max_rpm = smc->fan_max_rpm;
    out->mode = -1;

    uint8_t raw[32];
    if (smc->fan_ac_size > 0 && smc_read_raw(smc->conn, SMC_KEY_F0AC, smc->fan_ac_size, raw)) {
        (void)decode_float_value(smc->fan_ac_type, smc->fan_ac_size, raw, &out->actual_rpm);
    } else {
        return false;
    }

    if (smc->fan_tg_size > 0 && smc_read_raw(smc->conn, SMC_KEY_F0TG, smc->fan_tg_size, raw)) {
        (void)decode_float_value(smc->fan_tg_type, smc->fan_tg_size, raw, &out->target_rpm);
    }

    if (smc->has_f0md && smc_read_raw(smc->conn, SMC_KEY_F0MD, 1, raw)) {
        out->mode = (int)raw[0];
    } else if (smc->has_fs_force && smc_read_raw(smc->conn, SMC_KEY_FSFRC, 2, raw)) {
        uint16_t mask = (uint16_t)(((uint16_t)raw[0] << 8) | (uint16_t)raw[1]);
        out->mode = (mask & 1U) ? 1 : 0;
    }

    return true;
}

bool kaze_smc_set_fan_manual(const kaze_smc_t *smc, double target_rpm) {
    if (!smc || !smc->open || smc->fan_count < 1 || smc->fan_max_rpm <= 0.0) {
        return false;
    }
    if (target_rpm < smc->fan_min_rpm) target_rpm = smc->fan_min_rpm;
    if (target_rpm > smc->fan_max_rpm) target_rpm = smc->fan_max_rpm;

    if (smc->has_f0md) {
        uint8_t manual = 1;
        if (!smc_write_raw(smc->conn, SMC_KEY_F0MD, 1, &manual)) {
            return false;
        }
    } else if (smc->has_fs_force) {
        uint8_t raw[32];
        if (!smc_read_raw(smc->conn, SMC_KEY_FSFRC, 2, raw)) return false;
        uint16_t mask = (uint16_t)(((uint16_t)raw[0] << 8) | (uint16_t)raw[1]);
        mask |= 1U;
        uint8_t out[2] = { (uint8_t)(mask >> 8), (uint8_t)(mask & 0xFFU) };
        if (!smc_write_raw(smc->conn, SMC_KEY_FSFRC, 2, out)) return false;
    } else {
        return false;
    }

    if (smc->fan_tg_type == SMC_TYPE_FLT && smc->fan_tg_size == 4) {
        float f = (float)target_rpm;
        uint8_t bytes[4];
        memcpy(bytes, &f, sizeof(f));
        return smc_write_raw(smc->conn, SMC_KEY_F0TG, 4, bytes);
    }
    if (smc->fan_tg_type == SMC_TYPE_FPE2 && smc->fan_tg_size == 2) {
        uint16_t encoded = (uint16_t)(target_rpm * 4.0 + 0.5);
        uint8_t bytes[2] = { (uint8_t)(encoded >> 8), (uint8_t)(encoded & 0xFFU) };
        return smc_write_raw(smc->conn, SMC_KEY_F0TG, 2, bytes);
    }
    return false;
}

bool kaze_smc_set_fan_auto(const kaze_smc_t *smc) {
    if (!smc || !smc->open || smc->fan_count < 1) {
        return false;
    }
    if (smc->has_f0md) {
        uint8_t automatic = 0;
        return smc_write_raw(smc->conn, SMC_KEY_F0MD, 1, &automatic);
    }
    if (smc->has_fs_force) {
        uint8_t raw[32];
        if (!smc_read_raw(smc->conn, SMC_KEY_FSFRC, 2, raw)) return false;
        uint16_t mask = (uint16_t)(((uint16_t)raw[0] << 8) | (uint16_t)raw[1]);
        mask &= (uint16_t)(~1U);
        uint8_t out[2] = { (uint8_t)(mask >> 8), (uint8_t)(mask & 0xFFU) };
        return smc_write_raw(smc->conn, SMC_KEY_FSFRC, 2, out);
    }
    return false;
}
