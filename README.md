# kaze (風)

A tiny, zen, pure-C macOS menu bar fan controller and core temperature monitor built for Apple Silicon (tested on M4 Mac mini).

**Goal:** keep max CPU/GPU core temperatures calmly below **80 °C** during heavy workloads, with minimal disk footprint (~150 KB total), zero third-party dependencies, and practically 0% idle CPU.

## Highlights

- **Tiny native footprint:** `kazed` boot daemon (~52 KB) + `Kaze.app` menu bar UI (~100 KB), compiled straight with `clang` against macOS IOKit and Cocoa.
- **True core temperatures:** reads AppleSMC P-core (`Tp*`), E-core (`Te*`), cluster (`TC*`), and GPU (`Tg*`) sensors directly — catching real core spikes that lagging PMU sensors miss.
- **Smooth early-kick-in curve:** Fritsch–Carlson monotone cubic Hermite spline (PCHIP) — $C^1$-smooth with zero overshoot. Default **Early** curve ramps proactively from 42 °C (20%) to 80 °C (100%).
- **Calm acoustics:** 5-second rolling temperature average, asymmetric EMA (8 s rise / 22 s exhale), 2 °C downward hysteresis, 120 RPM deadband, and an ease-out RPM slew limiter (+180 / −90 RPM/s) so brief core bursts never rev the fan and real ramps glide silently.
- **Zen menu bar readout:** clean tabular `20%` (percentage of max RPM, matching Stats.app), with a one-click **`Show °C`** toggle (`62°C 20%`) when you want `kaze` completely standalone.
- **Editable ramp graph:** click the menu bar readout to drag control points live, double-click to add a point, right-click to remove one, or switch between **Early / Quiet / Cool** presets and **Curve / Auto** mode.
- **Boot protection & failsafes:** `kazed` starts at Mac boot (`LaunchDaemon`), enforces a hard thermal safety floor above 88 °C even if the curve is edited low, hands control back to macOS Automatic (`F0Md = 0`) on sensor fault, clean shutdown, or uninstall, and detects external `F0Md` resets (e.g. if another fan app clashes).

## Build & Test (No Root Required)

```sh
make all test size
```

Inspect live SMC sensors and fan state without modifying anything:

```sh
./build/kazed --once
./build/kazed --dry-run
```

## Install (Starts on Mac Boot)

```sh
sudo ./scripts/install.sh
```

This installs:
- `/usr/local/libexec/kaze/kazed` + `/Library/LaunchDaemons/com.73v3.kazed.plist` (root daemon, runs at boot)
- `/Applications/Kaze.app` + `~/Library/LaunchAgents/com.73v3.kaze.plist` (menu bar UI, runs at login)
- `/Library/Application Support/kaze/curve.conf` (editable plain-text config owned by your user)

## Testing Coexistence with Stats.app

```sh
./scripts/clash_test.sh
./scripts/clash_test.sh --restart-stats
```

`kazed` monitors `F0Md` on every tick and logs/counts any external reset in `/var/run/kaze.state` (`clashes=`). If Stats.app is left in Automatic mode and resets `F0Md` on startup, `kazed` re-asserts your curve immediately — or you can turn off Fan Control inside Stats.app (or turn on **Show °C** in `kaze` to run completely standalone).

## Uninstall

```sh
sudo ./scripts/uninstall.sh
```

Cleanly unloads both services and explicitly restores `F0Md = 0` (macOS Automatic fan control).

## Default Curve (`Early`)

| Core Max | Target | M4 Mac mini RPM |
|---:|---:|---:|
| 45 °C | 20% | 1,000 RPM (silent floor) |
| 55 °C | 28% | 1,372 RPM (whisper early kick-in) |
| 65 °C | 44% | 2,156 RPM |
| 73 °C | 72% | 3,528 RPM |
| 80 °C | 100% | 4,900 RPM |

## Licence

MIT
