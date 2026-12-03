# SARE Smart Cart — Complete Firmware Documentation

> **MCU:** STM32F401RCTx (LQFP64 · Cortex-M4F @ 84 MHz · 256 KB Flash · 64 KB SRAM)  
> **OS & Middleware:** FreeRTOS Kernel V10.3.1 (CMSIS-RTOS v2) · STM32 USB Device CDC (`FS Device Only`)  
> **Architecture:** Strict 3-Layer Embedded Design (`MCAL` $\rightarrow$ `ECUAL` $\rightarrow$ `APP`)  
> **Project Role:** Lower Real-Time Cart Controller Brain in the SARE Autonomous Anti-Theft Smart Cart System

---

## Documentation Map

| Document | Audience | Contents |
|---|---|---|
| [00 — Project Overview & Progress Report](00_PROJECT_OVERVIEW_AND_PROGRESS.md) | Full Team & Supervisors | Graduation project 3-tier overview, planned `ESP32` smart-shelf integration, and detailed HW/SW completion percentages |
| [01 — Hardware Pinout, Clock & Wiring](01_HARDWARE_PINOUT_AND_CLOCK.md) | Hardware & Firmware | Master pin map, 25 MHz HSE $\rightarrow$ 84 MHz / 48 MHz clock tree, NVIC interrupt priorities, wiring notes, battery voltage divider math |
| [02 — Software Architecture & FreeRTOS](02_ARCHITECTURE_AND_RTOS.md) | Firmware & Systems | 3-layer rules, FreeRTOS config, 7 worker tasks + `defaultTask`, IPC queues/mutex/timers, FSM diagram, strict state guards, customer & security flows |
| [03 — ECUAL Drivers Reference](03_DRIVERS_REFERENCE.md) | Firmware | Technical deep-dive into `ecual_init`, `SIM7600E-H` UART/GNSS, `HX711` Load Cell filters, `PN532` NFC SPI, `RGB LED` TIM4 PWM, `Buzzer`, `Button`, `Battery ADC` |
| [04 — USB Protocol, Build & Testing](04_USB_PROTOCOL_AND_TESTING.md) | Integration, RPi 5 & QA | USB CDC ring buffer internals, CubeMX regeneration safety rules, ARM GCC build output, step-by-step bench test playbook, Python RPi 5 simulator, troubleshooting |
| [05 — USB Protocol Commands Reference](05_USB_PROTOCOL_COMMANDS.md) | RPi 5 & STM32 Teams | Complete wire-level specification of every `CMD:...`, `$EVT,...`, `$TLM,...`, `$ACK,...`, and `$ERR,...` frame |

---

## System Overview (Two-Brain SARE Architecture)

The SARE Smart Cart splits high-level AI/commerce from deterministic hardware safety and real-time sensing across two microcomputers connected over **USB CDC (`115200 8N1`)**:

```mermaid
flowchart LR
    subgraph RPi5["Brain 1: Raspberry Pi 5 (8 GB)"]
        CAM["2x Cameras (Product Vision)"]
        BC["Barcode Scanner"]
        POS["POS Visa Reader"]
        LCD["7-inch Touch UI"]
    end

    subgraph STM32["Brain 2: STM32F401RCTx (FreeRTOS @ 84 MHz)"]
        NFC["PN532 NFC (SPI1 PA4..PA7)"]
        HX["2x HX711 Load Cells\n(Shelf 1: PB0/1 · Shelf 2: PB12/13)"]
        GPS["SIM7600E-H GPS (USART1 PA9/PA10)"]
        RGB["RGB LED Strip (TIM4 PB7..PB9)"]
        BZ["Buzzer (PB10)"]
        BTN["Help Button (EXTI PC13)"]
        BAT["Battery ADC1 (PA0)"]
    end

    RPi5 <-- "USB CDC (PA11/PA12)\n$EVT / $TLM / CMD:" --> STM32
    STM32 -- "USART2 (PA2/PA3) Mirror\nDebug Console (TX only CMD-wise)" --> TTL["USB-to-TTL / ST-Link Monitor"]
```

---

## Project Evolution Timeline (From Bare-Metal to Hardened RTOS)

### Phase 1 — Core Layer Architecture & Portable UART Transport
* Established strict 3-layer isolation in `Core/`:
  * **MCAL:** `Core/Inc/MCAL/mcal_std_types.h` (fixed-width typedefs `uint8`..`int64`, `Std_ReturnType`, register access macros).
  * **ECUAL:** Modular drivers isolated behind `Core/Inc/ECUAL/ecual_init.h` and `Core/Src/ECUAL/ecual_init.c` (`ecual_init()` + `ecual_task()`).
  * **APP:** High-level control depending only on `ECUAL/ecual_init.h`.
* Implemented **SIM7600E-H Portable UART Core** (`sim7600_port.c`, `sim7600_port.h`, `sim7600_port_cfg.h`):
  * Register-level RM0368 USART driver supporting `USART1`, `USART2`, or `USART6` without requiring CubeMX `HAL_UART` handles.
  * Live RCC clock calculation for exact `BRR` baud rate + DS9716 Rev 11 LQFP64 pin validation + cross-instance pin ownership tracking + IRQ-driven RX ring buffer.

### Phase 2 — Sensor Drivers (GPS, Load Cell, NFC)
* **`sim7600_gps` (`SIM7600EH/sim7600_gps.c`):**
  * Non-blocking NMEA line assembler & XOR checksum validator supporting `$GP..`/`$GN..`/`$GL..`/`$BD..`/`$GA..` talkers across `GGA`, `RMC`, `GLL`, `VTG`, `GSV`, plus native SIMCom `+CGPSINFO:` AT response parsing.
  * Fixed-point telemetry (`lat_e6`/`lon_e6` micro-degrees, `alt_cm`, `speed_ckmh`, `hdop_cd`), bound to **`USART1` (`PA9` TX / `PA10` RX, `115200 8N1`)** with a `1024 B` RX buffer so `USART2` (`PA2/PA3`) stayed free for host debug output.
* **`hx711` (`Hx711/hx711.c`):**
  * DWT cycle-counter microsecond bit-banged 24-bit ADC driver (`PB0 = SCK`, `PB1 = DOUT`, Channel A gain `128`, default calibration `122500 counts/kg`) with IRQ masking during the 24-bit clock burst (`< 60 us` power-down guard).
  * Multi-stage DSP filtering: 7-sample Olympic Trimmed-Mean impulse filter $\rightarrow$ adaptive dual-rate EMA (`3000 mg` snap, `1500 mg` fast track) $\rightarrow$ anti-creep stability engine (`±1.5 g` zero deadband & creep band, `0.25 g` x 4-sample settle lock, Auto-Zero Tracking `1000 ms`, `0.1 g` display rounding).
* **`nfc` (`NFC/nfc.c`):**
  * PN532 SPI Mode 0 (LSB-first) driver on **`SPI1` (`PA4` CS, `PA5` SCK, `PA6` MISO, `PA7` MOSI)** at `APB2 / 16` (`5.25 MHz`).
  * Firmware verification (`IC = 0x32`), SAM normal config, non-blocking `250 ms` ISO14443A 106 kbps target polling with `1000 ms` card-removal hysteresis, plus MIFARE Classic read/write helpers.

### Phase 3 — Actuators & Power Safety Drivers
* **`rgb_led` (`RGB_LED/rgb_led.c`):**
  * Upgraded from GPIO/software toggle to **`TIM4` CH2/CH3/CH4 Hardware PWM (`PB7/PB8/PB9`)** at `~3.9 kHz` (`1 MHz` tick, `ARR = 255`, `CCR = 256` full-high fix) with zero CPU flicker under RTOS preemption.
  * Built-in 19-color palette + brightness scaling + 5 non-blocking blink patterns (`SOLID`, `BLINK_SLOW 1000ms`, `BLINK_NORMAL 600ms`, `BLINK_FAST 260ms`, `BLINK_DOUBLE`).
* **`buzzer` (`Buzzer/buzzer.c`):**
  * Supports both Active DC (`PB10`, `BUZZER_TYPE_ACTIVE`, `active_high = true`) and Passive PWM modes (`TIM2_CH3`), using `NOTE_REST` pauses so all 11 built-in cart melodies (`BOOT`, `NFC_READ`, `CART_READY`, `ITEM_ADDED`, `ITEM_REMOVED`, `CART_ERROR`, `SUCCESS`, `DOCKED`, `STAFF_CALL`, `THEFT_ALARM`, `CLICK`) sound crisp on an active buzzer.
* **`button` (`Button/button.c`):**
  * Interrupt-assisted (`EXTI15_10` on `PC13`, pull-up, active-low) push button driver with `20 ms` zero-latency lockout debounce, `1000 ms` long-press, and `250 ms` double-click detection so fast presses are never dropped between serial prints.
* **`battery` (`Battery/battery.c`):**
  * Register-level single-conversion `ADC1_IN0` (`PA0`) driver averaging `8` samples per cycle with `75/25` EMA smoothing, `3`-sample low-battery debounce, and hysteresis thresholds.

### Phase 4 — FreeRTOS Kernel & USB CDC Architecture
* Reconfigured `SARE-CART-CONTROL.ioc` (STM32CubeMX 6.18.1 / FW_F4 V1.28.3):
  * Fixed clock tree for **25 MHz HSE $\rightarrow$ `84 MHz` SYSCLK & `48 MHz` USB OTG FS**.
  * Switched HAL SysTick timebase to **`TIM11`** so SysTick belongs exclusively to FreeRTOS (`1000 Hz`).
  * Enabled **FreeRTOS CMSIS_V2** (`20 KB` Heap_4, `configCHECK_FOR_STACK_OVERFLOW = 2`), **`USB_OTG_FS Device_Only`** + **USB CDC**, **`ADC1_IN0`**, and **`OTG_FS_IRQn` NVIC priority = `5`**.
* Converted bare-metal polling loop into **7 decoupled FreeRTOS tasks** (`Core/Src/APP/sare_cart_app.c`) plus `StartDefaultTask` USB init handoff (`Core/Src/freertos.c`):
  * Implemented lock-free `512 B` USB CDC RX ring buffer & callback wakeup (`usbd_cdc_if.c`), thread-safe `UsbTxTask` with `USART2` mirror (`SARE_UART2_DEBUG_MIRROR = 1`), asynchronous `sim7600_gps_yield_ms()` RTOS hook + non-blocking `AT+CGPSINFO` loop, `NfcTask` hot-plug auto-recovery (`3000 ms`), `LoadCellTask` `5 g` (`5000 mg`) settled weight-delta detector, local indoor/geofence GPS anti-theft alarm (`>= 3` sats continuous `>= 3 s`), and `3`-minute post-payment auto-reset timer.

### Phase 5 — Strict FSM Validation & Protocol Hardening
* Audited out-of-order command handling where premature `CMD:POS_OK` jumped directly into `SHOPPING` (Yellow Blink) without an NFC card scan.
* Moved response validation for session-critical commands (`POS_OK`, `ITEM_OK`, `ITEM_REMOVED`, `CAM_RETRY`, `PAID`) into `AppCtrlTask` (`enqueue_session_cmd()`) for race-free checking against live `s_shared.state`:
  * `CMD:POS_OK` now strictly requires `CART_STATE_WAIT_POS` (rejects early calls with `$ERR,POS_OK,NO_NFC` + warning chime).
  * Shopping/payment commands (`ITEM_OK`, `ITEM_REMOVED`, `CAM_RETRY`, `PAID`) strictly require `is_shopping_active()` (`SHOPPING` / `ITEM_OK` / `CAM_RETRY`), rejecting invalid states with `$ERR,<CMD>,STATE`.
* Added full wire-level protocol documentation in [05_USB_PROTOCOL_COMMANDS.md](05_USB_PROTOCOL_COMMANDS.md) and this `Docs/` suite.

### Phase 6 — Dual-Shelf Load Cell Architecture (`Shelf 1 + Shelf 2`)
* Expanded `ecual_init` and `LoadCellTask` to drive **2 independent HX711 load cells** without spawning extra RTOS tasks:
  * **Shelf 1:** `PB0` (`PD_SCK`) / `PB1` (`DOUT`)
  * **Shelf 2:** `PB12` (`PD_SCK`) / `PB13` (`DOUT`)
* Updated telemetry and events for per-shelf visibility:
  * `$TLM` reports `W1_MG`, `W2_MG`, combined `W_MG`, `STB1/STB2`, and `HX1_OK/HX2_OK`.
  * `$EVT,WEIGHT_DELTA` reports shelf index (`SH=1|2`), per-shelf `W_MG`, signed `DLT_MG`, and combined `TOT_MG`.
  * Added per-shelf `CMD:TARE=<1|2|ALL>` and `CMD:CAL=<1|2>,<grams>` commands.

---

## Repository Directory Structure

```text
SARE-CART-CONTROL/
├── SARE-CART-CONTROL.ioc              # CubeMX project (HSE 25MHz, FreeRTOS, USB CDC, ADC1, TIM11)
├── STM32F401RCTX_FLASH.ld             # Linker script (256 KB Flash / 64 KB RAM)
├── README.md                          # Original 3-layer baseline architecture overview
├── Docs/                              # Full system documentation suite (this directory)
│   ├── README.md
│   ├── 00_PROJECT_OVERVIEW_AND_PROGRESS.md # Graduation project overview, progress %, & ESP32 shelves roadmap
│   ├── 01_HARDWARE_PINOUT_AND_CLOCK.md
│   ├── 02_ARCHITECTURE_AND_RTOS.md
│   ├── 03_DRIVERS_REFERENCE.md
│   ├── 04_USB_PROTOCOL_AND_TESTING.md
│   └── 05_USB_PROTOCOL_COMMANDS.md    # Wire-level RPi 5 <-> STM32 command/event spec
├── Core/
│   ├── Inc/
│   │   ├── FreeRTOSConfig.h           # RTOS config (1kHz tick, 20KB heap, max syscall prio 5)
│   │   ├── main.h                     # APP -> ECUAL entry header
│   │   ├── APP/sare_cart_app.h        # Cart FSM states, timeouts, protocol constants
│   │   ├── MCAL/mcal_std_types.h      # Portable types & Std_ReturnType
│   │   └── ECUAL/                     # Modular driver headers + ecual_init.h gateway
│   └── Src/
│       ├── main.c                     # 84 MHz clock init, ecual_init(), UART2 boot print, osKernelStart()
│       ├── freertos.c                 # StartDefaultTask USB init handoff + sare_rtos_init()
│       ├── adc.c                      # ADC1 PA0 clock div/4 (21 MHz) & 480-cycle sampling config
│       ├── usart.c                    # USART2 (115200 8N1) CubeMX debug UART init
│       ├── gpio.c / stm32f4xx_it.c    # CubeMX GPIO & OTG_FS / TIM11 ISRs
│       ├── APP/sare_cart_app.c        # 7 RTOS tasks, FSM, state guards, USB parser, telemetry
│       └── ECUAL/                     # All 7 sensor/actuator/battery drivers + ecual_init.c
├── USB_DEVICE/
│   ├── App/usbd_cdc_if.c/.h           # 512B RX ring buffer, CDC_Transmit_FS, 115200 8N1 line coding
│   └── Target/usbd_conf.c/.h          # PA11/PA12 USB OTG FS BSP & NVIC priority 5
├── Middlewares/                       # Third_Party/FreeRTOS & ST USB_Device_Library
└── Drivers/                           # CMSIS & STM32F4xx HAL
```
