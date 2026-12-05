# 00 — Raspberry Pi 5 (`Brain 1`) Progress Tracker & Slices Roadmap

> **Subsystem:** `RaspberryPi-High-Level-Application/`  
> **Current Status:** `10%` Implemented — **Slice 01 Verified (`10/10` PASS) · Ready for Slice 02**  
> **Cross-System Baseline:** `Brain 2 (STM32)` firmware is at `~95% SW / ~75% HW` ([00_PROJECT_OVERVIEW_AND_PROGRESS.md](../../SARE-CART-CONTROL/Docs/00_PROJECT_OVERVIEW_AND_PROGRESS.md)) · `Tier 3 (ESP32 Shelf)` has initial HX711 bring-up in [SARE-SHELF-CONTROL](../../SARE-SHELF-CONTROL/main/main.c).

---

## 1. Execution Philosophy: Slice-Driven Install & Verify

Each Slice is designed so you never build on top of a broken foundation:

1. **Single Responsibility:** Each Slice targets one cohesive layer (OS → Kiosk + Golden Image → STM32 Serial → Cameras → Barcode/POS/DB → Web UI → Smart Shelf MQTT → E2E Hardening).
2. **Idempotent `Install` Script:** Re-running a slice's install script safely converges the Raspberry Pi to the target state without corrupting previous slices.
3. **Deterministic `Verify` Gate:** A slice is only marked **Done (`100%`)** after its verify script exits cleanly with **all** checks passing on real or explicitly mocked hardware.
4. **Two Golden Image Snapshots:**
   * **`Golden Image v1.0-base` (End of Slice 2):** Clean Headless OS + all base project dependencies + minimal localhost Kiosk shell — taken *immediately after initialization* so any bad experiment later can be rolled back in minutes.
   * **`Golden Image v2.0-prod` (End of Slice 8):** Complete, field-ready SD/NVMe image with all services, udev rules, trained model weights, DB catalog, and watchdog enabled.

---

## 2. Slice Dependency Flow

```mermaid
flowchart TB
    S1["Slice 01: Headless OS (No GUI) & Base Tools"]
    S2["Slice 02: Localhost Kiosk Shell + Golden Image v1.0-base"]
    S3["Slice 03: STM32 USB CDC Bridge (/dev/sare_stm32)"]
    S4["Slice 04: Dual CSI Cameras (Shelf 1 & 2) + AI Vision"]
    S5["Slice 05: USB Barcode (evdev), POS Visa & SQLite DB"]
    S6["Slice 06: Localhost Web Backend & 7-inch Touch UI"]
    S7["Slice 07: ESP32 Smart Shelf (MQTT) & Anti-Theft Fusion"]
    S8["Slice 08: Systemd Hardening, E2E Suite & Golden Image v2.0-prod"]

    S1 --> S2
    S2 --> S3
    S2 --> S4
    S2 --> S5
    S3 --> S6
    S4 --> S6
    S5 --> S6
    S3 --> S7
    S4 --> S7
    S6 --> S8
    S7 --> S8
```

---

## 2A. Parallel Team Execution Plan: Slices 01–03 (3 Engineers)

Slices 01, 02, and 03 can be **built and verified locally in parallel by 3 engineers** with zero file-merge conflicts, then integrated onto the physical Raspberry Pi 5 in 3 short sequential sync gates (`Sync 1 → Sync 2 → Sync 3`).

### Frozen Shared Contract (Must Not Change Across Branches)
* **OS User & Host:** `sare@sare.local` (home `/home/sare/`)
* **Runtime Root on Pi:** `/opt/sare/` (`venv/`, `config/`, `data/`, `logs/`, `models/`, `web/`, `src/`)
* **Localhost Kiosk URL:** `http://localhost` (`127.0.0.1:80`)
* **STM32 Serial Device:** Configurable via config/CLI (`--port /dev/sare_stm32` on Pi, `/dev/cu.usbmodem*` on Mac, `115200 8N1`)

### 3-Way Work Split & File Ownership

| Engineer | Slice & Git Branch | Owned Paths (Exclusive) | Parallel Work (No Blocking) | On-Pi Integration Sync Gate |
|---|---|---|---|---|
| **Engineer 1** | **Slice 01**<br>`feat/rpi-slice-01` | `Deploy/Slice 1/` (`slice_01_*`, `config_sare.txt`, `requirements-base.txt`) | Runs directly on live **RPi 5 (`sare@sare.local`)** via `ssh`/`scp` (needs only Pi + Wi-Fi). Locks `/opt/sare/venv` package versions & directory layout. | **Sync 1:** `slice_01_verify.sh` (`V1.01–V1.10`) passes on RPi 5 |
| **Engineer 2** | **Slice 02**<br>`feat/rpi-slice-02` | `scripts/slice_02_*`<br>`scripts/golden_image/*`<br>`system/systemd/sare-kiosk.service`<br>`system/chromium/*`<br>`system/nginx/sare-placeholder*`<br>`web/placeholder/` | Works **on Mac** in parallel: writes `systemd` unit, Chromium lockdown policy JSON, `nginx` config, touch placeholder HTML (`cursor: none`), bash script syntax checks (`bash -n`), and Golden Image backup/restore scripts. | **Sync 2:** After Sync 1, deploys Slice 02 to RPi 5 → passes `V2.01–V2.08` → captures & restore-tests **`Golden Image v1.0-base`** |
| **Engineer 3** | **Slice 03**<br>`feat/rpi-slice-03` | `scripts/slice_03_*`<br>`system/udev/99-sare-stm32.rules`<br>`system/config/stm32.yaml`<br>`src/stm32_bridge/*`<br>`tests/test_stm32_bridge*` | Works **on Mac + STM32 Black Pill** (or mock PTY) in parallel: builds & tests full USB CDC transport, `$EVT`/`$TLM`/`$ACK`/`$ERR` parser, 18-command dispatcher, FSM guards, and reconnect logic using `/dev/cu.usbmodem*` on macOS. | **Sync 3:** After `v1.0-base` capture, deploys Slice 03 via `scp`, connects STM32 to RPi 5 USB, passes `V3.01–V3.07` |

```mermaid
flowchart LR
    subgraph PAR["Parallel Build Phase (All 3 Start Together)"]
        E1["Engineer 1: Slice 01\n(Live RPi 5 OS & Tools)"]
        E2["Engineer 2: Slice 02\n(Mac: Kiosk Configs, Splash & Image Scripts)"]
        E3["Engineer 3: Slice 03\n(Mac + STM32/PTY: Serial Bridge & Tests)"]
    end
    E1 --> G1["Sync 1: Verify Slice 01 on Pi"]
    E2 --> G2["Sync 2: Verify Slice 02 on Pi + Capture v1.0-base"]
    G1 --> G2
    G2 --> G3["Sync 3: Deploy & Verify Slice 03 on v1.0-base Pi"]
    E3 --> G3
```

---

## 3. Master Progress Scorecard

| Slice | Title | Planned Scripts | Target Gate | Completion | Status |
|---|---|---|---|---|---|
| **Slice 01** | [Headless OS & Base Tools](01_SLICE_01_HEADLESS_OS_AND_BASE_TOOLS.md) | `Deploy/Slice 1/slice_01_install.sh`<br>`Deploy/Slice 1/slice_01_verify.sh` | OS Lite 64-bit, zero Desktop, base Python/Web/Vision/DB tools ready, power healthy | **`100%`** | **Done (`2026-12-05`)** |
| **Slice 02** | [Kiosk Display & Golden Image (`v1.0-base`)](02_SLICE_02_KIOSK_SHELL_AND_GOLDEN_IMAGE.md) | `slice_02_install.sh`<br>`slice_02_verify.sh` | 7" Touch LCD auto-boots fullscreen Chromium to `localhost` + `v1.0-base.img.xz` verified | **`0%`** | Planned |
| **Slice 03** | [STM32 USB CDC Bridge](03_SLICE_03_STM32_USB_CDC_BRIDGE.md) | `slice_03_install.sh`<br>`slice_03_verify.sh` | `/dev/sare_stm32` locked, `$TLM`/`$EVT` parsed, all 18 `CMD:` + FSM guards verified | **`0%`** | Planned |
| **Slice 04** | [Dual CSI Cameras & AI Vision](04_SLICE_04_DUAL_CSI_CAMERAS_AND_VISION.md) | `slice_04_install.sh`<br>`slice_04_verify.sh` | Both CSI Camera Module 3 sensors mapped (`SH=1`/`SH=2`) + inference within latency budget | **`0%`** | Planned |
| **Slice 05** | [Barcode, POS Visa & Local DB](05_SLICE_05_BARCODE_POS_AND_DATABASE.md) | `slice_05_install.sh`<br>`slice_05_verify.sh` | Exclusive `evdev` barcode scan, SQLite catalog lookups, POS pre-auth/checkout verified | **`0%`** | Planned |
| **Slice 06** | [Localhost Web Backend & Touch UI](06_SLICE_06_LOCALHOST_WEB_UI_AND_BACKEND.md) | `slice_06_install.sh`<br>`slice_06_verify.sh` | Localhost API/WebSocket serving live 7" Touch UI synchronized with STM32 states | **`0%`** | Planned |
| **Slice 07** | [ESP32 Smart Shelf & Anti-Theft Fusion](07_SLICE_07_SMART_SHELF_ESP32_FUSION.md) | `slice_07_install.sh`<br>`slice_07_verify.sh` | MQTT broker + `-Δw`/`+Δw` shelf correlation + concealment/mismatch alerts verified | **`0%`** | Planned |
| **Slice 08** | [E2E Hardening & Prod Image (`v2.0-prod`)](08_SLICE_08_E2E_HARDENING_AND_PROD_IMAGE.md) | `slice_08_install.sh`<br>`slice_08_verify.sh` | Full auto-boot `< 30 s`, watchdog/SD-wear tuned, E2E pass, `v2.0-prod` image verified | **`0%`** | Planned |

---

## 4. Overall Brain 1 Completion Breakdown

| Area | Weight | Current % | Notes |
|---|---|---|---|
| **OS, Tooling & Golden Image Foundation (Slices 01–02)** | `20%` | `50%` | **Slice 01 Done (`10%` overall)**; Slice 02 (Kiosk + `v1.0-base`) next |
| **Hardware Bridges: STM32, Dual CSI, Barcode, POS (Slices 03–05)** | `40%` | `0%` | Can be bench-verified incrementally as physical peripherals connect |
| **Application & Integration: Localhost UI, ESP32 Fusion, E2E (Slices 06–08)** | `40%` | `0%` | Completes autonomous cart & graduation demo readiness |
| **Total `RaspberryPi-High-Level-Application` Progress** | **`100%`** | **`10%`** | **Slice 01 Verified (`V1.01–V1.10` PASS) — Ready for Slice 02** |

---

## 5. Golden Rules Before Executing Any Slice

1. **All Dev & Ops Happen Over `SSH` & `SCP`:** Edit files on your Mac inside `Embedded-Systems-Team/`, copy them to the Pi via `scp` / `rsync` using SSH key authentication (`~/.ssh/config` alias), and execute `slice_XX_install.sh` / `slice_XX_verify.sh` remotely via `ssh`.
2. **Strict No-GUI & Kiosk Lockdown:** Never install a Desktop Environment (`PIXEL`, `LXDE`, `GNOME`, `KDE`). Keep `multi-user.target`, hide the mouse cursor completely, block browser shortcuts/OS dialogs/VT console escape, and expose **only** the fullscreen `http://localhost` touch UI to the shopper.
3. **Pin Hardware Identities Early:** Always use `udev` symlinks (`/dev/sare_stm32`, `/dev/input/sare_barcode`) and physical CSI bus paths (`cam0`/`cam1`) instead of mutable `/dev/ttyACM0` or `/dev/video0` indices.
4. **Verify Power Margin First:** Before plugging in LCD + Barcode + STM32 + Dual Cameras simultaneously, verify `vcgencmd get_throttled` returns `0x0` (no under-voltage or current-limit throttling).
5. **Update This Scorecard After Every Slice:** Record the verified commit hash, date, and Golden Image filename whenever a slice passes its `verify` gate.
