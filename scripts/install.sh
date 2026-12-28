#!/usr/bin/env bash
# scripts/install.sh — Build and install kazed (boot LaunchDaemon) + Kaze.app (login LaunchAgent).
set -euo pipefail

if [[ "${EUID}" -ne 0 ]]; then
    echo "Please run with sudo: sudo ./scripts/install.sh" >&2
    exit 1
fi

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TARGET_USER="${SUDO_USER:-$(stat -f '%Su' /dev/console)}"
TARGET_UID="$(id -u "${TARGET_USER}")"
TARGET_GID="$(id -g "${TARGET_USER}")"
USER_HOME="$(dscl . -read "/Users/${TARGET_USER}" NFSHomeDirectory | awk '{print $2}')"

DAEMON_DIR="/usr/local/libexec/kaze"
DAEMON_BIN="${DAEMON_DIR}/kazed"
DAEMON_PLIST="/Library/LaunchDaemons/com.73v3.kazed.plist"
APP_DST="/Applications/Kaze.app"
AGENT_DIR="${USER_HOME}/Library/LaunchAgents"
AGENT_PLIST="${AGENT_DIR}/com.73v3.kaze.plist"
CONF_DIR="/Library/Application Support/kaze"
CONF_FILE="${CONF_DIR}/curve.conf"

echo "==> Building kaze (as ${TARGET_USER})..."
sudo -u "${TARGET_USER}" make -C "${REPO_DIR}" clean all test

echo "==> Installing kazed daemon -> ${DAEMON_BIN}"
mkdir -p "${DAEMON_DIR}"
install -m 0755 -o root -g wheel "${REPO_DIR}/build/kazed" "${DAEMON_BIN}"

echo "==> Installing Kaze.app -> ${APP_DST}"
pkill -x kaze 2>/dev/null || true
rm -rf "${APP_DST}"
cp -R "${REPO_DIR}/build/Kaze.app" "${APP_DST}"
chown -R "${TARGET_USER}:staff" "${APP_DST}"

echo "==> Preparing config directory -> ${CONF_DIR}"
mkdir -p "${CONF_DIR}"
chown "${TARGET_USER}:${TARGET_GID}" "${CONF_DIR}"
chmod 0755 "${CONF_DIR}"
if [[ ! -f "${CONF_FILE}" ]]; then
    cat > "${CONF_FILE}" <<'EOF'
# kaze fan curve configuration
mode=curve
show_temp=0
point=42.0,20.0
point=52.0,32.0
point=62.0,50.0
point=72.0,76.0
point=80.0,100.0
EOF
    chown "${TARGET_USER}:${TARGET_GID}" "${CONF_FILE}"
    chmod 0644 "${CONF_FILE}"
fi

echo "==> Installing LaunchDaemon -> ${DAEMON_PLIST}"
launchctl bootout system/com.73v3.kazed 2>/dev/null || true
install -m 0644 -o root -g wheel "${REPO_DIR}/launch/com.73v3.kazed.plist" "${DAEMON_PLIST}"
launchctl bootstrap system "${DAEMON_PLIST}"
launchctl kickstart -k system/com.73v3.kazed

echo "==> Installing LaunchAgent -> ${AGENT_PLIST}"
mkdir -p "${AGENT_DIR}"
chown "${TARGET_USER}:${TARGET_GID}" "${AGENT_DIR}"
launchctl bootout "gui/${TARGET_UID}/com.73v3.kaze" 2>/dev/null || true
install -m 0644 -o "${TARGET_USER}" -g "${TARGET_GID}" "${REPO_DIR}/launch/com.73v3.kaze.plist" "${AGENT_PLIST}"
launchctl bootstrap "gui/${TARGET_UID}" "${AGENT_PLIST}" || true
launchctl kickstart -k "gui/${TARGET_UID}/com.73v3.kaze" || true

sleep 2
echo "==> Live status:"
if [[ -f /var/run/kaze.state ]]; then
    cat /var/run/kaze.state
else
    echo "Warning: /var/run/kaze.state not created yet; check /var/log/kazed.log"
fi
echo "==> Installed cleanly. Click the fan % in your menu bar to edit the curve."
