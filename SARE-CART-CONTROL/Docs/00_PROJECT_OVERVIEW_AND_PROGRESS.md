# 00 — Graduation Project Overview, Progress Report & Smart-Shelf Roadmap

> **Project Name:** SARE Smart Cart — Multi-Brain Anti-Theft Autonomous Retail System  
> **Parent Workspace:** `Embedded-Systems-Team/`  
> **Project Subdirectories:**
> * `Embedded-Systems-Team/SARE-CART-CONTROL/` — Brain 2 (`STM32F401RCT6` Low-Level Real-Time Control)
> * `Embedded-Systems-Team/RaspberryPi-High-Level-Application/` — Brain 1 (`Raspberry Pi 5` High-Level AI / POS / Barcode / Touch UI / Host App)
> **Related STM32 Docs:** [Docs Index](README.md) · [Hardware & Pinout](01_HARDWARE_PINOUT_AND_CLOCK.md) · [RTOS & FSM](02_ARCHITECTURE_AND_RTOS.md) · [Drivers](03_DRIVERS_REFERENCE.md) · [Testing](04_USB_PROTOCOL_AND_TESTING.md) · [USB Commands](05_USB_PROTOCOL_COMMANDS.md)  
> **Scope Note:** This document captures all hardware bench progress and firmware work inside `SARE-CART-CONTROL/`. When starting Brain 1 development in `Embedded-Systems-Team/RaspberryPi-High-Level-Application/`, reference this file together with `SARE-CART-CONTROL/Docs/05_USB_PROTOCOL_COMMANDS.md`.

---

## 1. Graduation Project Idea & System Architecture

**SARE Smart Cart** is an autonomous, anti-theft smart supermarket system designed to eliminate traditional checkout queues while preventing shoplifting and cart theft across every stage of the shopping trip.

Rather than overloading a single microcontroller or relying purely on cameras (which suffer from occlusion or item concealment), the graduation project distributes responsibilities across **three coordinated hardware tiers**:

```mermaid
flowchart TB
    subgraph TIER3["Tier 3 (Planned): Store Smart Shelves — ESP32 Network"]
        ESP["ESP32 Shelf Nodes + Load Cells\nDetects item picked (-Δw) or returned (+Δw)"]
    end

    subgraph TIER1["Tier 1 (RPi 5): Cart High-Level AI & Commerce Brain"]
        RPI["Raspberry Pi 5 (8 GB RAM)"]
        CAMS["2x Cameras\n(Shelf 1 & 2 Product Recognition)"]
        POS["POS Visa Reader\n(Pre-Auth & Auto-Pay)"]
        BAR["Barcode Scanner\n(Price, Calories, Info)"]
        LCD["7-inch Touch LCD\n(Cart UI & Live Cart List)"]
        RPI --- CAMS
        RPI --- POS
        RPI --- BAR
        RPI --- LCD
    end

    subgraph TIER2["Tier 2 (This Repo): STM32 Real-Time Control Brain"]
        STM["STM32F401RCT6 @ 84 MHz (FreeRTOS)"]
        NFC["PN532 NFC (Customer ID)"]
        HX1["HX711 #1 (Cart Shelf 1: PB0/PB1)"]
        HX2["HX711 #2 (Cart Shelf 2: PB12/PB13)"]
        GPS["SIM7600E-H GPS (Anti-Theft Exit)"]
        ACT["RGB LED Strip + Buzzer + Help Button"]
        BAT["Battery Monitor (ADC1 PA0)"]
        STM --- NFC
        STM --- HX1
        STM --- HX2
        STM --- GPS
        STM --- ACT
        STM --- BAT
    end

    RPI <-- "USB CDC (115200 8N1)\n$EVT / $TLM / CMD:" --> STM
    ESP -. "Wi-Fi / MQTT / Backend Sync\nShelf (-Δw) <-> Cart (+Δw)" .-> RPI
```

---

## 2. Store Smart Shelves (`ESP32`) + Dual-Shelf Cart Cross-Verification (Planned Feature)

A key upcoming addition to the graduation project is deploying **`ESP32` microcontrollers with load cells on the store display shelves**. Instead of validating weight inside the cart alone, the store achieves **closed-loop mass conservation** across both shelves:

### How the Interaction Works
1. **Customer picks up a product** (weight $\Delta w$) from a **Store Shelf (`ESP32`)**:
   * The `ESP32` on that store shelf detects a **weight decrease (`-Δw`)** and publishes the shelf ID, SKU zone, and weight drop.
2. **Customer places the product inside the Smart Cart (`STM32`)** on **either Shelf 1 (`PB0/PB1`) or Shelf 2 (`PB12/PB13`)**:
   * `LoadCellTask` on the STM32 detects the settled change (`>= 5.0 g`) on that exact shelf and immediately notifies the Raspberry Pi 5:
     ```text
     $EVT,WEIGHT_DELTA,SH=<1|2>,W_MG=<shelf_w>,DLT_MG=+<Δw>,TOT_MG=<total_w>,STB=1
     ```
   * Even if the shopper places items unevenly across two cart shelves, `$TLM` reports **`W1_MG`**, **`W2_MG`**, and combined **`W_MG`**.
3. **If the shopper puts the item back on the store shelf:**
   * Cart shelf reports a negative delta (**`DLT_MG=-Δw`**), while the store shelf `ESP32` sees a matching positive weight increase (**`+Δw`**).

### Anti-Theft Value of Triple Cross-Checking (`ESP32` + `STM32` + `2x Cameras`)
| Physical Event | Store Shelf (`ESP32`) | Cart Shelves (`STM32`) | Cart Cameras (`RPi 5`) | System Interpretation |
|---|---|---|---|---|
| Normal item pickup | $-\Delta w$ | $+\Delta w$ (on `SH=1` or `SH=2`) | Item classified | Valid item add $\rightarrow$ `CMD:ITEM_OK` (Green flash) |
| Item returned to shelf | $+\Delta w$ | $-\Delta w$ | Item removed | Valid removal $\rightarrow$ `CMD:ITEM_REMOVED` |
| Concealment / Pocketed item | $-\Delta w$ | $0$ (never entered cart) | Missing / Occluded | **Shelf shrinkage mismatch alert** |
| Unscanned item slipped into cart | $0$ / mismatch | $+\Delta w$ without `CMD:POS_OK` or without camera | Uncertain (`CMD:CAM_RETRY`) | **Orange warning + staff/audit alert** |

> **Firmware Readiness on STM32:** The `STM32` protocol already outputs per-shelf events (`SH=1|2`, `W1_MG`, `W2_MG`, `TOT_MG`), so integrating the `ESP32` shelf layer later requires **no protocol redesign** on the STM32 side.

---

## 3. Customer Flow & STM32 ↔ RPi 5 Interface Summary

* **Transport:** USB CDC Virtual COM Port (`PA11/PA12`, `115200 8N1`, lines ending in `\r` or `\n`; `CMD:` prefix optional). `USART2` (`PA2`) is a read-only debug mirror.
* **Strict Sequence Guards on STM32:**
  1. **`IDLE_WAIT_NFC` (`WHITE_BLINK` 1s):** Waiting for customer NFC card. Premature `CMD:POS_OK` is **rejected** (`$ERR,POS_OK,NO_NFC` + warning tones).
  2. **NFC Scan $\rightarrow$ `WAIT_POS` (`WHITE_FAST` 260ms):** STM32 emits `$EVT,NFC,UID=...,SAK=...,ATQA=...` and waits for RPi POS authorization.
  3. **POS Visa OK (`CMD:POS_OK`) $\rightarrow$ `SHOPPING` (`YELLOW_BLINK` 1s):** Active shopping starts.
  4. **Item Events:** STM32 emits `$EVT,WEIGHT_DELTA,SH=<1|2>,W_MG=...,DLT_MG=...,TOT_MG=...,STB=1` (`>= 5.0 g` settled). RPi responds:
     * `CMD:ITEM_OK`: **`GREEN_BLINK`** (`3.5 s`) $\rightarrow$ auto-returns to `SHOPPING`.
     * `CMD:CAM_RETRY` (`CAM_ERR`): **`ORANGE_BLINK` double flash** (`3.5 s`) + 3 warning tones $\rightarrow$ `SHOPPING`.
     * `CMD:ITEM_REMOVED`: Descending chime (LED stays unchanged).
     * Physical button (`PC13`): `$EVT,BTN,STAFF_CALL` + ding-dong.
  5. **Auto-Checkout (`CMD:PAID`) $\rightarrow$ `PAID_WAIT_3M` (`BLUE_BLINK` 600ms):** Suspends GPS theft alarm for `3 min`, then emits `$EVT,DOCK_RESET,TIMEOUT_3MIN` and auto-tares both shelves back to `IDLE_WAIT_NFC` (or immediately on `CMD:DOCKED`).
  6. **Security & Battery Overrides:** GPS fix (`>= 3` sats, `>= 3 s` outside geofence, non-paid) or `CMD:THEFT_ON` latches **`RED_FAST`** + `1.2 s` siren (`CMD:THEFT_OFF` / `CMD:RESET` clears). Low battery on `PA0` (`<= 10.6 V` under 3S config) shows **`RED_BLINK`** (`CMD:BAT_MON=0` disables during bench tests without divider).
* **Full Spec:** See [05_USB_PROTOCOL_COMMANDS.md](05_USB_PROTOCOL_COMMANDS.md) for all 18 commands, `$EVT`, `$TLM`, `$ACK`, and `$ERR` frames.

---

## 4. Completion Status & Progress Percentages

Progress is broken down transparently across the **STM32 Cart Control subsystem (`Brain 2`)** vs. **physical hardware integration observed across all 3 tiers**.

### 4.1 Summary Scorecard

| Scope | Estimated Completion | Status Summary |
|---|---|---|
| **STM32 Cart Control — Firmware & RTOS (`Brain 2` SW)** | **`~95%`** | Dual-shelf `HX711`, GPS, NFC, RGB PWM, Buzzer, EXTI Button, Battery ADC, FreeRTOS (`7` tasks), USB CDC, strict FSM guards, and full `Docs/` complete and clean-compiling (`0` warnings/errors). Pending only final hardware calibration of Shelf 2 & `PA0` battery divider tuning. |
| **STM32 Cart Control — Hardware Wiring (`Brain 2` HW)** | **`~75%`** | `7` core blocks wired & bench-verified (`STM32F401`, `HX711 #1`, `SIM7600 GPS`, `PN532 NFC`, `RGB LED`, `Buzzer`, `Button`). Pending: wiring `HX711 #2` (`PB12/PB13`), battery voltage divider on `PA0`, MOSFET LED strip stage, and mechanical cart enclosure. |
| **STM32 Cart Control — Combined Overall (`Brain 2`)** | **`~85%`** | Core real-time cart controller is operational and ready for full RPi 5 integration. |
| **Full Project Physical Hardware (All 3 Tiers Combined)** | **`~35% – 40%`** | `STM32` sensor/actuator core is mostly built (`~75%`), while `Raspberry Pi 5` (`RaspberryPi-High-Level-Application/`, `0%` physically wired) and `ESP32` store shelf nodes (`0%` built) are awaiting hardware arrival and integration. |

---

### 4.2 Component-by-Component Inventory

#### Tier 2 — `STM32F401RCT6` Cart Control (`This Repository`)

| Module | Firmware Status | Physical Hardware Status | Notes |
|---|---|---|---|
| **STM32F401 Black Pill + Clock + RTOS + USB CDC** | **100%** (Compiled & verified) | **Connected** | `25 MHz` HSE $\rightarrow$ `84 MHz` SYSCLK / `48 MHz` USB; `7` RTOS tasks + `USART2` mirror |
| **PN532 NFC (`SPI1 PA4..PA7`)** | **100%** | **Connected & Verified** | Hot-plug auto-recovery + `$EVT,NFC` |
| **HX711 Load Cell #1 — Shelf 1 (`PB0/PB1`)** | **100%** | **Connected & Verified** | Fixed `DT/SCK` wiring; 4-stage DSP filter active |
| **HX711 Load Cell #2 — Shelf 2 (`PB12/PB13`)** | **100%** | **Pending Wiring** | Firmware & pins implemented (`SH=2`, `W2_MG`, `CMD:CAL=2,<g>`); physical module pending hookup & tare/cal |
| **SIM7600E-H GPS (`USART1 PA9/PA10`)** | **100%** | **Connected** | Non-blocking RTOS AT + NMEA parser; outdoor fix & geofence test pending outside bench |
| **RGB LED Strip (`TIM4 PB7/8/9`)** | **100%** | **Connected on Bench** | Hardware PWM verified; add MOSFET driver if running a high-current 12V LED strip on cart |
| **Buzzer (`PB10`)** | **100%** | **Connected & Verified** | 11 cart melodies tuned for Active/Passive buzzers |
| **Push Button (`PC13` EXTI13)** | **100%** | **Connected & Verified** | Zero-latency lockout debounce (`20 ms`) |
| **Battery Monitor (`ADC1 PA0`)** | **90%** (Configured for 12V 3S; easily tuned for 5V) | **Pending Wiring** | Currently needs resistor divider (`10k+10k` for planned `5V 10000mAh` Power Bank or `100k+27k` for 12V 3S); use `CMD:BAT_MON=0` until wired |

#### Tier 1 — `Raspberry Pi 5` High-Level Brain (`RaspberryPi-High-Level-Application/`, Pending Arrival & Development)

| Component | Physical HW Status | SW / Integration Notes |
|---|---|---|
| Raspberry Pi 5 (8 GB) | **Not Yet Connected** | Will connect to STM32 USB-C (`PA11/PA12`) at `115200 8N1` |
| 2x Cameras (Shelf Vision) | **Not Yet Connected** | Sends `CMD:ITEM_OK` / `CMD:CAM_RETRY` / `CMD:ITEM_REMOVED` |
| POS Visa Device | **Not Yet Connected** | Sends `CMD:POS_OK` (after `$EVT,NFC`) & `CMD:PAID` at checkout |
| Barcode Scanner & 7" Touch LCD | **Not Yet Connected** | Product info UI, calories, live cart basket synced with STM32 telemetry |

#### Tier 3 — Store Smart Shelves (`ESP32`) *(Planned Addition)*

| Component | Physical HW Status | Architecture Plan |
|---|---|---|
| `ESP32` Shelf Controller(s) + Shelf Load Cells | **Planned (`0%` built)** | Monitor inventory shelf weight (`-Δw` pickup / `+Δw` return) and report wirelessly to store backend / RPi 5 for cross-validation with STM32 `W1_MG` / `W2_MG` |

---

## 5. Next Milestones (Action Plan)

1. **Finish STM32 Cart Hardware (`~85%` $\rightarrow$ `100%`):**
   * Wire Load Cell #2 (`HX711` Shelf 2) to `PB12` (`SCK`) and `PB13` (`DOUT`), then calibrate both shelves via `CMD:TARE` + `CMD:CAL=1,<g>` and `CMD:CAL=2,<g>`.
   * Finalize cart battery choice (`5V 10000mAh` Power Bank vs. `12V 3S` pack), wire the matching divider to `PA0`, and tune `ECUAL_BAT_*` in [ecual_init.c](../Core/Src/ECUAL/ecual_init.c#L51-L60).
   * Perform outdoor window/courtyard GNSS test (`CMD:GEOFENCE=...` and `THEFT` alarm verify).
2. **Develop & Integrate Raspberry Pi 5 (`RaspberryPi-High-Level-Application/`, `Brain 1` $\leftrightarrow$ `Brain 2`):**
   * Implement the RPi 5 host application under `Embedded-Systems-Team/RaspberryPi-High-Level-Application/` and connect over USB CDC using [05_USB_PROTOCOL_COMMANDS.md](05_USB_PROTOCOL_COMMANDS.md) (starting from the Python template in [04_USB_PROTOCOL_AND_TESTING.md](04_USB_PROTOCOL_AND_TESTING.md#5-python-rpi-5-simulator-script-pyserial)).
3. **Build & Link Store Shelf `ESP32` Nodes (`Tier 3`):**
   * Implement `ESP32` + `HX711` shelf firmware to publish weight deltas (`-Δw` / `+Δw`) and correlate them in real time against STM32 `$EVT,WEIGHT_DELTA` (`SH=1|2`, `DLT_MG`, `TOT_MG`) and RPi 5 camera classifications.
