# 02 — Slice 02: Localhost Kiosk Display & Golden Image (`v1.0-base`)

> **Slice Goal:** Enable a lightweight, **no-desktop** fullscreen browser kiosk on the 7-inch Touch LCD displaying the `http://localhost` website UI, verify touch and boot behavior, and then capture + verify a **reproducible Golden Image (`v1.0-base`)** right after initialization completes.  
> **Depends On:** [Slice 01](01_SLICE_01_HEADLESS_OS_AND_BASE_TOOLS.md) (`V1.01`–`V1.10` passing on Pi before on-device verify; configs/scripts can be authored in parallel on Mac).  
> **Produces:** Working localhost kiosk shell + `sare-rpi5-golden-v1.0-base.img.xz` (with SHA-256 checksum).

---

## 1. Architectural Decisions (Localhost Kiosk Without Desktop GUI)

### 1.1 Why a Single-App Wayland Kiosk (`cage` / `labwc` + Chromium) — Locked Down
Even though the OS is headless (no desktop environment, file manager, taskbar, or window icons) and all admin happens via **SSH/SCP**, the 7-inch HDMI + USB Touch LCD still needs to render the SARE Cart Website (`http://localhost`) in total isolation:

* **Compositor Choice:** **`cage`** (single-application Wayland kiosk compositor) or **`labwc`** (minimal wlroots compositor) launching **Chromium** directly on DRM/KMS (`tty1`).
  * **Recommended (`cage`):** Designed explicitly to run *one* fullscreen application (Chromium) with zero window borders, zero ability for shoppers to Alt+Tab/escape to a desktop, and automatic teardown if Chromium exits (allowing `systemd` to immediately restart it).
  * **Fallback (`labwc`):** Used if compositor-level pointer/input rules need extra fine-tuning.
* **Zero Mouse Cursor (`مؤشر الماوس مخفي تماماً`):**
  * Configure touch-only UX so no desktop mouse pointer ever lingers on screen: enforce global `cursor: none` inside the Kiosk Web UI CSS, hide/disable cursor rendering at compositor/seat level (or zero-size transparent cursor theme if pointer device exists), and verify only touch events register.
* **Strict Anti-Escape OS Lockdown (Shopper Cannot Reach Underlying OS):**
  * **No Desktop / No Shell on Screen:** `tty1` launches `sare-kiosk.service` directly; **disable interactive auto-login shells** on `tty1..tty6` (or keep `getty@tty1` disabled and require login password on `tty2+` / disable VT switching via `seatd`/keyboard map).
  * **Block Browser Shortcuts & Dialogs:** Disable right-click context menu, pinch-to-zoom, swipe-back/forward (`--overscroll-history-navigation=0`), file open/save dialogs (Chromium kiosk policy JSON in `/etc/chromium/policies/managed/` disabling `DeveloperToolsAvailability`, `DownloadRestrictions`, `BookmarkBarEnabled`, `BrowserAddPersonEnabled`, `AllowFileSelectionDialogs`).
  * **Isolate Barcode HID Input:** Handled in Slice 05 via `evdev` exclusive grab so a barcode scan can never inject keyboard shortcuts into Chromium.
* **Browser Flags Plan (Chromium Kiosk):**
  * `--kiosk http://localhost:8000` (or port `:80` behind `nginx` reverse proxy)
  * `--noerrdialogs`, `--disable-infobars`, `--disable-session-crashed-bubble`
  * `--disable-pinch`, `--overscroll-history-navigation=0`
  * `--touch-events=enabled`, `--autoplay-policy=no-user-gesture-required`
  * `--check-for-update-interval=31536000` to keep offline UI quiet.

### 1.2 Placeholder Localhost Health Page (For Slice 02 Verification)
Before the full Cart Web App is built in Slice 06, Slice 02 sets up a minimal static localhost health/splash page served locally (via `nginx` or lightweight local server) so the Kiosk boot pipeline can be verified end-to-end **before** snapping the Golden Image.

---

## 2. Golden Image Strategy (`v1.0-base`)

Taking the Golden Image **at the end of Slice 02** hits the exact sweet spot:
* All slow `apt` upgrades, Python venv packages, Vision libs, MQTT/DB packages, and Kiosk Chromium dependencies are **already installed and verified**.
* Volatile application code, cart-specific IDs, temporary logs, and active Wi-Fi/SSH clutter can be cleaned before imaging.
* If any hardware/software step in Slices 03–08 breaks the OS, reflashing `v1.0-base` restores a working base in `~5 minutes` instead of hours of setup.

### Golden Image Preparation Rules (Pre-Capture Hygiene)
1. **Clean Caches & Temp Files:** Clean `apt` cache (`apt-get clean`), remove temporary logs, clear shell history if sharing across multiple carts.
2. **Preserve SSH Keys / Host Identity Option:** Decide whether to regenerate SSH host keys on first boot of cloned carts or keep lab keys for single-cart graduation work.
3. **Capture & Compress Off-Device:** Shut down RPi cleanly (`sudo poweroff`), insert SD/NVMe into Mac/Linux host, capture raw image (`dd` or Raspberry Pi Imager / `usbimager`), shrink partition with `pishrink` (or resize rootfs), compress (`xz -T0`), and generate `.sha256` checksum.
4. **Test Restore (Mandatory):** Flash `v1.0-base` onto a **spare SD card** (or verify checksum + mount) and run `slice_02_verify.sh` to prove the Golden Image actually boots!

---

## 3. Planned Deliverables

| Artifact | Purpose |
|---|---|
| `scripts/slice_02_install.sh` | Installs `cage` (or `labwc`), `chromium`, `seatd` / `libinput` touch support, configures KMS/HDMI resolution & auto-login/systemd kiosk service + localhost splash placeholder |
| `scripts/slice_02_verify.sh` | Verifies DRM display output, USB touch `libinput` detection, Chromium kiosk rendering `http://localhost` at 100% fullscreen, and systemd auto-restart |
| `system/systemd/sare-kiosk.service` | Dedicated `systemd` unit running `cage -- chromium ... http://localhost` on `tty1` with `Restart=always` |
| `docs/golden_image_checklist` *(section below)* | Mac/host procedure to capture, shrink, hash, and restore-test `sare-rpi5-golden-v1.0-base.img.xz` |

---

## 4. Install Script Plan (`slice_02_install.sh`)

### Inputs & Preconditions
* Slice 01 verified (`multi-user.target` headless OS + user `sare` in `video`/`input`/`render`).
* 7-inch HDMI + USB Touch screen connected (or headless virtual output check noted if LCD arrives later).

### Execution Steps (Idempotent Order)
1. **Install Minimal Kiosk Packages:** Install `cage`, `chromium`, `fonts-dejavu-core` / `fonts-noto-core`, `seatd` (for rootless Wayland seat access), and `wlr-randr` (display diagnostics).
   * *Strict Guard:* Confirm no desktop session manager (`lightdm`, `lxde`, `pixel`) is pulled in.
2. **Configure KMS / 7" LCD Display Settings:**
   * Verify `dtoverlay=vc4-kms-v3d` is active in `/boot/firmware/config.txt`.
   * If the 7" LCD requires custom resolution/timing (e.g. `1024x600` or `800x480` via `video=HDMI-A-1:...` in `/boot/firmware/cmdline.txt`), add parameterized display geometry config.
3. **Configure Placeholder Localhost Endpoint:**
   * Enable `nginx` (or lightweight localhost placeholder listener) serving a static diagnostic screen (`SARE Kiosk Ready — Localhost OK`) on `http://localhost` until Slice 06 replaces it with the live Cart UI.
4. **Provision `sare-kiosk.service` (`systemd`):**
   * Bind to `tty1` (`StandardInput=tty`, `TTYPath=/dev/tty1`), run as user `sare` with `XDG_RUNTIME_DIR` and `seatd` permission.
   * Disable screen blanking / power-saving timeouts (`idle` inhibit in compositor).
   * Set `Restart=always` and `RestartSec=3` so any Chromium crash self-heals within 3 seconds.
5. **Configure Touch Input & Kiosk Lockdown Policies:**
   * Add `udev` rule / Wayland `libinput` calibration matrix if the 7" touch orientation needs rotation (`0`/`90`/`180`/`270`).
   * Write Chromium managed kiosk policy JSON (`/etc/chromium/policies/managed/sare_kiosk_policy.json`) disabling DevTools, file selection dialogs, downloads, new windows, and URL bar navigation.
   * Disable console VT auto-login so physical users cannot drop to a Linux shell (`getty@tty1` masked/replaced by `sare-kiosk.service`); ensure mouse cursor is hidden (`cursor: none` + transparent/hidden pointer config).

---

## 5. Verify Script Plan (`slice_02_verify.sh`)

### Verification Matrix (Pass/Fail Gates)

| Check ID | Verification Check | Method / Inspection | Pass Criteria |
|---|---|---|---|
| **V2.01** | Still Zero Desktop GUI | Check `systemctl get-default` & installed packages | `multi-user.target`; zero desktop managers (`lightdm`, `gdm3`, `sddm`) |
| **V2.02** | DRM/KMS Display Active | Inspect `/sys/class/drm/card*-HDMI-A-*/status` | Shows `connected` with expected 7" LCD mode (when LCD plugged) |
| **V2.03** | USB Touch Input Enumerated | Inspect `/proc/bus/input/devices` / `libinput list-devices` | Touch controller detected with `touch` capability |
| **V2.04** | Localhost Server Responding | `curl -sf http://localhost` | HTTP `200 OK` returning expected localhost page |
| **V2.05** | Kiosk Service & Chromium Running | `systemctl is-active sare-kiosk.service` + process check (`cage`, `chromium`) | Active and running under `sare` with `--kiosk` flag |
| **V2.06** | Auto-Restart Resilience | Kill Chromium PID over `ssh` in test mode and wait `5 s` | `systemd` automatically respawns `cage` + Chromium cleanly |
| **V2.07** | Kiosk Lockdown & Cursor Hide | Check Chromium policy JSON, masked `getty@tty1`, and CSS/compositor cursor hide | Zero OS shell on LCD, DevTools/file dialogs disabled, no visible mouse pointer |
| **V2.08** | Idle Resource & Thermal Check | `free -m` + `vcgencmd get_throttled` | Comfortable RAM margin (`> 6 GB` free on 8 GB RPi 5) and `throttled=0x0` |

---

## 6. Golden Image (`v1.0-base`) Capture & Verify Procedure

Executed from your **Mac / host workstation** immediately after `V2.01`–`V2.08` pass:

1. **Pre-Image Cleanup on Pi:**
   * Run log/apt cleanup (`apt-get clean`, clear temporary test files) while keeping `sare-kiosk.service` and `slice_01`/`slice_02` configs intact.
   * Power off cleanly (`sudo poweroff`) and wait until green ACT LED stops blinking.
2. **Capture Image on Host:**
   * Read the SD card / NVMe block device into `sare-rpi5-golden-v1.0-base.raw.img`.
3. **Shrink & Compress:**
   * Shrink root filesystem (`pishrink` via Linux VM/Docker if compressing for archival) and compress to `sare-rpi5-golden-v1.0-base.img.xz`.
   * Record SHA-256 hash in `sare-rpi5-golden-v1.0-base.img.xz.sha256`.
4. **Golden Image Verification Gate:**
   * Verify `.sha256` matches.
   * Flash to a **second/spare SD card**, boot RPi 5, SSH in, and execute `slice_01_verify.sh && slice_02_verify.sh` — **Golden Image is officially certified only after a restored boot passes both verify scripts**.

---

## 7. Definition of Done (Slice 02 Gate)

* [ ] RPi 5 boots straight into fullscreen Chromium showing `http://localhost` on the 7" Touch LCD with zero desktop UI.
* [ ] Touch taps register accurately on the screen.
* [ ] `slice_02_verify.sh` passes all checks (`V2.01`–`V2.08`).
* [ ] `sare-rpi5-golden-v1.0-base.img.xz` is saved, hashed, and restore-verified on spare media.
* [ ] Update [00_PROGRESS_AND_SLICES_ROADMAP.md](00_PROGRESS_AND_SLICES_ROADMAP.md) with `v1.0-base` checksum and move to Slices 03–05.
