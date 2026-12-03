# 03 — ECUAL Drivers Deep-Dive Reference

All hardware drivers live under `Core/Src/ECUAL/` and `Core/Inc/ECUAL/`, unified behind [ecual_init.h](../Core/Inc/ECUAL/ecual_init.h) and [ecual_init.c](../Core/Src/ECUAL/ecual_init.c).

---

## 1. ECUAL Gateway (`ecual_init.c/.h`)

`ecual_init()` initializes all 7 modules cleanly without stalling boot (`auto_power_on = false` on GPS, initial RGB set to `RGB_COLOR_WHITE` / `RGB_PATTERN_BLINK_SLOW`, buzzer stopped).

| Module | Instance | Config Macro Defaults (`ecual_init.c`) | Task Runner Wrapper | Ready Check |
|---|---|---|---|---|
| GPS | SIM7600 static state | `USART1`, `PA9/PA10`, `115200`, `1024 B` RX, prio `8`, `auto_power_on=false` | `ecual_gps_task()` | `ecual_gps_is_ready()` |
| Load Cell (`2x`) | `m_hx711[2]` (`SHELF_1`, `SHELF_2`) | Shelf 1: `PB0` SCK / `PB1` DOUT<br>Shelf 2: `PB12` SCK / `PB13` DOUT<br>Both `GAIN_128`, `SCALE_CPK = 122500` | `ecual_hx711_task()` (loops all channels) | `ecual_hx711_is_ready()` / `ecual_hx711_ch_is_ready(ch)` |
| NFC | `m_nfc` | `SPI1`, `PA4` CS, `PA5` SCK, `PA6` MISO, `PA7` MOSI, `DIV_16` | `ecual_nfc_task()` | `ecual_nfc_is_ready()` |
| RGB LED | `m_rgb_led` | `PB7` R (`CH2`), `PB8` G (`CH3`), `PB9` B (`CH4`), `TIM4`, Common Cathode | `ecual_rgb_task()` | `ecual_rgb_led_is_ready()` |
| Buzzer | `m_buzzer` | `PB10`, `TIM2_CH3`, `BUZZER_TYPE_ACTIVE`, `active_high = true` | `ecual_buzzer_task()` | `ecual_buzzer_is_ready()` |
| Button | `m_button` | `PC13`, `BUTTON_ACTIVE_LOW`, `PULL_UP`, `EXTI`, prio `6`, `20/1000/250 ms` | `ecual_button_task()` | `ecual_button_is_ready()` |
| Battery | `m_battery` | `ADC1_IN0` (`PA0`), `VREF=3300`, `127/27`, `9900/10600/11000/12600 mV` | `ecual_battery_task()` | `ecual_battery_is_ready()` |

---

## 2. SIM7600E-H UART Core & GNSS Parser (`SIM7600EH/`)

### 2.1 `sim7600_port` (`sim7600_port.c/.h`)
* Register-level RM0368 UART core supporting up to 3 channels (`USART1`, `USART2`, `USART6`).
* **Factory Pin Validation (DS9716 Rev 11, LQFP64):** Prevents invalid pins (e.g., `PD5/PD6` absent on 64-pin packages) and cross-instance pin collisions at runtime.
* **Live Clock BRR Math:** Reads live RCC (`CFGR` prescalers + `PLL`) rather than assuming hardcoded frequencies.
* **IRQ RX + Stats:** Collects `rx_bytes`, `tx_bytes`, `rx_buffer_overflow`, `hw_overrun`, `hw_framing_errors`, `hw_noise_errors`, `hw_parity_errors`.
* *(Note: `sim7600_port_cfg.h` holds generic `USART2 PA2/PA3` fallback defaults; `ecual_init.c` overrides this to **`USART1 PA9/PA10`** for SARE Cart).*

### 2.2 `sim7600_gps` v2.0.0 (`sim7600_gps.c/.h`)
* **RTOS Cooperative Yield Hook:** Weak function `sim7600_gps_yield_ms(uint32 ms)` is overridden in [sare_cart_app.c](../Core/Src/APP/sare_cart_app.c#L196-L203) to call `osDelay()` when FreeRTOS is running, preventing AT waits (`AT`, `ATE0`, `AT+CGPS?`, `AT+CGPS=1,1`, `AT+CGNSTST=1`) from starving tasks.
* **Non-Blocking Runtime Task (`sim7600_gps_task()`):**
  1. Drains the `USART1` RX ring buffer via non-blocking `m_pump()` (`chunk[32]`).
  2. Polls **`AT+CGPSINFO\r\n`** every **`1000 ms`**, parsing `+CGPSINFO:` asynchronously when it arrives.
  3. If `data.timestamp_ms == 0` (no GNSS lines yet), re-issues **`AT+CGPS=1,1\r\n`** every **`10000 ms`** for automatic recovery.
* **Supported Sentences:** Talker-agnostic (`$GP`/`$GN`/`$GL`/`$BD`/`$GA`) **`GGA`**, **`RMC`**, **`GLL`**, **`VTG`**, **`GSV`** + native **`+CGPSINFO:`**, with optional strict XOR checksum filtering (`checksum_strict = true`).
* **Fixed-Point Output (`sim7600_gps_data_t`):** `lat_e6` / `lon_e6` ($\deg \times 10^6$, `~0.1 m` resolution), `alt_cm`, `speed_cknots`, `speed_ckmh`, `course_cdeg`, `hdop_cd`, `sats_used`, `sats_visible`, `fix_quality`, `valid` (`RMC == 'A'` or `+CGPSINFO` fix), `utc_time`, `utc_date`.

---

## 3. HX711 24-bit Load Cell ADC (`Hx711/hx711.c/.h`, v2.1.0)

* **Multi-Instance Dual-Shelf Architecture:** Because all filter state, calibration offset, and gain live strictly inside `hx711_t` with zero global static state, `ecual_init.c` instantiates two completely independent cells (`m_hx711[0]` on `PB0/PB1` for Shelf 1 and `m_hx711[1]` on `PB12/PB13` for Shelf 2), exposed cleanly via indexed `ecual_hx711_ch_*()` APIs alongside aggregate `ecual_hx711_tare()` and `ecual_hx711_get_weight_mg()`.
* **Low-Level Timing:** Uses ARM Cortex-M4 **`DWT->CYCCNT`** cycle counter (`1 us` pulses) with interrupts masked (`__disable_irq()`) strictly around each 24+gain-pulse bit-bang loop (`< 60 us` to guarantee the HX711 never enters power-down mode). Read timeout: `200 ms` (`10 SPS` = `100 ms/sample`).
* **Pin Access:** Atomic `BSRR`/`IDR` operations on `(SCK, DOUT)` inputs (`PB0/PB1` for Shelf 1, `PB12/PB13` for Shelf 2). Ready when `DOUT == 0` (if one shelf is disconnected, `hx711_task()` skips it immediately with zero stall).
* **4-Stage Digital Signal Processing Pipeline (`hx711_task()`):**

| Stage | Algorithm / Constants | Purpose |
|---|---|---|
| **1. Impulse Rejection** | `7`-sample sliding window (`HX711_MEDIAN_WINDOW_SIZE = 7`) **Olympic Trimmed Mean** (insertion sort $\rightarrow$ average center 3 samples) | Eliminates electrical EMI spikes and cart bump impulses |
| **2. Raw $\rightarrow$ Milligrams** | `inst_mg = (clean_raw - offset) * 1000000 / scale_cpk` (`SCALE_CPK = 122500`); auto-corrects if `clean_raw < offset` | Fixed-point `int64` scaling in `mg` (`0` floating point) |
| **3. Adaptive Dual-Rate EMA** | • `|delta| > 3000 mg`: instant snap (reset stable)<br>• `|delta| > 1500 mg`: fast `80%` new / `20%` old<br>• `<= 1500 mg`: smooth `50%` new / `50%` old | Eliminates slow ramp-up lag when items drop in while smoothing steady noise |
| **4. Anti-Creep & AZT** | • **Unloaded (`<= ±1500 mg`):** Clamps strictly to `0 mg` (`is_stable=true`) and nudges `offset` every `1000 ms` (Auto-Zero Tracking) to cancel zero drift<br>• **Loaded:** Locks `stable_weight_mg` after `4` consecutive samples within `±250 mg` (`HX711_STABLE_DELTA_MG`), holds lock within `±1500 mg` (`HX711_CREEP_BAND_MG`) to suppress strain-gauge creep<br>• Rounds output to **`100 mg` (`0.1 g`)** steps | Prevents false `WEIGHT_DELTA` triggers from mechanical creep or jitter |

---

## 4. PN532 NFC Reader (`NFC/nfc.c/.h`)

* **Bus & Frame:** Hardware `SPI1` Master Mode 0 (`CPOL=0`, `CPHA=0`, **LSB-First**), `DIV_16` (`5.25 MHz`), software `PA4` CS. Uses PN532 SPI prefix bytes (`0x01` Write, `0x02` Status Read, `0x03` Data Read) and standard `00 00 FF ... D4/D5` frames.
* **Initialization (`nfc_init()`):** Wake pulse (`CS Low 2 ms` $\rightarrow$ `High 10 ms`) $\rightarrow$ 3 attempts of `GetFirmwareVersion (0x02)` confirming `IC == 0x32` $\rightarrow$ `SAMConfiguration (0x14)` Normal Mode $\rightarrow$ `RFConfiguration (0x32)` max retries = `0x01` (fast non-blocking polls).
* **Polling & Recovery:**
  * `nfc_task()` internally rate-limits polls to every `250 ms` (`InListPassiveTarget 0x4A`, `106 kbps Type A`, `30 ms` command timeout), holding `card_present = true` for `1000 ms` past last detection to prevent brief RF drop-outs.
  * RTOS `NfcTask` calls `ecual_nfc_try_reinit()` every **`3000 ms`** if the PN532 failed boot or was hot-plugged, and applies a **`2500 ms`** repeat cooldown per UID before re-emitting `$EVT,NFC,...`.
* **MIFARE Classic APIs:** `nfc_mifare_auth`, `nfc_mifare_read_block`, `nfc_mifare_write_block` (protected against sector trailer / block 0 writes via `NFC_ALLOW_TRAILER_WRITE = 0`).

---

## 5. RGB LED Strip (`RGB_LED/rgb_led.c/.h`, v2.0.0)

* **Hardware PWM (`TIM4`):** Prescales `84 MHz` APB1 timer clock to `1 MHz` tick with `ARR = 255` (`~3.9 kHz` PWM frequency across `PB7` CH2, `PB8` CH3, `PB9` CH4). Uses `CCR = 256` (`> ARR`) for `val >= 255` so full-brightness Common Cathode channels output a glitch-free 100% duty cycle.
* **Blink Pattern Engine (`rgb_led_task()`):**

| Pattern Enum | Period | Duty Timing | Used For |
|---|---|---|---|
| `RGB_PATTERN_SOLID` | Continuous | 100% ON | `CMD:LED=<COLOR>,SOLID` |
| `RGB_PATTERN_BLINK_SLOW` | `1000 ms` | `500 ms` ON / `500 ms` OFF | `IDLE_WAIT_NFC` (White), `SHOPPING` (Yellow), `BAT_LOW` (Red) |
| `RGB_PATTERN_BLINK_NORMAL` | `600 ms` | `300 ms` ON / `300 ms` OFF | `PAID_WAIT_3M` (Blue), default `CMD:LED=<COLOR>` |
| `RGB_PATTERN_BLINK_FAST` | `260 ms` | `130 ms` ON / `130 ms` OFF | `WAIT_POS` (White), `ITEM_OK` (Green `3.5s`), `THEFT` (Red) |
| `RGB_PATTERN_BLINK_DOUBLE` | `1000 ms` | `0..120 ms` ON, `240..360 ms` ON | `CAM_RETRY` (Orange `3.5s`) |

---

## 6. Buzzer (`Buzzer/buzzer.c/.h`)

* Non-blocking 16-note melody sequencer (`buzzer_task()` serviced every `15 ms` by `ActuatorTask`). Supports `BUZZER_TYPE_ACTIVE` (pure GPIO DC `High/Low` w/ `NOTE_REST` pauses) and `BUZZER_TYPE_PASSIVE` (Hardware `TIMx` 50% square wave PWM).
* **Built-In System Presets ([buzzer.c](../Core/Src/ECUAL/Buzzer/buzzer.c#L22-L109)):**

| Preset Enum | Pattern / Notes | Event Trigger |
|---|---|---|
| `BUZZER_MELODY_BOOT` | `C5(100) -> G5(100) -> C6(160)` | `AppCtrlTask` startup |
| `BUZZER_MELODY_NFC_READ` | `E6(55) - rest(25) - G6(85)` | NFC card scanned in `IDLE_WAIT_NFC`/`WAIT_POS` |
| `BUZZER_MELODY_CART_READY` | `C5(65) - E5(65) - G5(65) - C6(150)` | Valid `CMD:POS_OK` |
| `BUZZER_MELODY_ITEM_ADDED` | `C6(70) - rest(30) - E6(110)` | Valid `CMD:ITEM_OK` |
| `BUZZER_MELODY_ITEM_REMOVED` | `E6(70) - rest(30) - C6(110)` | Valid `CMD:ITEM_REMOVED` |
| `BUZZER_MELODY_CART_ERROR` | `A4(130) - A4(130) - G4(220)` | `CMD:CAM_RETRY` OR rejected out-of-state command |
| `BUZZER_MELODY_SUCCESS` | `C5(75) - E5(75) - G5(75) - C6(220)` | Valid `CMD:PAID` |
| `BUZZER_MELODY_DOCKED` | `C6(70) - G5(70) - C5(160)` | `CMD:DOCKED` |
| `BUZZER_MELODY_STAFF_CALL` | `A5(90) - rest(45) - E6(180)` | Physical Help Button `PC13` (`CLICK`/`LONG_PRESS`) |
| `BUZZER_MELODY_THEFT_ALARM` | `A5(140) - E5(140) - A5(140) - rest(200)` | Latched theft (`1.2 s` repeat loop) |
| `BUZZER_MELODY_CLICK` | `C7(25)` | Keypress utility |

---

## 7. Push Button (`Button/button.c/.h`)

* Supports multi-instance linked list, polling or **`EXTI` dual-edge (`GPIO_MODE_IT_RISING_FALLING`)**, with weak default `EXTI0_IRQHandler`..`EXTI15_10_IRQHandler` dispatchers.
* **Lockout Debounce (`20 ms`):** Fires `PRESSED`/`RELEASED` with zero delay on first valid edge after lockout expires, preventing missed quick taps.
* **Timing (`ecual_init.c`):** `debounce_ms = 20`, `long_press_ms = 1000`, `double_click_ms = 250`. `on_button_callback()` in [sare_cart_app.c](../Core/Src/APP/sare_cart_app.c#L988) triggers `$EVT,BTN,STAFF_CALL` on **`BUTTON_EVENT_CLICK`** and **`BUTTON_EVENT_LONG_PRESS`** (ignoring `DOUBLE_CLICK` to prevent accidental double-ringing).

---

## 8. Battery ADC Monitor (`Battery/battery.c/.h`)

* Drives `ADC1` (`ADC_CHANNEL_0` on `PA0`, `ADC_CLOCK_SYNC_PCLK_DIV4` = `21 MHz`, `480`-cycle sample time) with `10 ms` per-conversion timeout.
* Averages **`8` samples** (`BATTERY_DEFAULT_SAMPLES`), converts `raw_adc` using `vref_mv = 3300` and `(div_mul / div_div)`, applies `75% old + 25% new` EMA smoothing, computes `0–100%` linear SoC across `[empty_mv, full_mv]`, and requires **`3` consecutive low samples** (`6 s` at `2000 ms` period) below `low_mv` (`10600 mV`) before raising `is_low`, clearing only above `recover_mv` (`11000 mV`).
