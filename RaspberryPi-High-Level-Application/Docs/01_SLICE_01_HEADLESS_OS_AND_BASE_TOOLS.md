# 01 — Slice 01: Headless OS (No GUI) & Base Project Tools

> **Slice Goal:** Provision a clean, lightweight, **no-desktop-GUI** 64-bit OS on the Raspberry Pi 5, lock down boot/power/CSI/network settings, and install every core system runtime and library needed for the localhost web UI, STM32 serial link, dual CSI vision, barcode/POS I/O, local database, and MQTT sync.  
> **Depends On:** Raspberry Pi 5 (8 GB), microSD (`>= 16 GB` U3/A2 for bring-up/temp use; `>= 32 GB` or NVMe recommended for production datasets) or NVMe SSD, power supply.  
> **Produces:** Hardened headless OS baseline ready for Slice 02 (Kiosk shell + `Golden Image v1.0-base`).

---

## 1. Architectural Decisions (Headless-First Strategy)

### 1.1 Base OS Selection

- **Target Image:** **Raspberry Pi OS Lite (64-bit, `arm64`)** — _strictly the Lite image with zero desktop GUI_ (in Raspberry Pi Imager v2.x, found under **`Raspberry Pi OS (other)` → `Raspberry Pi OS Lite (64-bit)`**, NOT the top recommended Desktop image).
- **Why 64-bit Lite instead of Desktop:**
  - Frees `~600–900 MB` RAM and background CPU cycles for dual-camera AI inference and localhost rendering.
  - Eliminates desktop popups, file managers, mouse desktop sessions, auto-mount dialogs, and unneeded X11/Wayland daemons.
  - Guarantees deterministic headless boot (`multi-user.target`) managed cleanly over **SSH & SCP** with zero possibility of a shopper seeing an OS desktop.

### 1.2 Hardware Boot & Power Parameters (`/boot/firmware/config.txt`)

- **USB Downstream Current Guard:** Set `usb_max_current_enable=1` in `/boot/firmware/config.txt` if powering from a `5V/3A` power bank instead of an official `5V/5A` USB-PD adapter (note: total 5V system power from [Power Calcs.pdf](../../Documents/Power%20Calcs/Power%20Calcs.pdf) must still be monitored for under-voltage via `vcgencmd`).
- **Dual MIPI CSI Camera Overlays:** Ensure `camera_auto_detect=1` (or explicit `dtoverlay=imx708,cam0` and `dtoverlay=imx708,cam1` for Camera Module 3) is active so both CSI ports enumerate reliably.
- **Headless Boot Target:** Keep `systemd` default target at `multi-user.target` (do **not** enable `graphical.target` or `lightdm`).
- **Disable Unused Radio/Bloat (Optional):** Disable Bluetooth if unused (`dtoverlay=disable-bt`) to reduce power draw; keep Wi-Fi active for `ESP32` MQTT sync and SSH maintenance.

### 1.3 Base Project Toolchain Installed in This Slice

Everything needed across Slices 02–08 is staged here so the **Golden Image (`v1.0-base` in Slice 02)** already contains all heavy OS packages:

| Category                   | Planned Tools / Packages                                                                                                                                                                                                 | Purpose in SARE Project                                                                |
| -------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | -------------------------------------------------------------------------------------- |
| **System & Build**         | `git`, `curl`, `ca-certificates`, `build-essential`, `pkg-config`, `tmux`, `htop`, `usbutils`, `v4l-utils`, `i2c-tools`                                                                                                  | Repo sync, USB/hardware diagnostics, native Python wheels if needed                    |
| **Python Runtime**         | `python3`, `python3-venv`, `python3-pip`, `python3-dev` + dedicated project venv (`/opt/sare/venv` or repo `.venv`)                                                                                                      | Core Brain 1 backend, STM32 bridge, vision worker, barcode/POS daemons                 |
| **Localhost Web Stack**    | `python3` ASGI stack (`fastapi`, `uvicorn[standard]`, `websockets`) + `nginx` (optional static/reverse-proxy) + `nodejs`/`npm` _(only if building frontend SPA on-device, otherwise build on Mac & serve static assets)_ | Serves the Cart Website locally on `http://localhost` with real-time WebSocket updates |
| **STM32 & Peripheral I/O** | `pyserial`, `python-evdev` (or `evdev` in venv), `udev` rules tooling                                                                                                                                                    | Non-blocking USB CDC (`115200 8N1`) to STM32 + exclusive USB barcode HID capture       |
| **Dual CSI Vision**        | `rpicam-apps` (`libcamera`), `python3-picamera2`, `python3-opencv` (or `opencv-python-headless`), `onnxruntime` / `tflite-runtime` / `ncnn` (venv)                                                                       | Dual Camera Module 3 capture + lightweight shelf product recognition                   |
| **Database & MQTT**        | `sqlite3`, `mosquitto`, `mosquitto-clients`, `paho-mqtt`                                                                                                                                                                 | Local product/calories/weight DB + local broker for `ESP32` smart shelves              |
| **Diagnostics**            | `minicom` / `picocom`, `libraspberrypi-bin` / `raspi-utils` (`vcgencmd`)                                                                                                                                                 | Quick serial & thermal/voltage checks during bench bring-up                            |

---

## 2. Pre-Install Host Preparation (Raspberry Pi Imager + Mac `SSH`/`SCP` Setup)

### 2.1 Flashing Headless OS (Raspberry Pi Imager v2.x)

1. **Device:** Choose **`Raspberry Pi 5`**.
2. **OS:** Click **`Raspberry Pi OS (other)`** → select **`Raspberry Pi OS Lite (64-bit)`** _(verify description states no desktop environment — never select the recommended Desktop edition)_.
3. **Storage:** Select your microSD (`>= 16 GB` minimum for bring-up; `32 GB+` recommended long-term) or NVMe target.
4. **Customisation (Mandatory for Headless `SSH` / `SCP`):**
   - **Hostname:** `sare` (do **not** type `.local` — Avahi/mDNS automatically exposes it as **`sare.local`**).
   - **User:** `sare` with a strong password.
   - **Wi-Fi:** Enter lab/hotspot SSID, password, and country **`EG`**.
   - **Locale / Timezone:** `Africa/Cairo`, keyboard `us`.
   - **SSH Service:** **Enable SSH** (configure password auth or paste your Mac's `~/.ssh/id_ed25519.pub` public key directly).
5. Flash, verify, insert media into Raspberry Pi 5, and power on (no HDMI/keyboard needed during Slice 01).

### 2.2 Mac Workstation `SSH` & `SCP` Workflow Setup

1. From Mac terminal, verify reachability (`ssh sare@sare.local`) and copy your SSH public key (`ssh-copy-id sare@sare.local`) if not embedded in Imager so **`ssh` and `scp` run passwordless**.
2. Optional: Add a short SSH host alias (`sare`) in `~/.ssh/config` on your Mac for fast commands (`ssh sare`, `scp file sare:/opt/sare/...`).
3. **Code Sync Model:** Keep source files on Mac inside `Embedded-Systems-Team/RaspberryPi-High-Level-Application/` (for clean `git` tracking) and push updates to `/opt/sare/` (or `~/sare-app/`) on the Pi via `scp` / `rsync`, then execute `slice_XX_install.sh` and `slice_XX_verify.sh` over `ssh`.

---

## 3. Deliverables (`Deploy/Slice 1/`)

| Artifact                                      | Purpose                                                                                                                                                                                                                                       |
| --------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `Deploy/Slice 1/slice_01_install.sh`          | Idempotent OS update, `/boot/firmware/config.txt` tuning, APT packages, Python venv with `--system-site-packages` (needed so venv sees APT `python3-picamera2`), user groups (`dialout`, `video`, `input`, `render`), and directory scaffolding |
| `Deploy/Slice 1/slice_01_verify.sh`           | Automated non-destructive verification reporting pass/fail for every system prerequisite (`V1.01`–`V1.10`)                                                                                                                                      |
| `Deploy/Slice 1/config_sare.txt`              | Managed drop-in configuration block for `/boot/firmware/config.txt`                                                                                                                                                                            |
| `Deploy/Slice 1/requirements-base.txt`        | Core Python dependencies installed inside `/opt/sare/venv`                                                                                                                                                                                     |
| `Deploy/Slice 1/README.md`                    | `SCP` + `SSH` deployment commands for `sare@sare.local`                                                                                                                                                                                        |

---

## 4. Install Script Plan (`slice_01_install.sh`)

### Inputs & Preconditions

- Executed as `sare` with `sudo` privileges on Raspberry Pi OS Lite 64-bit (`aarch64`).
- Active internet connection for `apt` and `pip` package installation.

### Execution Steps (Idempotent Order)

1. **OS & Architecture Sanity Guard:** Confirm `uname -m == aarch64` and Raspberry Pi 5 board revision (`/proc/device-tree/model`); abort if run on desktop/wrong host.
2. **APT Update & Full Upgrade:** Refresh package lists and upgrade base firmware/kernel/bootloader (`rpi-eeprom` status check).
3. **Install Core System Packages (No GUI):** Install system build tools, `git`, `sqlite3`, `mosquitto`, `mosquitto-clients`, `nginx`, `usbutils`, `v4l-utils`, `picocom`, `python3-venv`, `python3-pip`, `python3-picamera2`, `rpicam-apps`, `python3-opencv`.
   - _Critical Rule:_ Use `--no-install-recommends` where practical and verify no `xserver-xorg` full desktop metapackages are pulled in.
4. **Configure Python Virtual Environment:**
   - Create venv at `/opt/sare/venv` using `--system-site-packages` so `picamera2`/`libcamera` bindings work natively inside the venv without fragile source builds.
   - Install core Python dependencies (`pyserial`, `evdev`, `fastapi`, `uvicorn`, `websockets`, `paho-mqtt`, `pydantic`, `onnxruntime` / `pillow`, `numpy`).
   - _(Note on Node.js: Decide whether the Touch Website UI is pre-built static HTML/JS/CSS or built via Vite/React on RPi; if built on RPi, install Node LTS via official tarball/NodeSource in this step)._
5. **Apply RPi 5 Boot Hardware Config:**
   - Idempotently ensure `/boot/firmware/config.txt` contains `usb_max_current_enable=1` and dual camera overlay settings (`camera_auto_detect=1` / `imx708` checks), tagging edits with `# BEGIN SARE` / `# END SARE` markers.
6. **Configure Linux Permissions & Groups:**
   - Add user `sare` to `dialout` (STM32/POS serial), `video` (cameras), `input` (barcode `evdev`), `render` (DRM/Wayland later), and `i2c`.
7. **Create Runtime Directory Skeleton:**
   - Provision `/opt/sare/{config,data,logs,models}` (or workspace symlinks) with proper `sare:sare` ownership.
8. **Trigger Reboot Notice:** Exit with clear prompt if `/boot/firmware/config.txt` or kernel was updated so new boot flags take effect before running Verify.

---

## 5. Verify Script Plan (`slice_01_verify.sh`)

### Verification Matrix (Pass/Fail Gates)

| Check ID  | Verification Check           | Method / Inspection                                                                                                              | Pass Criteria                                                                              |
| --------- | ---------------------------- | -------------------------------------------------------------------------------------------------------------------------------- | ------------------------------------------------------------------------------------------ |
| **V1.01** | Architecture & Model         | Read `/proc/device-tree/model` and `uname -m`                                                                                    | `Raspberry Pi 5` and `aarch64`                                                             |
| **V1.02** | Headless OS (No Desktop GUI) | `systemctl get-default` + check absent `lightdm`/`gdm3`/`lxsession`                                                              | `multi-user.target` active, no desktop display manager installed                           |
| **V1.03** | Power & Thermal Health       | `vcgencmd get_throttled` + `vcgencmd measure_temp`                                                                               | `throttled=0x0` (no under-voltage or throttling), temp `< 70°C` idle                       |
| **V1.04** | Boot Config Applied          | Parse `/boot/firmware/config.txt`                                                                                                | `usb_max_current_enable=1` and camera detect/overlay lines present                         |
| **V1.05** | User Permissions             | Check `id -nG sare`                                                                                                              | Contains `dialout`, `video`, `input`, `render`                                             |
| **V1.06** | Core CLI Tools               | Check `which git sqlite3 mosquitto nginx picocom rpicam-hello`                                                                   | All binaries resolve and return valid `--version`                                          |
| **V1.07** | Python Venv & Imports        | Run venv python import test (`serial`, `evdev`, `fastapi`, `uvicorn`, `paho.mqtt`, `picamera2`, `cv2`, `sqlite3`, `onnxruntime`) | Exit code `0` with all modules importable                                                  |
| **V1.08** | Local Service Ports Check    | Check `mosquitto` / `nginx` install state (stopped or configured cleanly)                                                        | Services installed without port conflicts on target localhost port                         |
| **V1.09** | Disk & RAM Headroom          | `df -h /` and `free -m`                                                                                                          | `>= 4 GB` free disk (on `16 GB` card; `>= 15 GB` on `32 GB+`), `< 500 MB` RAM used at idle |
| **V1.10** | `SSH` & `SCP` Remote Ops     | Run `ssh sare@sare.local` & test `scp` round-trip from Mac + check `sshd` active                                                 | Passwordless SSH/SCP succeeds cleanly; `openssh-server` enabled                            |

---

## 6. Definition of Done (Slice 01 Gate)

- [x] Raspberry Pi 5 boots headless via SSH (`multi-user.target`), zero Desktop Environment installed.
- [ ] `slice_01_install.sh` run-twice idempotency test executed on device (optional re-run check; single run + config block idempotency verified).
- [x] `slice_01_verify.sh` passes **100%** (`V1.01` – `V1.10`: `PASS=10 | WARN=0 | FAIL=0`) after reboot (`2026-12-05`).
- [x] Ready to proceed to [Slice 02 — Kiosk Display & Golden Image (`v1.0-base`)](02_SLICE_02_KIOSK_SHELL_AND_GOLDEN_IMAGE.md).
