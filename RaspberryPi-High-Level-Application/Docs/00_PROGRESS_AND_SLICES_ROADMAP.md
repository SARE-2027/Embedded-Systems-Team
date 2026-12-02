# 00 — Raspberry Pi 5 (`Brain 1`) Progress Tracker & Slices Roadmap

> **Subsystem:** `RaspberryPi-High-Level-Application/`  
> **Current Status:** `0%` Implemented — **Planning Complete (`8` Slices Defined)**  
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

## 3. Master Progress Scorecard

| Slice | Title | Planned Scripts | Target Gate | Completion | Status |
|---|---|---|---|---|---|
| **Slice 01** | [Headless OS & Base Tools](01_SLICE_01_HEADLESS_OS_AND_BASE_TOOLS.md) | `slice_01_install.sh`<br>`slice_01_verify.sh` | OS Lite 64-bit, zero Desktop, base Python/Web/Vision/DB tools ready, power healthy | **`0%`** | Planned |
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
| **OS, Tooling & Golden Image Foundation (Slices 01–02)** | `20%` | `0%` | Must complete first before writing application services |
| **Hardware Bridges: STM32, Dual CSI, Barcode, POS (Slices 03–05)** | `40%` | `0%` | Can be bench-verified incrementally as physical peripherals connect |
| **Application & Integration: Localhost UI, ESP32 Fusion, E2E (Slices 06–08)** | `40%` | `0%` | Completes autonomous cart & graduation demo readiness |
| **Total `RaspberryPi-High-Level-Application` Progress** | **`100%`** | **`0%`** | **Planning Phase Complete — Ready to Execute Slice 01** |

---

## 5. Golden Rules Before Executing Any Slice

1. **All Dev & Ops Happen Over `SSH` & `SCP`:** Edit files on your Mac inside `Embedded-Systems-Team/`, copy them to the Pi via `scp` / `rsync` using SSH key authentication (`~/.ssh/config` alias), and execute `slice_XX_install.sh` / `slice_XX_verify.sh` remotely via `ssh`.
2. **Strict No-GUI & Kiosk Lockdown:** Never install a Desktop Environment (`PIXEL`, `LXDE`, `GNOME`, `KDE`). Keep `multi-user.target`, hide the mouse cursor completely, block browser shortcuts/OS dialogs/VT console escape, and expose **only** the fullscreen `http://localhost` touch UI to the shopper.
3. **Pin Hardware Identities Early:** Always use `udev` symlinks (`/dev/sare_stm32`, `/dev/input/sare_barcode`) and physical CSI bus paths (`cam0`/`cam1`) instead of mutable `/dev/ttyACM0` or `/dev/video0` indices.
4. **Verify Power Margin First:** Before plugging in LCD + Barcode + STM32 + Dual Cameras simultaneously, verify `vcgencmd get_throttled` returns `0x0` (no under-voltage or current-limit throttling).
5. **Update This Scorecard After Every Slice:** Record the verified commit hash, date, and Golden Image filename whenever a slice passes its `verify` gate.
