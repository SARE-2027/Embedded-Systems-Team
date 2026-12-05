#!/usr/bin/env bash
# SARE Smart Cart — Slice 01 Verification Script (Checks V1.01 - V1.10)
# Non-destructive verification gate for Headless OS & Base Tools.

set -u

export PATH="/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:${PATH}"

TARGET_USER="${SUDO_USER:-${USER:-sare}}"
SARE_ROOT="/opt/sare"
VENV_PY="${SARE_ROOT}/venv/bin/python"

PASS_COUNT=0
FAIL_COUNT=0
WARN_COUNT=0

pass() {
    PASS_COUNT=$((PASS_COUNT + 1))
    printf '\033[1;32m[PASS]\033[0m %-6s %s\n' "$1" "$2"
}

fail() {
    FAIL_COUNT=$((FAIL_COUNT + 1))
    printf '\033[1;31m[FAIL]\033[0m %-6s %s\n' "$1" "$2"
}

warn() {
    WARN_COUNT=$((WARN_COUNT + 1))
    printf '\033[1;33m[WARN]\033[0m %-6s %s\n' "$1" "$2"
}

printf '============================================================\n'
printf ' SARE Slice 01 Verify Gate (V1.01 - V1.10)\n'
printf ' Host: %s | User: %s | Date: %s\n' "$(hostname)" "${TARGET_USER}" "$(date '+%Y-%m-%d %H:%M:%S')"
printf '============================================================\n'

# V1.01: Architecture & Raspberry Pi 5 Model
ARCH="$(uname -m)"
MODEL=""
if [[ -r /proc/device-tree/model ]]; then
    MODEL="$(tr -d '\0' < /proc/device-tree/model)"
fi
if [[ "${ARCH}" == "aarch64" ]] && [[ "${MODEL}" == *"Raspberry Pi 5"* ]]; then
    pass "V1.01" "Architecture=${ARCH}, Board='${MODEL}'"
else
    fail "V1.01" "Unexpected platform: ARCH='${ARCH}', MODEL='${MODEL:-unknown}'"
fi

# V1.02: Headless OS (No Desktop GUI)
DEFAULT_TARGET="$(systemctl get-default 2>/dev/null || echo unknown)"
GUI_FOUND=()
for dm in lightdm gdm3 sddm lxsession raspberrypi-ui-mods; do
    if dpkg-query -W -f='${Status}' "${dm}" 2>/dev/null | grep -q "install ok installed"; then
        GUI_FOUND+=("${dm}")
    fi
done
if [[ "${DEFAULT_TARGET}" == "multi-user.target" ]] && [[ "${#GUI_FOUND[@]}" -eq 0 ]]; then
    pass "V1.02" "Boot target=multi-user.target, zero Desktop GUI managers installed"
else
    fail "V1.02" "target='${DEFAULT_TARGET}', GUI packages found='${GUI_FOUND[*]:-none}'"
fi

# V1.03: Power & Thermal Health
if command -v vcgencmd >/dev/null 2>&1; then
    THROTTLED="$(vcgencmd get_throttled 2>/dev/null || echo 'error')"
    TEMP_RAW="$(vcgencmd measure_temp 2>/dev/null || echo 'temp=999.0'\''C')"
    TEMP_NUM="$(printf '%s' "${TEMP_RAW}" | sed -E 's/[^0-9.]//g')"
    TEMP_OK="$(python3 -c "print(1 if float('${TEMP_NUM:-999}') < 70.0 else 0)")"
    if [[ "${THROTTLED}" == "throttled=0x0" ]] && [[ "${TEMP_OK}" == "1" ]]; then
        pass "V1.03" "${THROTTLED}, ${TEMP_RAW} (< 70.0°C)"
    else
        fail "V1.03" "Power/Thermal issue: ${THROTTLED}, ${TEMP_RAW}"
    fi
else
    fail "V1.03" "vcgencmd not found in PATH"
fi

# V1.04: Boot Config Applied (On Disk + Firmware Check)
BOOT_CFG="/boot/firmware/config.txt"
[[ -f "${BOOT_CFG}" ]] || BOOT_CFG="/boot/config.txt"
if [[ -f "${BOOT_CFG}" ]] && grep -Eq '^[[:space:]]*usb_max_current_enable=1' "${BOOT_CFG}" && grep -Eq '^[[:space:]]*(camera_auto_detect=1|dtoverlay=imx708)' "${BOOT_CFG}"; then
    USB_MAX_RAW=""
    if command -v vcgencmd >/dev/null 2>&1; then
        USB_MAX_RAW="$(vcgencmd get_config usb_max_current_enable 2>/dev/null || true)"
    fi
    if [[ "${USB_MAX_RAW}" == "usb_max_current_enable=1" ]]; then
        pass "V1.04" "${BOOT_CFG} updated and active in firmware (usb_max_current_enable=1)"
    elif [[ "${USB_MAX_RAW}" == "usb_max_current_enable=0" ]]; then
        fail "V1.04" "${BOOT_CFG} edited, but live firmware reports usb_max_current_enable=0 (reboot required!)"
    elif [[ -f /var/run/reboot-required ]]; then
        fail "V1.04" "${BOOT_CFG} edited, but system has pending /var/run/reboot-required (reboot first)"
    else
        pass "V1.04" "${BOOT_CFG} contains usb_max_current_enable=1 and camera_auto_detect=1"
    fi
else
    fail "V1.04" "${BOOT_CFG} missing usb_max_current_enable=1 or camera_auto_detect=1"
fi

# V1.05: User Permissions (Groups)
USER_GROUPS="$(id -nG "${TARGET_USER}" 2>/dev/null || true)"
MISSING_GRPS=()
for grp in dialout video input render; do
    if ! printf ' %s ' "${USER_GROUPS}" | grep -q " ${grp} "; then
        MISSING_GRPS+=("${grp}")
    fi
done
if [[ "${#MISSING_GRPS[@]}" -eq 0 ]]; then
    SESSION_GROUPS="$(id -nG 2>/dev/null || true)"
    if [[ "${USER}" == "${TARGET_USER}" ]] && ! printf ' %s ' "${SESSION_GROUPS}" | grep -q " render "; then
        warn "V1.05" "Groups assigned to '${TARGET_USER}' in /etc/group, but current shell needs re-login/reboot to activate."
    else
        pass "V1.05" "User '${TARGET_USER}' groups include dialout, video, input, render"
    fi
else
    fail "V1.05" "User '${TARGET_USER}' missing groups: ${MISSING_GRPS[*]}"
fi

# V1.06: Core CLI Tools
MISSING_BINS=()
for bin in git sqlite3 mosquitto nginx picocom rpicam-hello vcgencmd curl tmux v4l2-ctl lsusb; do
    if ! command -v "${bin}" >/dev/null 2>&1; then
        MISSING_BINS+=("${bin}")
    fi
done
if [[ "${#MISSING_BINS[@]}" -eq 0 ]]; then
    pass "V1.06" "All core CLI tools present (git, sqlite3, mosquitto, nginx, picocom, rpicam-hello, vcgencmd, ...)"
else
    fail "V1.06" "Missing CLI binaries: ${MISSING_BINS[*]}"
fi

# V1.07: Python Venv & Imports
if [[ -x "${VENV_PY}" ]]; then
    IMPORT_OUT="$("${VENV_PY}" - <<'PYEOF' 2>&1
import importlib
modules = [
    "serial",
    "evdev",
    "fastapi",
    "uvicorn",
    "websockets",
    "paho.mqtt.client",
    "picamera2",
    "cv2",
    "sqlite3",
    "onnxruntime",
    "yaml",
    "PIL",
    "numpy",
]
failed = []
for m in modules:
    try:
        importlib.import_module(m)
    except Exception as exc:
        failed.append(f"{m} ({exc})")
if failed:
    print("MISSING:" + "; ".join(failed))
    raise SystemExit(1)
print("OK:" + ",".join(modules))
PYEOF
    )"
    if [[ $? -eq 0 ]]; then
        pass "V1.07" "Venv (${VENV_PY}) imports verified: ${IMPORT_OUT#OK:}"
    else
        fail "V1.07" "Venv import check failed: ${IMPORT_OUT}"
    fi
else
    fail "V1.07" "Python venv missing at ${VENV_PY}"
fi

# V1.08: Local Service State (mosquitto / nginx) & Directory Ownership
DIR_OK=1
for d in config data logs models web src scripts tmp; do
    if [[ ! -d "${SARE_ROOT}/${d}" ]]; then
        DIR_OK=0
    fi
done
NGINX_STATE="$(systemctl is-active nginx 2>/dev/null || echo inactive)"
MOSQ_STATE="$(systemctl is-active mosquitto 2>/dev/null || echo inactive)"
if [[ "${DIR_OK}" -eq 1 ]] && [[ "${NGINX_STATE}" != "failed" ]] && [[ "${MOSQ_STATE}" != "failed" ]]; then
    pass "V1.08" "${SARE_ROOT}/* directories ready; nginx=${NGINX_STATE}, mosquitto=${MOSQ_STATE}"
else
    fail "V1.08" "Directory check=${DIR_OK}, nginx=${NGINX_STATE}, mosquitto=${MOSQ_STATE}"
fi

# V1.09: Disk & RAM Headroom
FREE_MB="$(df -Pm / | awk 'NR==2 {print $4}')"
USED_RAM_MB="$(free -m | awk '/^Mem:/ {print $3}')"
if [[ "${FREE_MB:-0}" -ge 4096 ]] && [[ "${USED_RAM_MB:-9999}" -lt 500 ]]; then
    pass "V1.09" "Free disk=${FREE_MB} MB (>= 4096 MB), Idle RAM used=${USED_RAM_MB} MB (< 500 MB)"
elif [[ "${FREE_MB:-0}" -ge 4096 ]] && [[ "${USED_RAM_MB:-9999}" -lt 750 ]]; then
    warn "V1.09" "Free disk=${FREE_MB} MB OK, Idle RAM used=${USED_RAM_MB} MB (slightly above 500 MB target)"
elif [[ "${FREE_MB:-0}" -ge 4096 ]]; then
    fail "V1.09" "Free disk=${FREE_MB} MB OK, but RAM used=${USED_RAM_MB} MB (>= 750 MB)"
else
    fail "V1.09" "Low disk space: ${FREE_MB} MB free (< 4096 MB), RAM used=${USED_RAM_MB} MB"
fi

# V1.10: SSH & Passwordless Key Configuration
SSH_ACTIVE="$(systemctl is-active ssh 2>/dev/null || echo inactive)"
SSH_ENABLED="$(systemctl is-enabled ssh 2>/dev/null || echo disabled)"
AUTH_KEYS="/home/${TARGET_USER}/.ssh/authorized_keys"
if [[ "${SSH_ACTIVE}" == "active" ]] && [[ "${SSH_ENABLED}" == "enabled" ]] && [[ -s "${AUTH_KEYS}" ]]; then
    pass "V1.10" "sshd=${SSH_ACTIVE}/${SSH_ENABLED} and authorized_keys present for passwordless SSH/SCP"
elif [[ "${SSH_ACTIVE}" == "active" ]] && [[ "${SSH_ENABLED}" == "enabled" ]]; then
    warn "V1.10" "sshd=${SSH_ACTIVE}/${SSH_ENABLED}, but ${AUTH_KEYS} is empty (run ssh-copy-id from Mac)"
else
    fail "V1.10" "SSH not active/enabled (${SSH_ACTIVE}/${SSH_ENABLED})"
fi

printf '============================================================\n'
printf ' Summary: PASS=%d | WARN=%d | FAIL=%d\n' "${PASS_COUNT}" "${WARN_COUNT}" "${FAIL_COUNT}"
printf '============================================================\n'

if [[ "${FAIL_COUNT}" -gt 0 ]]; then
    exit 1
fi
exit 0
