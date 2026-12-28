#!/usr/bin/env bash
# scripts/clash_test.sh — Verify kazed + Stats.app coexistence without fighting over F0Md.
set -euo pipefail

STATE="/var/run/kaze.state"

if [[ ! -f "${STATE}" ]]; then
    echo "kazed is not running (${STATE} missing). Run: sudo ./scripts/install.sh" >&2
    exit 1
fi

read_field() {
    awk -F= -v k="$1" '$1 == k { print $2; exit }' "${STATE}"
}

echo "==> Initial state:"
cat "${STATE}"

STATS_PID="$(pgrep -x Stats || true)"
if [[ -n "${STATS_PID}" ]]; then
    echo "==> Stats.app is running (PID ${STATS_PID}). Watching for 15s (past Stats' 10s poll)..."
else
    echo "==> Stats.app is not running. Watching kazed stability for 15s..."
fi

START_CLASHES="$(read_field clashes)"
for i in 1 2 3 4 5; do
    sleep 3
    printf "  [+%2ds] hot=%sC cpu=%sC gpu=%sC rpm=%s(%s%%) target=%s(%s%%) smc_mode=%s clashes=%s\n" \
        "$((i * 3))" \
        "$(read_field hot)" \
        "$(read_field cpu)" \
        "$(read_field gpu)" \
        "$(read_field rpm)" \
        "$(read_field pct)" \
        "$(read_field target_rpm)" \
        "$(read_field target_pct)" \
        "$(read_field smc_mode)" \
        "$(read_field clashes)"
done

END_CLASHES="$(read_field clashes)"
DELTA="$((END_CLASHES - START_CLASHES))"

echo ""
if [[ "${DELTA}" -eq 0 ]]; then
    echo "PASS: Zero F0Md clashes during steady-state polling."
else
    echo "NOTE: Detected ${DELTA} external F0Md reset(s) — kazed re-asserted curve automatically."
    echo "      If Stats.app is fighting F0Md, disable Fan Control in Stats -> Sensors -> Fans."
fi

if [[ "${1:-}" == "--restart-stats" ]] && [[ -n "${STATS_PID}" ]]; then
    echo ""
    echo "==> Restarting Stats.app to check boot-order coexistence..."
    killall Stats 2>/dev/null || true
    sleep 1
    open -a Stats
    sleep 6
    AFTER_CLASHES="$(read_field clashes)"
    BOOT_DELTA="$((AFTER_CLASHES - END_CLASHES))"
    printf "  [post-restart] rpm=%s(%s%%) target=%s(%s%%) smc_mode=%s clashes=%s (+%d)\n" \
        "$(read_field rpm)" "$(read_field pct)" "$(read_field target_rpm)" \
        "$(read_field target_pct)" "$(read_field smc_mode)" "${AFTER_CLASHES}" "${BOOT_DELTA}"
    if [[ "${BOOT_DELTA}" -eq 0 ]]; then
        echo "PASS: Stats.app restart did not reset F0Md."
    else
        echo "NOTE: Stats.app reset F0Md on launch (+${BOOT_DELTA}); kazed immediately re-asserted."
        echo "      For zero boot-time handoff, turn off Fan Control inside Stats.app (keep temps on)."
    fi
fi
