# 02 — Software Architecture, FreeRTOS Design & State Machine

> **Source Files:** [sare_cart_app.h](../Core/Inc/APP/sare_cart_app.h) · [sare_cart_app.c](../Core/Src/APP/sare_cart_app.c) · [freertos.c](../Core/Src/freertos.c) · [FreeRTOSConfig.h](../Core/Inc/FreeRTOSConfig.h) · [main.c](../Core/Src/main.c)

---

## 1. Strict 3-Layer Firmware Architecture

Every source file adheres strictly to downward-only layer dependencies:

```text
┌─────────────────────────────────────────────────────────────┐
│ APP LAYER                                                   │
│   main.c/.h, freertos.c, sare_cart_app.c/.h                 │
│   Calls ECUAL APIs only via ecual_init.h                    │
└─────────────────────────────┬───────────────────────────────┘
                              │
┌─────────────────────────────▼───────────────────────────────┐
│ ECUAL LAYER                                                 │
│   ecual_init.c/.h (single gateway owning all driver structs)│
│   SIM7600EH/ · Hx711/ · NFC/ · RGB_LED/ · Buzzer/ ·         │
│   Button/ · Battery/                                        │
└─────────────────────────────┬───────────────────────────────┘
                              │
┌─────────────────────────────▼───────────────────────────────┐
│ MCAL LAYER & HAL                                            │
│   mcal_std_types.h + Drivers/STM32F4xx_HAL_Driver + CMSIS   │
└─────────────────────────────────────────────────────────────┘
```

**Architecture Guarantees:**
* `APP` never touches raw HX711 pins, PN532 SPI registers, or SIM7600 NMEA buffers directly — it calls only `ecual_*` APIs.
* Every external sensor/actuator struct instance (`m_hx711`, `m_nfc`, `m_rgb_led`, `m_buzzer`, `m_button`, `m_battery`) lives privately inside [ecual_init.c](../Core/Src/ECUAL/ecual_init.c).
* Boot order in [main.c](../Core/Src/main.c#L102-L126):
  1. `HAL_Init()` $\rightarrow$ `SystemClock_Config()` (`84 MHz`).
  2. `MX_GPIO_Init()`, `MX_USART2_UART_Init()`, `MX_ADC1_Init()`.
  3. `ecual_init()` (`< 50 ms`, `auto_power_on = false` so GNSS AT sequences don't block USB boot).
  4. Print `[SARE-CART RTOS] Booting @ 84MHz | ...` over `USART2`.
  5. `osKernelInitialize()` $\rightarrow$ `MX_FREERTOS_Init()` $\rightarrow$ `osKernelStart()`.

---

## 2. FreeRTOS Kernel Configuration ([FreeRTOSConfig.h](../Core/Inc/FreeRTOSConfig.h))

| Parameter | Configured Value | Purpose |
|---|---|---|
| Kernel Version | `FreeRTOS V10.3.1` (`CMSIS-RTOS v2`) | Standard CubeMX RTOS middleware |
| Preemption | Enabled (`configUSE_PREEMPTION = 1`) | High-priority USB RX/Controller preempt sensor polling |
| Tick Frequency (`configTICK_RATE_HZ`) | **`1000 Hz` (`1 ms` tick)** | Precise `osDelay()`, button debounce, blink patterns |
| Heap Allocator (`USE_FreeRTOS_HEAP_4`) | **`20480` bytes (`20 KB`)** | Dynamic task stacks, queues, mutex, software timers |
| Stack Overflow Protection | **`Method 2` (`configCHECK_FOR_STACK_OVERFLOW = 2`)** | Halts in `vApplicationStackOverflowHook()` if any stack overflows |
| HAL Timebase | **`TIM11`** (IRQ priority `15`) | Isolates `HAL_GetTick()` from RTOS SysTick |
| Max Syscall Interrupt Priority | **`5`** | Matches `OTG_FS_IRQn = 5` |
| Software Timers | Enabled (`prio = 2`, `queue = 10`, `stack = 256 words`) | Drives `3.5 s` temp feedback & `3 min` post-paid auto-reset |

---

## 3. RTOS Tasks, Priorities & Ownership

### Task Initialization Handoff ([freertos.c](../Core/Src/freertos.c#L109-L137))
`MX_FREERTOS_Init()` creates `defaultTask` and calls `sare_rtos_init()`. Inside `StartDefaultTask()`, `MX_USB_DEVICE_Init()` initializes `USB_OTG_FS` cleanly after the kernel starts, calls `sare_usb_device_ready_notify()` to release `UsbRxTask`, and exits (`osThreadExit()`), freeing its runtime CPU.

### Worker Task Table ([sare_cart_app.c](../Core/Src/APP/sare_cart_app.c#L235-L263))

| Task Name | Priority | Stack Size | Rate / Wakeup | Sole Peripheral / Resource Ownership |
|---|---|---|---|---|
| **`UsbRxTask`** | `osPriorityHigh` | `2048 B` (`512×4`) | ISR flag `0x0001` or `250 ms` timeout | Reads USB CDC RX ring buffer; emits `$EVT,BOOT`; parses `CMD:...` lines |
| **`UsbTxTask`** | `osPriorityAboveNormal` | `1536 B` (`384×4`) | Blocks on `s_usb_tx_queue` | Exclusive USB CDC TX (`CDC_Transmit_FS` w/ `25×2ms` busy retry) + `USART2` debug mirror |
| **`AppCtrlTask`** | `osPriorityAboveNormal` | `2048 B` (`512×4`) | `s_app_evt_queue` (`100 ms` timeout) | Central SARE FSM, strict command state guards, `1.2s` theft siren loop, `500ms` `$TLM` publish |
| **`LoadCellTask`** | `osPriorityAboveNormal` | `1280 B` (`320×4`) | `450 ms` startup delay, then `25 ms` loop | Sole owner of both `HX711` shelves (`PB0/1` & `PB12/13`): startup tare, `TARE`/`CAL` flags, independent filtering & per-shelf `>= 5g` delta |
| **`NfcTask`** | `osPriorityNormal` | `1280 B` (`320×4`) | `200 ms` poll loop | Sole owner of `PN532 SPI1`: card polling (`2500 ms` same-card cooldown) & `3000 ms` hot-plug re-init |
| **`GpsBatTask`** | `osPriorityNormal` | `1792 B` (`448×4`) | `50 ms` loop | Sole owner of `SIM7600 USART1` (`1s` delayed power-on, async GNSS task, `3s` theft check) & `PA0 ADC1` (`2s` battery poll) |
| **`ActuatorTask`** | `osPriorityNormal` | `1280 B` (`320×4`) | `15 ms` tick loop | Sole owner of `RGB TIM4` PWM/blink, `Buzzer` melody sequencer, and `PC13` button handler (`STAFF_CALL`) |

> **Hardware Contention Guarantee:** Each hardware bus (`SPI1`, `USART1`, `HX711 GPIO`, `TIM4`, `Buzzer/Button`, `USB_OTG_FS`) is owned by **exactly one task**. Tasks never call each other's hardware drivers; all communication uses FreeRTOS queues, thread flags, and mutex-guarded state `s_shared`.

---

## 4. Inter-Task Communication (IPC) Primitives

| Primitive | Type / Capacity | Writers $\rightarrow$ Reader | Purpose |
|---|---|---|---|
| `s_app_evt_queue` | Queue (`16 × sizeof(app_event_t)`) | `UsbRxTask`, `LoadCellTask`, `NfcTask`, `GpsBatTask`, `ActuatorTask`, Software Timers $\rightarrow$ `AppCtrlTask` | Serializes all sensor events, button presses, timer expirations, and RPi commands into the FSM |
| `s_usb_tx_queue` | Queue (`8 × 260 B`) | `AppCtrlTask`, `UsbRxTask` $\rightarrow$ `UsbTxTask` | Thread-safe outgoing USB CDC + UART2 serialization (`SARE_USB_TX_MSG_MAX_LEN = 256`) |
| `s_actuator_queue` | Queue (`10 × sizeof(actuator_cmd_t)`) | `AppCtrlTask` $\rightarrow$ `ActuatorTask` | Asynchronous LED pattern and buzzer preset changes |
| `s_state_mutex` | Mutex (`StateMutex`) | `LoadCellTask`, `NfcTask`, `GpsBatTask`, `AppCtrlTask`, `UsbRxTask` | Protects reads/writes of `s_shared` (`publish_telemetry_frame`, battery enable, cal target, sensor status) |
| `s_usb_rx_tid` Flag | Thread Flag `0x0001` | `CDC_Receive_FS()` ISR $\rightarrow$ `UsbRxTask` | Zero-latency wake on USB OUT packet arrival |
| `s_loadcell_tid` Flags | `0x01` (`TARE_1`), `0x02` (`TARE_2`), `0x04` (`CAL_1`), `0x08` (`CAL_2`) | `UsbRxTask`, `AppCtrlTask` $\rightarrow$ `LoadCellTask` | Asynchronous per-shelf or dual scale tare (boot/dock/3-min/manual) & calibration |
| `s_temp_fb_timer` | One-shot Software Timer (`3500 ms`) | Timer Daemon $\rightarrow$ `AppCtrlTask` | Auto-returns `ITEM_OK` (Green) or `CAM_RETRY` (Orange) back to `SHOPPING` (Yellow) |
| `s_post_paid_timer` | One-shot Software Timer (`180000 ms`) | Timer Daemon $\rightarrow$ `AppCtrlTask` | Auto-resets `PAID_WAIT_3M` (Blue) to `IDLE_WAIT_NFC` (White) + auto-tare after 3 minutes |

---

## 5. Cart State Machine (FSM) & Visual Priority

### State Diagram

```mermaid
stateDiagram-v2
    [*] --> IDLE_WAIT_NFC : "Boot / WHITE_BLINK"
    IDLE_WAIT_NFC --> WAIT_POS : "NFC Scanned\n(NFC_READ chime)"
    WAIT_POS --> WAIT_POS : "New NFC Swapped"
    WAIT_POS --> SHOPPING : "CMD:POS_OK ONLY\n(CART_READY chime)"

    SHOPPING --> ITEM_OK : "CMD:ITEM_OK\n(GREEN_BLINK 3.5s)"
    ITEM_OK --> SHOPPING : "3.5s Timer\n(YELLOW_BLINK)"

    SHOPPING --> CAM_RETRY : "CMD:CAM_RETRY / CAM_ERR\n(ORANGE_BLINK 3.5s)"
    CAM_RETRY --> SHOPPING : "3.5s Timer\n(YELLOW_BLINK)"

    SHOPPING --> SHOPPING : "CMD:ITEM_REMOVED\n(Descending chime)"

    SHOPPING --> PAID_WAIT_3M : "CMD:PAID / CHECKOUT\n(BLUE_BLINK, 3m Timer)"
    ITEM_OK --> PAID_WAIT_3M : "CMD:PAID / CHECKOUT"
    CAM_RETRY --> PAID_WAIT_3M : "CMD:PAID / CHECKOUT"

    PAID_WAIT_3M --> IDLE_WAIT_NFC : "3-Min Timeout\n(Auto-Tare + $EVT,DOCK_RESET)"
    PAID_WAIT_3M --> IDLE_WAIT_NFC : "CMD:DOCKED\n(Auto-Tare)"

    note right of IDLE_WAIT_NFC
      CMD:DOCKED or CMD:RESET
      allowed from any state
    end note
```

### Strict Command State Validation Rules
Implemented in [app_ctrl_task_entry()](../Core/Src/APP/sare_cart_app.c#L638-L700) to prevent out-of-order execution:

| Command | Accepted States | Rejected Response | Rejected Side Effect |
|---|---|---|---|
| `CMD:POS_OK` | **`WAIT_POS` only** | In `IDLE_WAIT_NFC`: `$ERR,POS_OK,NO_NFC`<br>Other states: `$ERR,POS_OK,STATE` | Plays `CART_ERROR` buzzer; LED/state unchanged |
| `CMD:ITEM_OK` | `SHOPPING`, `ITEM_OK`, `CAM_RETRY` | `$ERR,ITEM_OK,STATE` | Plays `CART_ERROR`; ignores command |
| `CMD:ITEM_REMOVED` | `SHOPPING`, `ITEM_OK`, `CAM_RETRY` | `$ERR,ITEM_REMOVED,STATE` | Plays `CART_ERROR`; ignores command |
| `CMD:CAM_RETRY` / `CAM_ERR` | `SHOPPING`, `ITEM_OK`, `CAM_RETRY` | `$ERR,CAM_RETRY,STATE` | Plays `CART_ERROR`; ignores command |
| `CMD:PAID` / `CHECKOUT` | `SHOPPING`, `ITEM_OK`, `CAM_RETRY` | `$ERR,PAID,STATE` | Plays `CART_ERROR`; ignores command |
| `CMD:DOCKED` / `RESET` | **Any state** | — | Always recovers cleanly to `IDLE_WAIT_NFC` |

### LED Visual Priority Hierarchy ([apply_visual_state()](../Core/Src/APP/sare_cart_app.c#L515-L572))

| Priority | Condition | Color & Blink Pattern | Pattern Timing (`rgb_led.c`) |
|---|---|---|---|
| **1 (Highest)** | `led_override == true` (`CMD:LED=...`) | Manual command selection | Custom / until `CMD:LED=AUTO` |
| **2** | `theft_active == true` (`GPS` or `CMD:THEFT_ON`) | **`RED_FAST`** + `1.2s` Siren | `260 ms` cycle (`130 ms` ON / `130 ms` OFF) |
| **3** | `CART_STATE_ITEM_OK` (`3.5 s`) | **`GREEN_BLINK`** (Fast) | `260 ms` cycle (`130 ms` ON / `130 ms` OFF) |
| **3** | `CART_STATE_CAMERA_CONFUSED` (`3.5 s`) | **`ORANGE_BLINK`** (Double) | `1000 ms` cycle (`2 × 120 ms` ON pulses) |
| **4** | `bat_low == true` (`PA0` or `CMD:BAT_LOW`) | **`RED_BLINK`** (Slow) | `1000 ms` cycle (`500 ms` ON / `500 ms` OFF) |
| **5 (Default)** | Normal State Color | `WHITE_BLINK` (`1000 ms`), `WHITE_FAST` (`260 ms`), `YELLOW_BLINK` (`1000 ms`), `BLUE_BLINK` (`600 ms`) | Driven hardware PWM on `TIM4` |

---

## 6. Anti-Theft GPS & Weight Event Logic

### Weight Delta Detection ([LoadCellTask](../Core/Src/APP/sare_cart_app.c#L946-L965))
* `LoadCellTask` polls both Shelf 1 (`PB0/PB1`) and Shelf 2 (`PB12/PB13`) independently inside a single `25 ms` loop, computing each shelf weight plus `TOT_MG = W1_MG + W2_MG`.
* Emits **`$EVT,WEIGHT_DELTA,SH=<1|2>,W_MG=...,DLT_MG=...,TOT_MG=...,STB=1`** for shelf `i` whenever:
  1. Shelf `i`'s HX711 filter enters settled state (`has_w[i] && stb[i] && !prev_stable[i]`).
  2. `|W_MG[i] - settled_baseline_mg[i]| >= 5000 mg` (`SARE_WEIGHT_DELTA_THRESH_MG` = **`5.0 g`**).
* Upon emitting, `settled_baseline_mg[i]` updates to `W_MG[i]`. Both positive deltas (item placed) and negative deltas (item removed) are reported to RPi 5 in all cart states (enabling per-shelf camera correlation and pre-scan anti-theft detection).

### Local GPS Geofence & Outdoor Theft ([GpsBatTask](../Core/Src/APP/sare_cart_app.c#L891-L957))
* Evaluates every `50 ms` whenever `ecual_gps_get_data()` succeeds:
  * **Trigger Condition:** `gps_data.valid == true` **AND** `sats_used >= 3` **AND** `state != CART_STATE_CHECKOUT_PAID` **AND** `is_gps_outside_geofence(lat_e6, lon_e6)`.
  * **Geofence Modes:**
    * **Unconfigured / `radius_m == 0` (Indoor Store Mode):** `is_gps_outside_geofence()` returns `true` for *any* valid outdoor 3D fix (`>= 3` sats), assuming normal indoor store roofs block satellite locks.
    * **Configured (`CMD:GEOFENCE=<lat_e6>,<lon_e6>,<radius_m>` with `radius_m > 0`):** Planar distance approximation ($dy = \Delta\text{lat}_{e6} \times 111 / 1000\text{ m}$, $dx = \Delta\text{lon}_{e6} \times 96 / 1000\text{ m}$); triggers if $dx^2 + dy^2 > R^2$.
  * **Debounce:** Condition must remain continuously true for **`>= 3000 ms`** (`SARE_THEFT_FIX_DEBOUNCE_MS`).
  * **Action:** Latches `theft_active = true`, lights `RED_FAST`, triggers repeating `1.2 s` siren, emits `$EVT,GPS,OUTDOOR_THEFT,...` (rate-limited to once per `5 s`). Cleared only via `CMD:THEFT_OFF` or `CMD:RESET`.
