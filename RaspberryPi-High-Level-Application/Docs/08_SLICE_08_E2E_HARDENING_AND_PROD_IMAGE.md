# 08 — Slice 08: E2E System Hardening & Production Golden Image (`v2.0-prod`)

> **Slice Goal:** Harden the complete Raspberry Pi 5 system for unattended supermarket operation (`systemd` boot ordering, SD-card wear protection, hardware watchdog, log rotation, thermal/power verification), execute the **Full 3-Tier End-to-End Acceptance Suite**, and capture the certified **Production Golden Image (`v2.0-prod`)**.  
> **Depends On:** Slices [01](01_SLICE_01_HEADLESS_OS_AND_BASE_TOOLS.md) through [07](07_SLICE_07_SMART_SHELF_ESP32_FUSION.md) all verified.  
> **Produces:** Production-hardened `systemd` stack + E2E bench/demo report + `sare-rpi5-golden-v2.0-prod.img.xz`.

---

## 1. Production Hardening Scope

### 1.1 Deterministic `systemd` Boot Chain
Ensure every dependency starts in exact order with automatic crash recovery:
1. `udev` Rules Active (`/dev/sare_stm32`, `/dev/input/sare_barcode`, `/dev/sare_pos`)
2. `mosquitto.service` (MQTT broker for ESP32 shelves)
3. `sare-backend.service` (STM32 bridge, Dual CSI Vision, Barcode `evdev`, POS, SQLite, Fusion, FastAPI/WebSocket)
4. `nginx.service` *(if reverse-proxying localhost)*
5. `sare-kiosk.service` (`cage` + Chromium fullscreen `http://localhost` on 7" Touch LCD)

### 1.2 SD Card Wear & Power-Loss Resilience
Shopping carts get switched off abruptly when power banks die or batteries swap:
* **SQLite:** `WAL` mode + `synchronous=NORMAL` (safe against app crashes, avoids excessive fsync wear).
* **`journald` Caps:** Set `SystemMaxUse=100M` and `Storage=volatile` (or capped persistent) in `/etc/systemd/journald.conf.d/sare.conf` so logs never fill the SD card.
* **Temp Captures in `tmpfs`:** Mount `/opt/sare/tmp` (or transient camera scratch buffers) in RAM (`tmpfs`, e.g., `128M`) so high-frequency frame buffers never wear flash.
* **Linux Hardware Watchdog:** Enable RPi 5 hardware watchdog (`RuntimeWatchdogSec=15s` in `/etc/systemd/system.conf.d/sare-watchdog.conf`) so a kernel/system freeze recovers automatically.

### 1.3 Log Rotation & Field Diagnostics Export
* Structured JSON/rotating logs (`RotatingFileHandler`) in `/opt/sare/logs/` (`max 10 MB × 5 files`).
* Planned CLI/API diagnostics snapshot command (`sare-diag`) bundling recent `journalctl`, `$TLM` tail, `vcgencmd get_throttled`, and DB stats for rapid graduation-demo troubleshooting.

---

## 2. Planned Deliverables

| Artifact | Purpose |
|---|---|
| `scripts/slice_08_install.sh` | Applies `journald` caps, `tmpfs` frame scratch, hardware watchdog, finalized `systemd` dependency chain, and disables non-essential boot wait delays (`systemd-networkd-wait-online` timeout tuning) |
| `scripts/slice_08_verify.sh` | Measures cold-boot-to-kiosk time, stress-tests thermal/throttling under load, verifies watchdog & service auto-recovery, and orchestrates the E2E acceptance test checklist |
| `system/systemd/` *(finalized units)* | Complete production `systemd` & `journald` drop-ins |
| `tests/e2e_checklist.md` *(or report output)* | Signed pass record for graduation committee demo |

---

## 3. Install Script Plan (`slice_08_install.sh`)

### Execution Steps (Idempotent Order)
1. **Apply Flash-Wear & Log Controls:**
   * Write `/etc/systemd/journald.conf.d/sare.conf` (`SystemMaxUse=100M`, `MaxRetentionSec=7day`).
   * Configure `/etc/fstab` `tmpfs` mount for transient camera frame scratch (`/opt/sare/tmp`, `size=128M,nosuid,nodev`).
2. **Enable Hardware Watchdog:**
   * Write `/etc/systemd/system.conf.d/sare-watchdog.conf` (`RuntimeWatchdogSec=15s`, `RebootWatchdogSec=2min`).
3. **Optimize Boot Time (`< 30 s` Target):**
   * Ensure `systemd-networkd-wait-online.service` / `NetworkManager-wait-online.service` does not stall boot for 120 seconds when store Wi-Fi isn't reachable yet (Cart UI & STM32 must boot immediately offline!).
4. **Lock Service Dependency Chain & Enable All Services:**
   * Verify `mosquitto`, `sare-backend`, `nginx` (if used), and `sare-kiosk` are enabled and pass `systemd-analyze verify`.
5. **Switch Runtime Profile to Production Defaults:**
   * Confirm `pos.yaml` / `stm32.yaml` / `store.yaml` reflect production vs bench flags intentionally (explicitly verify `bench_disable_bat_mon` setting matches physical PA0 divider state!).

---

## 4. Verify Script Plan (`slice_08_verify.sh`)

### Verification Matrix (Pass/Fail Gates)

| Check ID | Verification Check | Method / Inspection | Pass Criteria |
|---|---|---|---|
| **V8.01** | Cold-Boot Offline Readiness | Cold boot RPi 5 with Wi-Fi temporarily unavailable; measure time to Kiosk UI | Ready on `IDLE_WAIT_NFC` screen in **`< 30 s`**, zero boot-hang on network wait |
| **V8.02** | Watchdog & `tmpfs` Active | Check `/dev/watchdog*`, `systemctl show` watchdog props, `mount \| grep tmpfs` | Watchdog armed (`15 s`); `/opt/sare/tmp` mounted on `tmpfs` |
| **V8.03** | Crash Auto-Recovery | Kill `sare-backend` and Chromium processes separately | Both auto-recover via `systemd` within `5 s` and re-sync live `$TLM` |
| **V8.04** | Sustained Thermal & Power Soak | Run `15 min` soak test (live `$TLM` + periodic dual-camera inference + UI WS stream) | `vcgencmd get_throttled == 0x0`, CPU temp `< 80°C`, stable RAM (no leak) |
| **V8.05** | **Full 3-Tier E2E Happy Path** | NFC Tap → POS Pre-Auth (`CMD:POS_OK`) → ESP32 Shelf Pick (`-Δw`) + Cart Drop (`+Δw`) + Camera (`CMD:ITEM_OK`) → Barcode Scan (Calories/Price) → Remove (`CMD:ITEM_REMOVED`) → Pay (`CMD:PAID`) → `CMD:DOCKED` (or 3-min timeout) | Every LED color, buzzer chime, UI screen, DB record, and `$EVT` matches spec |
| **V8.06** | **Fault & Security E2E Matrix** | Test: (a) Premature `POS_OK` → `$ERR,POS_OK,NO_NFC`; (b) `PC13` Staff Button → `$EVT,BTN,STAFF_CALL` + UI alert; (c) Occluded item → `CMD:CAM_RETRY`; (d) Unpaid GPS / `THEFT_ON` → Red Fast + Siren + Lockout UI; (e) STM32 USB unplug/replug reconnect | All 5 fault paths recover or alarm accurately |

---

## 5. Production Golden Image (`v2.0-prod`) Capture & Verify

Once `V8.01`–`V8.06` pass **100%**:
1. Clean transient logs (`/opt/sare/logs/*`), test session rows from `sare_cart.db` (keep `products` catalog intact!), and `apt` caches.
2. Clean shutdown (`sudo poweroff`), capture image on host, shrink & compress to `sare-rpi5-golden-v2.0-prod.img.xz` + `.sha256`.
3. Restore-test onto a spare SD card and re-run `slice_08_verify.sh` (`V8.01`–`V8.04`) to certify the backup before graduation day!

---

## 6. Definition of Done (Brain 1 Complete — `100%`)

* [ ] All 8 Slices (`01`–`08`) verified green.
* [ ] Cold boot to live cart UI works offline in `< 30 s` (`V8.01`).
* [ ] Sustained soak test passes with `throttled=0x0` (`V8.04`).
* [ ] Full 3-tier E2E Happy Path & Fault Matrix signed off (`V8.05`–`V8.06`).
* [ ] `sare-rpi5-golden-v2.0-prod.img.xz` archived and restore-verified.
* [ ] Update [00_PROGRESS_AND_SLICES_ROADMAP.md](00_PROGRESS_AND_SLICES_ROADMAP.md) and [SARE-CART-CONTROL 00 Overview](../../SARE-CART-CONTROL/Docs/00_PROJECT_OVERVIEW_AND_PROGRESS.md) to **100%**.
