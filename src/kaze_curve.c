// src/kaze_curve.c
// Pure ISO C11 PCHIP spline interpolation, asymmetric smoothing, and atomic config/state I/O.

#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _POSIX_C_SOURCE 200809L
#endif

#include "kaze_curve.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static double clamp_d(double v, double lo, double hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void kaze_config_preset(kaze_config_t *cfg, kaze_preset_t preset) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->mode = KAZE_MODE_CURVE;

    static const kaze_point_t early_pts[5] = {
        { 45.0,  20.0 },
        { 55.0,  28.0 },
        { 65.0,  44.0 },
        { 73.0,  72.0 },
        { 80.0, 100.0 }
    };
    static const kaze_point_t quiet_pts[5] = {
        { 50.0,  20.0 },
        { 60.0,  26.0 },
        { 70.0,  44.0 },
        { 77.0,  72.0 },
        { 83.0, 100.0 }
    };
    static const kaze_point_t cool_pts[5] = {
        { 40.0,  22.0 },
        { 50.0,  34.0 },
        { 60.0,  54.0 },
        { 70.0,  80.0 },
        { 77.0, 100.0 }
    };

    const kaze_point_t *src = early_pts;
    if (preset == KAZE_PRESET_QUIET) src = quiet_pts;
    else if (preset == KAZE_PRESET_COOL) src = cool_pts;

    cfg->count = 5;
    memcpy(cfg->pts, src, sizeof(early_pts));
}

void kaze_config_normalise(kaze_config_t *cfg, double min_pct) {
    if (min_pct < 0.0 || min_pct > 95.0) min_pct = 20.0;
    if (cfg->mode != KAZE_MODE_CURVE && cfg->mode != KAZE_MODE_AUTO) {
        cfg->mode = KAZE_MODE_CURVE;
    }
    if (cfg->count < KAZE_MIN_POINTS) {
        kaze_mode_t saved_mode = cfg->mode;
        bool saved_show = cfg->show_temp_in_bar;
        kaze_config_preset(cfg, KAZE_PRESET_EARLY);
        cfg->mode = saved_mode;
        cfg->show_temp_in_bar = saved_show;
    }
    if (cfg->count > KAZE_MAX_POINTS) {
        cfg->count = KAZE_MAX_POINTS;
    }

    for (int i = 0; i < cfg->count; i++) {
        cfg->pts[i].temp_c = clamp_d(cfg->pts[i].temp_c, KAZE_TEMP_MIN_C, KAZE_TEMP_MAX_C);
        cfg->pts[i].pct    = clamp_d(cfg->pts[i].pct, min_pct, 100.0);
    }

    // Insertion sort by temperature (N <= 10).
    for (int i = 1; i < cfg->count; i++) {
        kaze_point_t key = cfg->pts[i];
        int j = i - 1;
        while (j >= 0 && cfg->pts[j].temp_c > key.temp_c) {
            cfg->pts[j + 1] = cfg->pts[j];
            j--;
        }
        cfg->pts[j + 1] = key;
    }

    // Guarantee strictly increasing x spacing (at least 1.0 C apart).
    for (int i = 1; i < cfg->count; i++) {
        if (cfg->pts[i].temp_c < cfg->pts[i - 1].temp_c + 1.0) {
            cfg->pts[i].temp_c = cfg->pts[i - 1].temp_c + 1.0;
        }
    }
    // Pull back from the right if spacing pushed past KAZE_TEMP_MAX_C.
    for (int i = cfg->count - 1; i >= 0; i--) {
        double hi = KAZE_TEMP_MAX_C - (double)(cfg->count - 1 - i);
        if (cfg->pts[i].temp_c > hi) {
            cfg->pts[i].temp_c = hi;
        }
    }
}

double kaze_curve_eval(const kaze_config_t *cfg, double temp_c, double min_pct) {
    if (!cfg || cfg->count < KAZE_MIN_POINTS) {
        return clamp_d(min_pct, 0.0, 100.0);
    }
    int n = cfg->count;
    if (n > KAZE_MAX_POINTS) n = KAZE_MAX_POINTS;

    if (temp_c <= cfg->pts[0].temp_c) {
        return clamp_d(cfg->pts[0].pct, min_pct, 100.0);
    }
    if (temp_c >= cfg->pts[n - 1].temp_c) {
        return clamp_d(cfg->pts[n - 1].pct, min_pct, 100.0);
    }

    // Fritsch-Carlson monotone piecewise cubic Hermite interpolation (PCHIP).
    double h[KAZE_MAX_POINTS - 1];
    double delta[KAZE_MAX_POINTS - 1];
    double m[KAZE_MAX_POINTS];

    for (int i = 0; i < n - 1; i++) {
        h[i] = cfg->pts[i + 1].temp_c - cfg->pts[i].temp_c;
        if (h[i] <= 1e-6) h[i] = 1e-6;
        delta[i] = (cfg->pts[i + 1].pct - cfg->pts[i].pct) / h[i];
    }

    if (n == 2) {
        m[0] = delta[0];
        m[1] = delta[0];
    } else {
        // Interior tangents: weighted harmonic mean when adjacent secants share sign.
        for (int i = 1; i < n - 1; i++) {
            if (delta[i - 1] * delta[i] <= 0.0) {
                m[i] = 0.0;
            } else {
                double w1 = 2.0 * h[i] + h[i - 1];
                double w2 = h[i] + 2.0 * h[i - 1];
                m[i] = (w1 + w2) / (w1 / delta[i - 1] + w2 / delta[i]);
            }
        }
        // Endpoint tangents (non-centred three-point formula, clamped for monotonicity).
        double d0 = ((2.0 * h[0] + h[1]) * delta[0] - h[0] * delta[1]) / (h[0] + h[1]);
        if (d0 * delta[0] <= 0.0) {
            d0 = 0.0;
        } else if (delta[0] * delta[1] < 0.0 && fabs(d0) > fabs(3.0 * delta[0])) {
            d0 = 3.0 * delta[0];
        }
        m[0] = d0;

        int k = n - 2;
        double dn = ((2.0 * h[k] + h[k - 1]) * delta[k] - h[k] * delta[k - 1]) / (h[k] + h[k - 1]);
        if (dn * delta[k] <= 0.0) {
            dn = 0.0;
        } else if (delta[k] * delta[k - 1] < 0.0 && fabs(dn) > fabs(3.0 * delta[k])) {
            dn = 3.0 * delta[k];
        }
        m[n - 1] = dn;
    }

    // Locate segment.
    int seg = 0;
    for (int i = 0; i < n - 1; i++) {
        if (temp_c <= cfg->pts[i + 1].temp_c) {
            seg = i;
            break;
        }
    }

    double t = (temp_c - cfg->pts[seg].temp_c) / h[seg];
    double t2 = t * t;
    double t3 = t2 * t;

    double h00 =  2.0 * t3 - 3.0 * t2 + 1.0;
    double h10 =        t3 - 2.0 * t2 + t;
    double h01 = -2.0 * t3 + 3.0 * t2;
    double h11 =        t3 -       t2;

    double val = h00 * cfg->pts[seg].pct +
                 h10 * h[seg] * m[seg] +
                 h01 * cfg->pts[seg + 1].pct +
                 h11 * h[seg] * m[seg + 1];

    return clamp_d(val, min_pct, 100.0);
}

double kaze_apply_safety_floor(double curve_pct, double raw_hot_c) {
    if (raw_hot_c <= KAZE_HARD_FLOOR_START_C) {
        return curve_pct;
    }
    if (raw_hot_c >= KAZE_HARD_FLOOR_FULL_C) {
        return 100.0;
    }
    double frac = (raw_hot_c - KAZE_HARD_FLOOR_START_C) /
                  (KAZE_HARD_FLOOR_FULL_C - KAZE_HARD_FLOOR_START_C);
    double floor_pct = 75.0 + 25.0 * frac;
    return (curve_pct > floor_pct) ? curve_pct : floor_pct;
}

double kaze_smoother_step(kaze_smoother_t *sm, double raw_hot_c, double dt_s) {
    // Push into 5-second rolling ring buffer.
    sm->window[sm->window_idx] = raw_hot_c;
    sm->window_idx = (sm->window_idx + 1) % KAZE_AVG_WINDOW_SAMPLES;
    if (sm->window_count < KAZE_AVG_WINDOW_SAMPLES) {
        sm->window_count++;
    }

    double sum = 0.0;
    for (int i = 0; i < sm->window_count; i++) {
        sum += sm->window[i];
    }
    double avg_c = sum / (double)sm->window_count;

    if (!sm->initialised || dt_s <= 0.0) {
        sm->smooth_c = avg_c;
        sm->held_c = avg_c;
        sm->emergency_streak = (raw_hot_c >= KAZE_EMERGENCY_BYPASS_C) ? 1 : 0;
        sm->initialised = true;
        return sm->held_c;
    }

    // Track sustained emergency heat (require consecutive ticks so brief spikes do not rev).
    if (raw_hot_c >= KAZE_EMERGENCY_BYPASS_C) {
        sm->emergency_streak++;
    } else {
        sm->emergency_streak = 0;
    }

    if (sm->emergency_streak >= KAZE_EMERGENCY_TICKS && raw_hot_c > sm->smooth_c) {
        sm->smooth_c = raw_hot_c;
        sm->held_c = raw_hot_c;
        return sm->held_c;
    }

    // Calm asymmetric EMA on top of the 5-second rolling average.
    double tau = (avg_c >= sm->smooth_c) ? KAZE_TAU_RISE_S : KAZE_TAU_FALL_S;
    double alpha = 1.0 - exp(-dt_s / tau);
    sm->smooth_c += alpha * (avg_c - sm->smooth_c);

    // Downward hysteresis band: rise freely, but wait for a 2 C drop before stepping down.
    if (sm->smooth_c >= sm->held_c) {
        sm->held_c = sm->smooth_c;
    } else if (sm->smooth_c <= sm->held_c - KAZE_HYSTERESIS_C) {
        sm->held_c = sm->smooth_c + KAZE_HYSTERESIS_C;
    }

    return sm->held_c;
}

double kaze_rpm_glide(double current_rpm, double desired_rpm, double dt_s,
                      bool emergency, double min_rpm, double max_rpm) {
    if (dt_s <= 0.0) {
        return clamp_d(desired_rpm, min_rpm, max_rpm);
    }
    double diff = desired_rpm - current_rpm;
    if (fabs(diff) <= 1.0) {
        return clamp_d(desired_rpm, min_rpm, max_rpm);
    }

    // Ease-out proportional step capped by max acoustic slew rate.
    double ease_frac = 1.0 - exp(-dt_s / (emergency ? 1.5 : 4.0));
    double step = diff * ease_frac;

    double max_up   = (emergency ? KAZE_SLEW_EMERGENCY_RPM_S : KAZE_SLEW_UP_RPM_S) * dt_s;
    double max_down = KAZE_SLEW_DOWN_RPM_S * dt_s;

    if (step > max_up) step = max_up;
    if (step < -max_down) step = -max_down;

    // Ensure steady progress when far from target (avoid asymptotically stalling short of endpoints).
    if (fabs(diff) > 15.0 && fabs(step) < 15.0 * dt_s) {
        step = (diff > 0.0) ? (15.0 * dt_s) : (-15.0 * dt_s);
        if (fabs(step) > fabs(diff)) step = diff;
    }

    return clamp_d(current_rpm + step, min_rpm, max_rpm);
}

double kaze_pct_to_rpm(double pct, double min_rpm, double max_rpm) {
    if (max_rpm <= 0.0) return min_rpm;
    double rpm = (clamp_d(pct, 0.0, 100.0) / 100.0) * max_rpm;
    return clamp_d(rpm, min_rpm, max_rpm);
}

int kaze_rpm_to_pct(double rpm, double max_rpm) {
    if (max_rpm <= 0.0) return 0;
    int pct = (int)lround((rpm / max_rpm) * 100.0);
    if (pct < 0) return 0;
    if (pct > 100) return 100;
    return pct;
}

double kaze_min_pct_for_fan(double min_rpm, double max_rpm) {
    if (min_rpm <= 0.0 || max_rpm <= 0.0 || min_rpm >= max_rpm) {
        return 20.0;
    }
    double pct = floor((min_rpm / max_rpm) * 100.0);
    return clamp_d(pct, 5.0, 50.0);
}

bool kaze_config_load(const char *path, kaze_config_t *cfg, double min_pct) {
    if (!path || !cfg) return false;

    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;

    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > KAZE_MAX_CONFIG_BYTES) {
        close(fd);
        return false;
    }

    char buf[KAZE_MAX_CONFIG_BYTES + 1];
    ssize_t n = read(fd, buf, (size_t)st.st_size);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';

    kaze_config_t parsed;
    memset(&parsed, 0, sizeof(parsed));
    parsed.mode = KAZE_MODE_CURVE;

    char *line = buf;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';

        while (*line == ' ' || *line == '\t') line++;
        if (*line != '#' && *line != '\0') {
            if (strncmp(line, "mode=", 5) == 0) {
                if (strncmp(line + 5, "auto", 4) == 0) {
                    parsed.mode = KAZE_MODE_AUTO;
                } else if (strncmp(line + 5, "curve", 5) == 0) {
                    parsed.mode = KAZE_MODE_CURVE;
                }
            } else if (strncmp(line, "show_temp=", 10) == 0) {
                parsed.show_temp_in_bar = (strtol(line + 10, NULL, 10) != 0);
            } else if (strncmp(line, "point=", 6) == 0 && parsed.count < KAZE_MAX_POINTS) {
                double tc = 0.0, pc = 0.0;
                if (sscanf(line + 6, "%lf,%lf", &tc, &pc) == 2 && isfinite(tc) && isfinite(pc)) {
                    parsed.pts[parsed.count].temp_c = tc;
                    parsed.pts[parsed.count].pct = pc;
                    parsed.count++;
                }
            }
        }
        line = nl ? (nl + 1) : NULL;
    }

    if (parsed.count < KAZE_MIN_POINTS) {
        return false;
    }
    kaze_config_normalise(&parsed, min_pct);
    *cfg = parsed;
    return true;
}

static bool write_atomic_file(const char *path, const char *data, size_t len, mode_t mode) {
    char tmp_path[512];
    int written = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp.%ld", path, (long)getpid());
    if (written <= 0 || (size_t)written >= sizeof(tmp_path)) {
        return false;
    }

    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, mode);
    if (fd < 0) return false;

    size_t off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            close(fd);
            unlink(tmp_path);
            return false;
        }
        off += (size_t)w;
    }
    (void)fchmod(fd, mode);
    if (close(fd) != 0) {
        unlink(tmp_path);
        return false;
    }
    if (rename(tmp_path, path) != 0) {
        unlink(tmp_path);
        return false;
    }
    return true;
}

bool kaze_config_save(const char *path, const kaze_config_t *cfg, double min_pct) {
    if (!path || !cfg) return false;
    kaze_config_t clean = *cfg;
    kaze_config_normalise(&clean, min_pct);

    char buf[KAZE_MAX_CONFIG_BYTES];
    int pos = snprintf(buf, sizeof(buf),
        "# kaze fan curve configuration\n"
        "mode=%s\n"
        "show_temp=%d\n",
        (clean.mode == KAZE_MODE_AUTO) ? "auto" : "curve",
        clean.show_temp_in_bar ? 1 : 0);
    if (pos <= 0) return false;

    for (int i = 0; i < clean.count; i++) {
        int n = snprintf(buf + pos, sizeof(buf) - (size_t)pos,
            "point=%.1f,%.1f\n", clean.pts[i].temp_c, clean.pts[i].pct);
        if (n <= 0 || (size_t)(pos + n) >= sizeof(buf)) return false;
        pos += n;
    }
    return write_atomic_file(path, buf, (size_t)pos, 0644);
}

bool kaze_state_write(const char *path, const kaze_state_t *st) {
    if (!path || !st) return false;
    char buf[512];
    int n = snprintf(buf, sizeof(buf),
        "ts=%lld\n"
        "mode=%s\n"
        "cpu=%.1f\n"
        "gpu=%.1f\n"
        "hot=%.1f\n"
        "smooth=%.1f\n"
        "sensor=%.7s\n"
        "rpm=%.0f\n"
        "min_rpm=%.0f\n"
        "max_rpm=%.0f\n"
        "target_rpm=%.0f\n"
        "pct=%d\n"
        "target_pct=%d\n"
        "smc_mode=%d\n"
        "clashes=%u\n"
        "failsafe=%d\n",
        (long long)st->timestamp_s,
        (st->mode == KAZE_MODE_AUTO) ? "auto" : "curve",
        st->cpu_max_c,
        st->gpu_max_c,
        st->hot_c,
        st->smooth_c,
        st->hot_sensor[0] ? st->hot_sensor : "-",
        st->fan_rpm,
        st->fan_min_rpm,
        st->fan_max_rpm,
        st->target_rpm,
        st->fan_pct,
        st->target_pct,
        st->smc_mode,
        st->clash_reasserts,
        st->failsafe_active ? 1 : 0);
    if (n <= 0 || (size_t)n >= sizeof(buf)) return false;
    return write_atomic_file(path, buf, (size_t)n, 0644);
}

bool kaze_state_read(const char *path, kaze_state_t *st) {
    if (!path || !st) return false;
    int fd = open(path, O_RDONLY | O_NOFOLLOW);
    if (fd < 0) return false;

    char buf[1024];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return false;
    buf[n] = '\0';

    kaze_state_t out;
    memset(&out, 0, sizeof(out));
    out.smc_mode = -1;
    out.hot_sensor[0] = '-';

    bool has_ts = false;
    char *line = buf;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';

        if (strncmp(line, "ts=", 3) == 0) {
            out.timestamp_s = (int64_t)strtoll(line + 3, NULL, 10);
            has_ts = true;
        } else if (strncmp(line, "mode=", 5) == 0) {
            out.mode = (strncmp(line + 5, "auto", 4) == 0) ? KAZE_MODE_AUTO : KAZE_MODE_CURVE;
        } else if (strncmp(line, "cpu=", 4) == 0) {
            out.cpu_max_c = strtod(line + 4, NULL);
        } else if (strncmp(line, "gpu=", 4) == 0) {
            out.gpu_max_c = strtod(line + 4, NULL);
        } else if (strncmp(line, "hot=", 4) == 0) {
            out.hot_c = strtod(line + 4, NULL);
        } else if (strncmp(line, "smooth=", 7) == 0) {
            out.smooth_c = strtod(line + 7, NULL);
        } else if (strncmp(line, "sensor=", 7) == 0) {
            snprintf(out.hot_sensor, sizeof(out.hot_sensor), "%s", line + 7);
        } else if (strncmp(line, "rpm=", 4) == 0) {
            out.fan_rpm = strtod(line + 4, NULL);
        } else if (strncmp(line, "min_rpm=", 8) == 0) {
            out.fan_min_rpm = strtod(line + 8, NULL);
        } else if (strncmp(line, "max_rpm=", 8) == 0) {
            out.fan_max_rpm = strtod(line + 8, NULL);
        } else if (strncmp(line, "target_rpm=", 11) == 0) {
            out.target_rpm = strtod(line + 11, NULL);
        } else if (strncmp(line, "pct=", 4) == 0) {
            out.fan_pct = (int)strtol(line + 4, NULL, 10);
        } else if (strncmp(line, "target_pct=", 11) == 0) {
            out.target_pct = (int)strtol(line + 11, NULL, 10);
        } else if (strncmp(line, "smc_mode=", 9) == 0) {
            out.smc_mode = (int)strtol(line + 9, NULL, 10);
        } else if (strncmp(line, "clashes=", 8) == 0) {
            out.clash_reasserts = (uint32_t)strtoul(line + 8, NULL, 10);
        } else if (strncmp(line, "failsafe=", 9) == 0) {
            out.failsafe_active = (strtol(line + 9, NULL, 10) != 0);
        }
        line = nl ? (nl + 1) : NULL;
    }

    if (!has_ts) return false;
    *st = out;
    return true;
}
