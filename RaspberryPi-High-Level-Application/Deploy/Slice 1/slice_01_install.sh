#!/usr/bin/env bash
# SARE Smart Cart — Slice 01 Install Script
# Provisions Headless 64-bit Raspberry Pi OS Lite (no Desktop GUI) + Base Tools.
# Idempotent: safe to re-run multiple times on Raspberry Pi 5 (sare@sare.local).

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CONFIG_SNIPPET="${SCRIPT_DIR}/config_sare.txt"
REQ_FILE="${SCRIPT_DIR}/requirements-base.txt"

TARGET_USER="${SUDO_USER:-${USER:-sare}}"
SARE_ROOT="/opt/sare"
VENV_DIR="${SARE_ROOT}/venv"

BLOCK_BEGIN="# BEGIN SARE SLICE 01"
BLOCK_END="# END SARE SLICE 01"

log()  { printf '\033[1;34m[SLICE-01]\033[0m %s\n' "$*"; }
ok()   { printf '\033[1;32m[OK]\033[0m       %s\n' "$*"; }
warn() { printf '\033[1;33m[WARN]\033[0m     %s\n' "$*"; }
fail() { printf '\033[1;31m[ERROR]\033[0m    %s\n' "$*" >&2; exit 1; }

on_err() {
    local line="$1"
    fail "Install aborted unexpectedly at line ${line}."
}
trap 'on_err $LINENO' ERR

as_root() {
    if [[ "${EUID}" -eq 0 ]]; then
        "$@"
    else
        sudo "$@"
    fi
}

# 1. Sanity Checks (Architecture, Board Model, User, Input Files)
log "Step 1/8: Running platform sanity checks..."
ARCH="$(uname -m)"
[[ "${ARCH}" == "aarch64" ]] || fail "Expected aarch64 (64-bit OS), found '${ARCH}'."

MODEL=""
if [[ -r /proc/device-tree/model ]]; then
    MODEL="$(tr -d '\0' < /proc/device-tree/model)"
fi
[[ "${MODEL}" == *"Raspberry Pi 5"* ]] || fail "Expected Raspberry Pi 5, found '${MODEL:-unknown}'."

id "${TARGET_USER}" >/dev/null 2>&1 || fail "User '${TARGET_USER}' does not exist."
[[ -f "${CONFIG_SNIPPET}" ]] || fail "Missing ${CONFIG_SNIPPET}"
[[ -f "${REQ_FILE}" ]] || fail "Missing ${REQ_FILE}"
ok "Detected '${MODEL}' (${ARCH}), target user '${TARGET_USER}'."

# 2. Enforce Headless Boot Target (Never Graphical Desktop)
log "Step 2/8: Enforcing headless systemd boot target (multi-user.target)..."
if [[ "$(systemctl get-default)" != "multi-user.target" ]]; then
    as_root systemctl set-default multi-user.target
fi
for dm in lightdm gdm3 sddm lxsession raspberrypi-ui-mods; do
    if dpkg-query -W -f='${Status}' "${dm}" 2>/dev/null | grep -q "install ok installed"; then
        fail "Desktop component '${dm}' is installed! Use Raspberry Pi OS Lite (no GUI)."
    fi
done
ok "Headless multi-user.target confirmed with zero desktop GUI packages."

# 3. APT Update & Full System Upgrade
log "Step 3/8: Updating APT package index and upgrading base OS..."
export DEBIAN_FRONTEND=noninteractive
as_root apt-get update -y
as_root apt-get full-upgrade -y \
    -o Dpkg::Options::="--force-confdef" \
    -o Dpkg::Options::="--force-confold"
ok "System packages updated."

# 4. Install Headless System Tools & Runtime Dependencies
log "Step 4/8: Installing base tools, web proxy, MQTT, SQLite, and CSI camera libraries..."
APT_PKGS=(
    git
    curl
    ca-certificates
    build-essential
    pkg-config
    tmux
    htop
    usbutils
    v4l-utils
    i2c-tools
    picocom
    sqlite3
    mosquitto
    mosquitto-clients
    nginx
    python3
    python3-venv
    python3-pip
    python3-dev
    python3-full
    python3-picamera2
    python3-libcamera
    libopenblas0
)

has_apt_candidate() {
    apt-cache show "$1" 2>/dev/null | grep -q '^Package:'
}

if has_apt_candidate libatlas-base-dev; then
    APT_PKGS+=(libatlas-base-dev)
fi

# Prefer headless rpicam-apps-lite to avoid pulling X11/Qt GUI deps.
if has_apt_candidate rpicam-apps-lite; then
    APT_PKGS+=(rpicam-apps-lite)
elif has_apt_candidate rpicam-apps; then
    APT_PKGS+=(rpicam-apps)
else
    fail "Neither rpicam-apps-lite nor rpicam-apps is available in APT."
fi

# vcgencmd lives in raspi-utils-core / raspi-utils on Bookworm/Trixie, libraspberrypi-bin on older releases.
if has_apt_candidate raspi-utils-core; then
    APT_PKGS+=(raspi-utils-core)
elif has_apt_candidate raspi-utils; then
    APT_PKGS+=(raspi-utils)
elif has_apt_candidate libraspberrypi-bin; then
    APT_PKGS+=(libraspberrypi-bin)
else
    warn "No raspi-utils/libraspberrypi-bin package found; checking if vcgencmd already exists."
fi

as_root apt-get install -y --no-install-recommends \
    -o Dpkg::Options::="--force-confdef" \
    -o Dpkg::Options::="--force-confold" \
    "${APT_PKGS[@]}"

# Verify no desktop display manager was pulled in transitively.
for dm in lightdm gdm3 sddm lxsession; do
    if dpkg-query -W -f='${Status}' "${dm}" 2>/dev/null | grep -q "install ok installed"; then
        fail "Unexpected GUI display manager '${dm}' got pulled in!"
    fi
done
ok "Base APT packages installed cleanly without Desktop GUI."

# 5. Create /opt/sare Directory Layout & Python Virtual Environment
log "Step 5/8: Provisioning ${SARE_ROOT} layout and Python venv..."
as_root mkdir -p \
    "${SARE_ROOT}/config" \
    "${SARE_ROOT}/data" \
    "${SARE_ROOT}/logs" \
    "${SARE_ROOT}/models" \
    "${SARE_ROOT}/web" \
    "${SARE_ROOT}/src" \
    "${SARE_ROOT}/scripts" \
    "${SARE_ROOT}/tmp"

as_root chown -R "${TARGET_USER}:${TARGET_USER}" "${SARE_ROOT}"

as_target_user() {
    if [[ "${EUID}" -eq 0 ]]; then
        sudo -u "${TARGET_USER}" -- "$@"
    else
        "$@"
    fi
}

if [[ ! -x "${VENV_DIR}/bin/python" ]]; then
    as_target_user python3 -m venv --system-site-packages "${VENV_DIR}"
fi

log "Installing Python dependencies inside ${VENV_DIR}..."
as_target_user "${VENV_DIR}/bin/pip" install --upgrade pip setuptools wheel
as_target_user "${VENV_DIR}/bin/pip" install --prefer-binary -r "${REQ_FILE}"

as_root cp -f "${CONFIG_SNIPPET}" "${SARE_ROOT}/config/config_sare.txt"
as_root cp -f "${REQ_FILE}" "${SARE_ROOT}/config/requirements-base.txt"
as_root chown -R "${TARGET_USER}:${TARGET_USER}" "${SARE_ROOT}"
ok "Python venv and base dependencies ready."

# 6. Configure Linux Hardware Groups & SSH Service
log "Step 6/8: Configuring user groups for '${TARGET_USER}' and ensuring SSH enabled..."
GROUPS_BEFORE="$(id -nG "${TARGET_USER}")"
for grp in dialout video input render i2c gpio; do
    if getent group "${grp}" >/dev/null 2>&1; then
        as_root usermod -aG "${grp}" "${TARGET_USER}"
    fi
done
GROUPS_AFTER="$(id -nG "${TARGET_USER}")"
GROUPS_CHANGED=0
if [[ "${GROUPS_BEFORE}" != "${GROUPS_AFTER}" ]]; then
    GROUPS_CHANGED=1
fi
as_root systemctl enable --now ssh
ok "Groups and SSH service configured."

# 7. Idempotently Update /boot/firmware/config.txt
log "Step 7/8: Applying RPi 5 boot configuration..."
BOOT_CFG="/boot/firmware/config.txt"
if [[ ! -f "${BOOT_CFG}" ]] && [[ -f "/boot/config.txt" ]]; then
    BOOT_CFG="/boot/config.txt"
fi
[[ -f "${BOOT_CFG}" ]] || fail "Boot config file not found at /boot/firmware/config.txt or /boot/config.txt."

if [[ ! -f "${BOOT_CFG}.sare.bak" ]]; then
    # FAT32 (/boot/firmware) does not support POSIX chown/chmod; plain cp avoids EPERM.
    as_root cp "${BOOT_CFG}" "${BOOT_CFG}.sare.bak"
fi

TMP_BEFORE="$(mktemp)"
TMP_AFTER="$(mktemp)"
trap 'rm -f "${TMP_BEFORE}" "${TMP_AFTER}"' EXIT
cp "${BOOT_CFG}" "${TMP_BEFORE}"

python3 - "${BOOT_CFG}" "${CONFIG_SNIPPET}" "${TMP_AFTER}" "${BLOCK_BEGIN}" "${BLOCK_END}" <<'PYEOF'
import pathlib
import sys

cfg_path = pathlib.Path(sys.argv[1])
snippet_path = pathlib.Path(sys.argv[2])
out_path = pathlib.Path(sys.argv[3])
begin_mark = sys.argv[4]
end_mark = sys.argv[5]

raw_lines = cfg_path.read_text(encoding="utf-8").splitlines()
cleaned = []
in_block = False
for line in raw_lines:
    if line.strip() == begin_mark:
        in_block = True
        continue
    if line.strip() == end_mark:
        in_block = False
        continue
    if not in_block:
        cleaned.append(line)

while cleaned and cleaned[-1] == "":
    cleaned.pop()

snippet_lines = snippet_path.read_text(encoding="utf-8").splitlines()
result = cleaned + ["", begin_mark] + snippet_lines + [end_mark, ""]
out_path.write_text("\n".join(result), encoding="utf-8")
PYEOF

CONFIG_CHANGED=0
if ! cmp -s "${TMP_BEFORE}" "${TMP_AFTER}"; then
    # Plain cp writes cleanly onto FAT32 without POSIX ownership errors.
    as_root cp "${TMP_AFTER}" "${BOOT_CFG}"
    CONFIG_CHANGED=1
    ok "Updated ${BOOT_CFG} inside SARE managed block."
else
    ok "${BOOT_CFG} already up to date (no changes needed)."
fi

# 8. Final Summary & Reboot Notice
log "Step 8/8: Finalizing Slice 01 installation..."
as_root apt-get autoremove -y >/dev/null 2>&1 || true

printf '\n============================================================\n'
printf ' Slice 01 Install Complete!\n'
printf '============================================================\n'
if [[ "${CONFIG_CHANGED}" -eq 1 ]] || [[ "${GROUPS_CHANGED}" -eq 1 ]] || [[ -f /var/run/reboot-required ]]; then
    warn "Reboot is required so new boot/group/kernel changes take effect."
    printf ' Next commands:\n'
    printf '   1) sudo reboot\n'
    printf '   2) Wait ~20s, reconnect: ssh %s@sare.local\n' "${TARGET_USER}"
    printf '   3) Run verify: bash %s/slice_01_verify.sh\n' "${SCRIPT_DIR}"
else
    printf ' Next command:\n'
    printf '   bash %s/slice_01_verify.sh\n' "${SCRIPT_DIR}"
fi
printf '============================================================\n'
