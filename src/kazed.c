// src/kazed.c
// Boot daemon for kaze: polls AppleSMC CPU/GPU core temps and drives the smooth PCHIP fan curve.

#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _POSIX_C_SOURCE 200809L
#endif

#include "kaze_common.h"
#include "kaze_curve.h"
#include "kaze_smc.h"

#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_reload = 0;

static void on_stop_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static void on_hup_signal(int sig) {
    (void)sig;
    g_reload = 1;
}

static double monotonic_s(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static void sleep_ms(int ms) {
    struct timespec req;
    req.tv_sec = ms / 1000;
    req.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&req, &req) == -1 && errno == EINTR && !g_stop && !g_reload) {
        // Resume remaining sleep unless signalled to stop or reload.
    }
}

static void print_usage(const char *prog) {
    fprintf(stderr,
        "kazed %s — minimal Apple Silicon fan daemon\n"
        "Usage: %s [options]\n"
        "  --once            Read SMC sensors and fan once, print status, and exit\n"
        "  --dry-run         Run control loop without writing SMC keys\n"
        "  --restore-auto    Return fan 0 to macOS Automatic mode (F0Md=0) and exit\n"
        "  --config <path>   Override config path (default: %s)\n"
        "  --state <path>    Override state path  (default: %s)\n",
        KAZE_VERSION, prog, KAZE_CONFIG_PATH, KAZE_STATE_PATH);
}

static bool config_file_changed(const char *path, time_t *last_mtime, ino_t *last_ino) {
    struct stat st;
    if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return false;
    }
    if (st.st_mtime != *last_mtime || st.st_ino != *last_ino) {
        *last_mtime = st.st_mtime;
        *last_ino = st.st_ino;
        return true;
    }
    return false;
}

int main(int argc, char **argv) {
    bool opt_once = false;
    bool opt_dry_run = false;
    bool opt_restore_auto = false;
    const char *config_path = KAZE_CONFIG_PATH;
    const char *state_path = KAZE_STATE_PATH;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--once") == 0) {
            opt_once = true;
        } else if (strcmp(argv[i], "--dry-run") == 0) {
            opt_dry_run = true;
        } else if (strcmp(argv[i], "--restore-auto") == 0) {
            opt_restore_auto = true;
        } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
            config_path = argv[++i];
        } else if (strcmp(argv[i], "--state") == 0 && i + 1 < argc) {
            state_path = argv[++i];
        } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "kazed: unknown option: %s\n", argv[i]);
            print_usage(argv[0]);
            return 2;
        }
    }

    kaze_smc_t smc;
    if (!kaze_smc_open(&smc)) {
        fprintf(stderr, "kazed: failed to open AppleSMC\n");
        return 1;
    }

    if (opt_restore_auto) {
        bool ok = kaze_smc_set_fan_auto(&smc);
        kaze_smc_close(&smc);
        if (!ok) {
            fprintf(stderr, "kazed: failed to restore Automatic fan mode (root required)\n");
            return 1;
        }
        fprintf(stderr, "kazed: restored fan 0 to macOS Automatic mode (F0Md=0)\n");
        return 0;
    }

    double min_pct = kaze_min_pct_for_fan(smc.fan_min_rpm, smc.fan_max_rpm);
    kaze_config_t cfg;
    if (!kaze_config_load(config_path, &cfg, min_pct)) {
        kaze_config_preset(&cfg, KAZE_PRESET_EARLY);
        kaze_config_normalise(&cfg, min_pct);
    }

    if (opt_once) {
        kaze_temps_t temps;
        kaze_fan_t fan;
        bool t_ok = kaze_smc_read_temps(&smc, &temps);
        bool f_ok = kaze_smc_read_fan(&smc, &fan);
        if (!t_ok || !f_ok) {
            fprintf(stderr, "kazed: failed to read SMC telemetry (temps=%d fan=%d)\n", t_ok, f_ok);
            kaze_smc_close(&smc);
            return 1;
        }
        double pct = kaze_apply_safety_floor(kaze_curve_eval(&cfg, temps.hot_c, min_pct), temps.hot_c);
        double target_rpm = kaze_pct_to_rpm(pct, fan.min_rpm, fan.max_rpm);
        printf("sensors=%d cpu=%.1fC gpu=%.1fC hot=%.1fC(%s) fan=%.0frpm(%d%%) range=%.0f..%.0f smc_mode=%d curve_target=%.0frpm(%.0f%%)\n",
            smc.sensor_count,
            temps.cpu_max_c,
            temps.gpu_max_c,
            temps.hot_c,
            temps.hot_sensor,
            fan.actual_rpm,
            kaze_rpm_to_pct(fan.actual_rpm, fan.max_rpm),
            fan.min_rpm,
            fan.max_rpm,
            fan.mode,
            target_rpm,
            pct);
        kaze_smc_close(&smc);
        return 0;
    }

    if (smc.fan_count < 1 || smc.fan_max_rpm <= 0.0) {
        fprintf(stderr, "kazed: no controllable fan found (FNum=%d)\n", smc.fan_count);
        kaze_smc_close(&smc);
        return 1;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_stop_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGQUIT, &sa, NULL);

    struct sigaction sa_hup;
    memset(&sa_hup, 0, sizeof(sa_hup));
    sa_hup.sa_handler = on_hup_signal;
    sigaction(SIGHUP, &sa_hup, NULL);

    fprintf(stderr,
        "kazed %s started (sensors=%d, fan=%.0f..%.0f rpm, mode=%s%s)\n",
        KAZE_VERSION,
        smc.sensor_count,
        smc.fan_min_rpm,
        smc.fan_max_rpm,
        cfg.mode == KAZE_MODE_AUTO ? "auto" : "curve",
        opt_dry_run ? ", dry-run" : "");
    fflush(stderr);

    time_t last_mtime = 0;
    ino_t last_ino = 0;
    (void)config_file_changed(config_path, &last_mtime, &last_ino);

    kaze_smoother_t smoother;
    memset(&smoother, 0, sizeof(smoother));

    bool we_own_fan = false;
    bool gliding = false;
    double applied_rpm = -1.0;
    double last_written_rpm = -1.0;
    int sensor_errors = 0;
    uint32_t clash_reasserts = 0;
    double last_tick_s = monotonic_s();

    while (!g_stop) {
        bool config_reloaded = false;
        if (g_reload || config_file_changed(config_path, &last_mtime, &last_ino)) {
            g_reload = 0;
            kaze_config_t next_cfg;
            if (kaze_config_load(config_path, &next_cfg, min_pct)) {
                cfg = next_cfg;
                config_reloaded = true;
                fprintf(stderr, "kazed: reloaded config (mode=%s, points=%d)\n",
                    cfg.mode == KAZE_MODE_AUTO ? "auto" : "curve", cfg.count);
                fflush(stderr);
            }
        }

        double now_s = monotonic_s();
        double dt_s = now_s - last_tick_s;
        if (dt_s <= 0.0 || dt_s > 30.0) {
            dt_s = (double)KAZE_POLL_INTERVAL_MS / 1000.0;
        }
        last_tick_s = now_s;

        kaze_temps_t temps;
        kaze_fan_t fan;
        bool t_ok = kaze_smc_read_temps(&smc, &temps);
        bool f_ok = kaze_smc_read_fan(&smc, &fan);

        bool failsafe_active = false;
        double smooth_c = smoother.initialised ? smoother.held_c : 0.0;
        double target_rpm = f_ok ? fan.target_rpm : smc.fan_min_rpm;
        int target_pct = kaze_rpm_to_pct(target_rpm, smc.fan_max_rpm);

        if (!t_ok) {
            sensor_errors++;
            if (sensor_errors >= KAZE_MAX_SENSOR_ERRORS) {
                failsafe_active = true;
                if (we_own_fan && !opt_dry_run) {
                    (void)kaze_smc_set_fan_auto(&smc);
                    we_own_fan = false;
                    gliding = false;
                    applied_rpm = -1.0;
                    last_written_rpm = -1.0;
                    fprintf(stderr, "kazed: sensor read failed %d times — handed fan back to Automatic\n",
                        sensor_errors);
                    fflush(stderr);
                }
            }
        } else {
            sensor_errors = 0;
            smooth_c = kaze_smoother_step(&smoother, temps.hot_c, dt_s);

            if (config_reloaded) {
                // Release downward hold when the user edits the curve so feedback feels direct.
                smoother.held_c = smoother.smooth_c;
                smooth_c = smoother.held_c;
            }

            if (cfg.mode == KAZE_MODE_AUTO) {
                if ((we_own_fan || config_reloaded) && !opt_dry_run) {
                    if (kaze_smc_set_fan_auto(&smc)) {
                        we_own_fan = false;
                        gliding = false;
                        applied_rpm = -1.0;
                        last_written_rpm = -1.0;
                    }
                } else {
                    we_own_fan = false;
                    gliding = false;
                    applied_rpm = -1.0;
                    last_written_rpm = -1.0;
                }
                if (f_ok) {
                    target_rpm = fan.target_rpm;
                    target_pct = kaze_rpm_to_pct(fan.target_rpm, smc.fan_max_rpm);
                }
            } else {
                double curve_pct = kaze_curve_eval(&cfg, smooth_c, min_pct);
                double final_pct = kaze_apply_safety_floor(curve_pct, temps.hot_c);
                bool emergency = (smoother.emergency_streak >= KAZE_EMERGENCY_TICKS);
                if (final_pct > curve_pct + 0.1) {
                    failsafe_active = true;
                    emergency = true;
                }
                double desired_rpm = kaze_pct_to_rpm(final_pct, smc.fan_min_rpm, smc.fan_max_rpm);

                if (applied_rpm < 0.0) {
                    // Start smoothly from the fan's current speed rather than jumping.
                    applied_rpm = f_ok ? fan.actual_rpm : smc.fan_min_rpm;
                    if (applied_rpm < smc.fan_min_rpm) applied_rpm = smc.fan_min_rpm;
                    if (applied_rpm > smc.fan_max_rpm) applied_rpm = smc.fan_max_rpm;
                }

                bool hit_ceiling = (final_pct >= 99.5) && (applied_rpm < smc.fan_max_rpm - 5.0);
                bool hit_floor   = (final_pct <= min_pct + 0.5) && (applied_rpm > smc.fan_min_rpm + 5.0);
                if (config_reloaded || emergency || hit_ceiling || hit_floor ||
                    fabs(desired_rpm - applied_rpm) >= KAZE_RPM_DEADBAND) {
                    gliding = true;
                }

                if (gliding) {
                    applied_rpm = kaze_rpm_glide(
                        applied_rpm, desired_rpm, dt_s, emergency,
                        smc.fan_min_rpm, smc.fan_max_rpm
                    );
                    if (fabs(desired_rpm - applied_rpm) <= 15.0) {
                        applied_rpm = desired_rpm;
                        gliding = false;
                    }
                }

                target_rpm = applied_rpm;
                target_pct = kaze_rpm_to_pct(desired_rpm, smc.fan_max_rpm);

                bool external_reset = !opt_dry_run && we_own_fan && f_ok && (fan.mode == 0);
                if (external_reset) {
                    clash_reasserts++;
                    if (clash_reasserts <= 5 || (clash_reasserts % 20) == 0) {
                        fprintf(stderr,
                            "kazed: external process reset F0Md=0 (count=%u) — re-asserting curve\n",
                            clash_reasserts);
                        fflush(stderr);
                    }
                }

                bool at_endpoint = (applied_rpm >= smc.fan_max_rpm - 1.0 && last_written_rpm < smc.fan_max_rpm - 1.0) ||
                                   (applied_rpm <= smc.fan_min_rpm + 1.0 && last_written_rpm > smc.fan_min_rpm + 1.0);
                bool need_write  = !we_own_fan || external_reset || config_reloaded ||
                                   at_endpoint || fabs(applied_rpm - last_written_rpm) >= 25.0;

                if (need_write) {
                    if (opt_dry_run) {
                        fprintf(stderr,
                            "kazed [dry-run]: cpu=%.1fC gpu=%.1fC hot=%.1fC(%s) smooth=%.1fC -> glide=%.0f desired=%.0f (%d%%)\n",
                            temps.cpu_max_c, temps.gpu_max_c, temps.hot_c, temps.hot_sensor,
                            smooth_c, applied_rpm, desired_rpm, target_pct);
                        fflush(stderr);
                        we_own_fan = true;
                        last_written_rpm = applied_rpm;
                    } else if (kaze_smc_set_fan_manual(&smc, applied_rpm)) {
                        we_own_fan = true;
                        last_written_rpm = applied_rpm;
                        if (f_ok) fan.mode = 1;
                    } else {
                        fprintf(stderr, "kazed: SMC write failed (is kazed running as root?)\n");
                        fflush(stderr);
                    }
                }
            }
        }

        kaze_state_t st;
        memset(&st, 0, sizeof(st));
        st.timestamp_s = (int64_t)time(NULL);
        st.mode = cfg.mode;
        st.cpu_max_c = t_ok ? temps.cpu_max_c : 0.0;
        st.gpu_max_c = t_ok ? temps.gpu_max_c : 0.0;
        st.hot_c = t_ok ? temps.hot_c : 0.0;
        st.smooth_c = smooth_c;
        snprintf(st.hot_sensor, sizeof(st.hot_sensor), "%s", t_ok ? temps.hot_sensor : "-");
        st.fan_rpm = f_ok ? fan.actual_rpm : 0.0;
        st.fan_min_rpm = smc.fan_min_rpm;
        st.fan_max_rpm = smc.fan_max_rpm;
        st.target_rpm = target_rpm;
        st.fan_pct = f_ok ? kaze_rpm_to_pct(fan.actual_rpm, smc.fan_max_rpm) : 0;
        st.target_pct = target_pct;
        st.smc_mode = f_ok ? fan.mode : -1;
        st.clash_reasserts = clash_reasserts;
        st.failsafe_active = failsafe_active;

        (void)kaze_state_write(state_path, &st);

        sleep_ms(KAZE_POLL_INTERVAL_MS);
    }

    if (we_own_fan && !opt_dry_run) {
        if (kaze_smc_set_fan_auto(&smc)) {
            fprintf(stderr, "kazed: shutting down — restored fan 0 to macOS Automatic mode\n");
        } else {
            fprintf(stderr, "kazed: shutting down — warning: failed to restore Automatic mode\n");
        }
        fflush(stderr);
    }

    (void)unlink(state_path);
    kaze_smc_close(&smc);
    return 0;
}
