#!/usr/bin/env bash
# scripts/uninstall.sh — Stop kaze, restore macOS Automatic fan control (F0Md=0), and remove files.
set -euo pipefail

if [[ "${EUID}" -ne 0 ]]; then
    echo "Please run with sudo: sudo ./scripts/uninstall.sh" >&2
    exit 1
fi

TARGET_USER="${SUDO_USER:-$(stat -f '%Su' /dev/console)}"
TARGET_UID="$(id -u "${TARGET_USER}")"
USER_HOME="$(dscl . -read "/Users/${TARGET_USER}" NFSHomeDirectory | awk '{print $2}')"

DAEMON_BIN="/usr/local/libexec/kaze/kazed"
DAEMON_PLIST="/Library/LaunchDaemons/com.73v3.kazed.plist"
AGENT_PLIST="${USER_HOME}/Library/LaunchAgents/com.73v3.kaze.plist"

echo "==> Stopping Kaze menu bar app..."
launchctl bootout "gui/${TARGET_UID}/com.73v3.kaze" 2>/dev/null || true
pkill -x kaze 2>/dev/null || true
rm -f "${AGENT_PLIST}"

echo "==> Stopping kazed daemon..."
launchctl bootout system/com.73v3.kazed 2>/dev/null || true
rm -f "${DAEMON_PLIST}"

if [[ -x "${DAEMON_BIN}" ]]; then
    echo "==> Explicitly restoring macOS Automatic fan mode (F0Md=0)..."
    "${DAEMON_BIN}" --restore-auto || true
fi

rm -rf /usr/local/libexec/kaze /Applications/Kaze.app /var/run/kaze.state

echo "==> Uninstalled cleanly. (Config kept at '/Library/Application Support/kaze/curve.conf'.)"
