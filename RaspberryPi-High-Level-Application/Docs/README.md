# SARE Smart Cart — Raspberry Pi 5 (`Brain 1`) Planning & Progress Docs

> **Subsystem:** `RaspberryPi-High-Level-Application/` (Brain 1 — High-Level AI, Commerce, Vision, Localhost Web UI & Store Sync)  
> **Target Hardware:** Raspberry Pi 5 (8 GB RAM) · 2x Pi Camera Module 3 (CSI) · 7" HDMI/USB Touch LCD · USB Barcode Scanner · POS Visa Reader  
> **Peer Subsystem (Brain 2):** [SARE-CART-CONTROL Docs](../../SARE-CART-CONTROL/Docs/README.md) · [Project Overview](../../SARE-CART-CONTROL/Docs/00_PROJECT_OVERVIEW_AND_PROGRESS.md) · [STM32 USB Protocol](../../SARE-CART-CONTROL/Docs/05_USB_PROTOCOL_COMMANDS.md)  
> **Hardware References:** [System Wiring Diagram](../../Documents/SID/SARE.png) · [Power Calculations](../../Documents/Power%20Calcs/Power%20Calcs.pdf) · [Initial Schematic](../../Documents/PCB-Schematic/Initial_Schematic_SARE.pdf)

---

## Purpose of This Directory

This directory defines the **slice-by-slice engineering execution plan** for `Brain 1` (`Raspberry Pi 5`).  
Every feature is broken into an isolated **Slice** built around two explicit script contracts:

1. **`Install` Script Plan (`slice_XX_install`)** — Idempotent OS configuration, package installation, udev/systemd setup, and directory scaffolding for that slice alone.
2. **`Verify` Script Plan (`slice_XX_verify`)** — Automated hardware/software smoke checks with strict Pass/Fail gates that must succeed before moving to the next slice.

### Remote-First Development & Security Model (`SSH` + `SCP` Only)
* **Developer Workflow (Mac → Raspberry Pi 5):** All development, editing, and git commits stay on your Mac. Scripts, configs, and source builds are pushed to the Pi via **`scp` / `rsync` over `ssh`** and executed remotely over **`ssh`** (zero keyboard/mouse/desktop needed on the Pi).
* **Shopper/Kiosk Isolation:** The Pi runs **Headless OS Lite (no Desktop GUI)**. When the 7" Touch LCD is active, the shopper sees **only** the fullscreen `http://localhost` Web UI — **no desktop, no mouse cursor, no browser chrome, and no path to drop into the underlying OS**.

> **Planning Stage Note:** All files in `Docs/` are architectural blueprints and verification plans. Application source code and executable scripts will be implemented slice-by-slice only after the roadmap is approved.

---

## Documentation Map

| File | Scope | Primary Focus |
|---|---|---|
| [Wi-Fi, Hotspot & SSH/SCP Guide](WIFI_AND_SSH_GUIDE.md) | **Operations Reference** | Connecting RPi 5 to any new Wi-Fi/hotspot, priority profiles, passwordless `SSH`/`SCP` & troubleshooting |
| [00 — Progress & Slices Roadmap](00_PROGRESS_AND_SLICES_ROADMAP.md) | Master Tracker | Overall progress %, slice dependency graph, Golden Image checkpoints, hardware readiness |
| [01 — Slice 01: Headless OS & Base Tools](01_SLICE_01_HEADLESS_OS_AND_BASE_TOOLS.md) | OS & Tooling | Headless OS Lite (no Desktop GUI), RPi 5 power/CSI/USB config, Python/Web/Vision/DB/MQTT tools |
| [02 — Slice 02: Kiosk Display & Golden Image](02_SLICE_02_KIOSK_SHELL_AND_GOLDEN_IMAGE.md) | Kiosk & Backup | Minimal Wayland/Chromium localhost kiosk on 7" LCD + **Golden Image (`v1.0-base`)** capture & restore test |
| [03 — Slice 03: STM32 USB CDC Bridge](03_SLICE_03_STM32_USB_CDC_BRIDGE.md) | Brain 1 ↔ Brain 2 | Persistent `udev` serial port (`/dev/sare_stm32`), protocol parser, FSM state sync with `Brain 2` |
| [04 — Slice 04: Dual CSI Cameras & Vision](04_SLICE_04_DUAL_CSI_CAMERAS_AND_VISION.md) | Shelf AI Vision | 2x Pi Camera Module 3 (`CSI0`/`CSI1` → Shelf 1/2), weight-triggered capture & classification |
| [05 — Slice 05: Barcode, POS Visa & Local DB](05_SLICE_05_BARCODE_POS_AND_DATABASE.md) | Commerce & Data | USB Barcode (`evdev` isolated grab), POS Visa pre-auth/checkout adapter, SQLite catalog |
| [06 — Slice 06: Localhost Web UI & Backend](06_SLICE_06_LOCALHOST_WEB_UI_AND_BACKEND.md) | Localhost UI | Local API + WebSocket server, 7" touch cart website synced to STM32 FSM states |
| [07 — Slice 07: ESP32 Smart Shelf Fusion](07_SLICE_07_SMART_SHELF_ESP32_FUSION.md) | Tier 3 Sync | Local MQTT sync with `SARE-SHELF-CONTROL` (`ESP32`) + triple anti-theft cross-check engine |
| [08 — Slice 08: E2E Hardening & Prod Image](08_SLICE_08_E2E_HARDENING_AND_PROD_IMAGE.md) | Production Ready | `systemd` boot chain, SD-wear/watchdog hardening, full 3-tier E2E test & **Golden Image (`v2.0-prod`)** |

---

## Brain 1 Hardware & Power Context (Verified from Project Files)

From [SARE.png](../../Documents/SID/SARE.png) and [Power Calcs.pdf](../../Documents/Power%20Calcs/Power%20Calcs.pdf):

| Peripheral | Interface to RPi 5 | Nominal / Max Current | Critical Integration Note |
|---|---|---|---|
| **Raspberry Pi 5 (8 GB)** | `5V` USB-C Power | `1200–1500 mA` / `3000 mA` (`15 W`) | If powered by a `5V/3A` power bank instead of `5V/5A` USB-PD, RPi 5 caps USB downstream ports to `600 mA` unless `usb_max_current_enable=1` is set (and total `5V` rail margin is checked). |
| **2x Pi Camera Module 3** | `CAM/DISP0` & `CAM/DISP1` (MIPI CSI) | `450 mA` / `700 mA` (pair) | Hardware-bound to `CSI0` (Shelf 1) and `CSI1` (Shelf 2) via `libcamera` / `picamera2` (`imx708`), not USB webcams. |
| **7" Touch LCD** | Micro-HDMI + USB Touch | `500 mA` / `1000 mA` | Requires KMS/DRM + Wayland minimal kiosk compositor (`cage`/`labwc`) rather than a full Desktop Environment. |
| **USB Barcode Scanner** | USB Type-A | `120 mA` / `500 mA` | Must be read via exclusive `evdev` / `udev` device node so scans never require browser input-box focus. |
| **STM32F401RCT6 (`Brain 2`)** | USB-C CDC (`PA11/PA12`) | `35–50 mA` / `80 mA` | Replaces earlier `GPIO14/15` UART plan; enumerates as `/dev/ttyACM*` (`115200 8N1`), pinned via `udev` symlink. |
| **POS Visa Reader** | USB / Serial / Network | Peripheral-dependent | Must support hardware driver mode and deterministic bench-simulator mode. |

---

## Planned Target Directory Layout (`RaspberryPi-High-Level-Application/`)

When implementation begins after planning sign-off, deliverables will follow this structure:

```text
RaspberryPi-High-Level-Application/
├── Docs/                        # This planning & verification suite
├── scripts/
│   ├── slice_01_install.sh      # Headless OS hardening & base tools
│   ├── slice_01_verify.sh       # OS, power, CSI, and tool checks
│   ├── ...                      # One install + verify pair per slice
│   └── golden_image/            # Host backup/shrink/checksum helper specs
├── system/
│   ├── boot/                    # config.txt / cmdline.txt drop-in snippets
│   ├── udev/                    # Persistent symlinks (STM32, Barcode, POS)
│   └── systemd/                 # Service units (backend, vision, mqtt, kiosk)
├── src/                         # Python backend, STM32 bridge, vision, POS, fusion
├── web/                         # Localhost Touch Website UI (offline assets)
├── models/                      # Camera classification model artifacts & labels
├── data/                        # SQLite catalog schema & seed files
└── tests/                       # Hardware-in-the-loop & simulated integration tests
```
