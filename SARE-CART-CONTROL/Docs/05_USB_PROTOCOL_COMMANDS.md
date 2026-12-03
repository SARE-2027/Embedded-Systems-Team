# SARE Smart Cart — USB CDC Protocol & System Commands Reference

> **Firmware Source:** [sare_cart_app.c](../Core/Src/APP/sare_cart_app.c) · [sare_cart_app.h](../Core/Inc/APP/sare_cart_app.h) · [main.c](../Core/Src/main.c)
> **Transport:** USB CDC Virtual COM Port (`PA11` / `PA12`, `115200 8N1`)
> **Debug Mirror:** `USART2` (`PA2` TX / `PA3` RX, `115200 8N1`) mirrors all outgoing STM32 frames when `SARE_UART2_DEBUG_MIRROR = 1` (read-only; incoming commands are **only** read over USB CDC).

---

## Table of Contents

1. [Framing & Parsing Rules](#1-framing--parsing-rules)
2. [Incoming Commands (Host / RPi 5 → STM32)](#2-incoming-commands-host--rpi-5--stm32)
   - [Connection & Session Control](#21-connection--session-control)
   - [Shopping Item & Camera Feedback](#22-shopping-item--camera-feedback)
   - [Load Cell (HX711) Calibration & Tare](#23-load-cell-hx711-calibration--tare)
   - [Security, GPS Geofence & Theft Control](#24-security-gps-geofence--theft-control)
   - [Battery Monitoring Control](#25-battery-monitoring-control)
   - [Manual RGB LED Override](#26-manual-rgb-led-override)
3. [Outgoing Events (STM32 → Host / RPi 5)](#3-outgoing-events-stm32--host--rpi-5)
4. [Periodic Telemetry Frame (`$TLM`)](#4-periodic-telemetry-frame-tlm)
5. [Command Acknowledgements (`$ACK` & `$ERR`)](#5-command-acknowledgements-ack--err)
6. [Pre-RTOS UART2 Boot Banner](#6-pre-rtos-uart2-boot-banner)
7. [Cart States (`ST`) & LED Priority Rules](#7-cart-states-st--led-priority-rules)
8. [Plain-Language Command Guide & Key Behavior Notes](#8-plain-language-command-guide--key-behavior-notes)
   - [`CAM_RETRY` vs `ITEM_REMOVED` LED Behavior](#81-cam_retry-vs-item_removed-led-behavior)
   - [`DOCKED` vs `RESET` Comparison](#82-docked-vs-reset-comparison)
   - [Simplified Summary of Every System Command](#83-simplified-summary-of-every-system-command)

---

## 1. Framing & Parsing Rules

| Rule | Details |
|---|---|
| **Line Termination (RX)** | Commands must end with `\r`, `\n`, or `\r\n`. |
| **Line Termination (TX)** | Every outgoing STM32 frame ends with `\r\n`. |
| **Max Command Length** | `127` characters (`SARE_USB_RX_LINE_MAX_LEN = 128`). Longer lines are discarded. |
| **Max TX Frame Length** | `255` characters (`SARE_USB_TX_MSG_MAX_LEN = 256`). |
| **`CMD:` Prefix** | **Optional** — both `CMD:POS_OK` and `POS_OK` are accepted identically. |
| **Whitespace** | Leading spaces/tabs (`' '`, `'\t'`) are trimmed. Do **not** add trailing spaces before `\r\n`. |
| **Case Sensitivity** | All commands, color names, and pattern names are **case-sensitive UPPERCASE**. |

---

## 2. Incoming Commands (Host / RPi 5 → STM32)

### 2.1 Connection & Session Control

| Command | Alias | Response (`$ACK` / `$ERR`) | State Transition / System Action | LED & Buzzer Effect |
|---|---|---|---|---|
| `CMD:PING` | `PING` | `$ACK,PING,PONG` | Heartbeat / link verification. Allowed in any state. | None |
| `CMD:POS_OK` | `POS_OK` | Success: `$ACK,POS_OK,OK`<br>Before NFC: `$ERR,POS_OK,NO_NFC`<br>Other invalid state: `$ERR,POS_OK,STATE` | **Strict guard — accepted ONLY in `WAIT_POS`** (after NFC scan). Stops active feedback/post-paid timers and transitions to `SHOPPING` (`CART_STATE_SHOPPING_DEFAULT`). Rejected with error beep if NFC was not scanned first. | **LED:** `YELLOW_BLINK` (slow `1000 ms`)<br>**Buzzer:** `CART_READY` (`CART_ERROR` if rejected) |
| `CMD:PAID` | `CMD:CHECKOUT` | Success: `$ACK,PAID,OK`<br>Invalid state: `$ERR,PAID,STATE` | **Strict guard — accepted ONLY during active shopping** (`SHOPPING`, `ITEM_OK`, `CAM_RETRY`). Transitions to `PAID_WAIT_3M`, disables automatic GPS theft check, starts **3-minute (`180000 ms`)** auto-reset timer. | **LED:** `BLUE_BLINK` (normal `600 ms`)<br>**Buzzer:** `SUCCESS` (`CART_ERROR` if rejected) |
| `CMD:DOCKED` | `DOCKED` | `$ACK,DOCKED,OK` | Allowed in any state. Stops all timers; triggers automatic HX711 tare (`8` samples) on **both Shelf 1 and Shelf 2** and resets weight baselines; transitions to `IDLE_WAIT_NFC`. | **LED:** `WHITE_BLINK` (slow `1000 ms`)<br>**Buzzer:** `DOCKED` (return chime) |
| `CMD:RESET` | `RESET` | `$ACK,RESET,OK` | Allowed in any state. Stops all timers; clears `theft_active` and `led_override`; transitions to `IDLE_WAIT_NFC`. *(Does not tare load cell or clear `bat_low`).* | **LED:** `WHITE_BLINK` (or `RED_BLINK` if `bat_low=1`)<br>**Buzzer:** Stops siren if active |

---

### 2.2 Shopping Item & Camera Feedback

| Command | Alias | Response (`$ACK` / `$ERR`) | State Transition / System Action | LED & Buzzer Effect |
|---|---|---|---|---|
| `CMD:ITEM_OK` | `ITEM_OK` | Success: `$ACK,ITEM_OK,OK`<br>Invalid state: `$ERR,ITEM_OK,STATE` | **Strict guard — accepted ONLY during active shopping** (`SHOPPING`, `ITEM_OK`, `CAM_RETRY`). Transitions to `ITEM_OK` for **`3500 ms`**, then auto-returns to `SHOPPING`. | **LED:** `GREEN_BLINK` (fast `260 ms` for `3.5 s`)<br>**Buzzer:** `ITEM_ADDED` (`CART_ERROR` if rejected) |
| `CMD:ITEM_REMOVED` | `ITEM_REMOVED` | Success: `$ACK,ITEM_REMOVED,OK`<br>Invalid state: `$ERR,ITEM_REMOVED,STATE` | **Strict guard — accepted ONLY during active shopping** (`SHOPPING`, `ITEM_OK`, `CAM_RETRY`). Keeps current FSM state and LED unchanged. | **LED:** Unchanged<br>**Buzzer:** `ITEM_REMOVED` (`CART_ERROR` if rejected) |
| `CMD:CAM_RETRY` | `CMD:CAM_ERR` | Success: `$ACK,CAM_RETRY,OK`<br>Invalid state: `$ERR,CAM_RETRY,STATE` | **Strict guard — accepted ONLY during active shopping** (`SHOPPING`, `ITEM_OK`, `CAM_RETRY`). Transitions to `CAM_RETRY` for **`3500 ms`**, then auto-returns to `SHOPPING`. | **LED:** `ORANGE_BLINK` (double flash for `3.5 s`)<br>**Buzzer:** `CART_ERROR` (3 warning tones) |

---

### 2.3 Load Cell (HX711) Calibration & Tare (Dual Shelf)

* **Shelf 1:** `PB0` (`SCK`) / `PB1` (`DOUT`)
* **Shelf 2:** `PB12` (`SCK`) / `PB13` (`DOUT`)

| Command | Arguments / Range | Response (`$ACK` / `$ERR`) | Behavior |
|---|---|---|---|
| `CMD:TARE` | None or `=ALL` (`CMD:TARE=ALL`) | `$ACK,TARE,OK` | Signals `LoadCellTask` to tare **both Shelf 1 and Shelf 2** (`8` samples each) and reset both baselines to `0`. |
| `CMD:TARE=<shelf>` | `<shelf>`: `1` or `2` (e.g. `CMD:TARE=2`) | Success: `$ACK,TARE,OK,<shelf>`<br>Bad shelf: `$ERR,TARE,SHELF` | Tares only the specified shelf (`1` or `2`) and resets its baseline without disturbing the other shelf. |
| `CMD:CAL=<shelf>,<grams>` | `<shelf>`: `1` or `2`<br>`<grams>`: integer `1..50000` (e.g. `CMD:CAL=2,500`) | Success: `$ACK,CAL,OK,<shelf>,<grams>`<br>Bad format: `$ERR,CAL,FORMAT`<br>Bad shelf: `$ERR,CAL,SHELF`<br>Bad range: `$ERR,CAL,RANGE` | Calibrates the chosen shelf independently. First run `CMD:TARE=<shelf>` empty, place exact known weight on that shelf, then send `CMD:CAL=<shelf>,<grams>`. *(Legacy `CMD:CAL=<grams>` without shelf defaults to Shelf `1`).* |

---

### 2.4 Security, GPS Geofence & Theft Control

| Command | Arguments | Response (`$ACK` / `$ERR`) | Behavior |
|---|---|---|---|
| `CMD:THEFT_ON` | None | `$ACK,THEFT_ON,OK` | Forces `theft_active = true`. Highest-priority security alert: turns LED to `RED_FAST` (`260 ms`) and repeats `THEFT_ALARM` siren every **`1200 ms`**. |
| `CMD:THEFT_OFF` | None | `$ACK,THEFT_OFF,OK` | Clears `theft_active = false`, stops repeating siren, and restores LED to the current state pattern. |
| `CMD:GEOFENCE=<lat_e6>,<lon_e6>,<radius_m>` | `lat_e6`, `lon_e6`: `1e-6` degrees (e.g. `30044420,31235712`)<br>`radius_m`: meters (`> 0` activates fence; `0` disables radius check) | Success: `$ACK,GEOFENCE,OK`<br>Bad syntax: `$ERR,GEOFENCE,FORMAT` | Configures local GPS anti-theft perimeter:<br>• **`radius_m > 0`:** Triggers `$EVT,GPS,OUTDOOR_THEFT` if GPS has continuous `>= 3s` valid fix with `>= 3` sats outside `radius_m` (when not in `PAID_WAIT_3M`).<br>• **`radius_m = 0`:** Any continuous `>= 3s` valid 3D fix (`>= 3` sats) triggers theft (indoor-store mode). |

---

### 2.5 Battery Monitoring Control

| Command | Arguments | Response (`$ACK`) | Behavior |
|---|---|---|---|
| `CMD:BAT_LOW` | None | `$ACK,BAT_LOW,OK` | Forces `bat_low = true` and switches LED to `RED_BLINK` (slow `1000 ms`) whenever no higher-priority alert (`THEFT` / `GREEN` / `ORANGE` / `LED` override) is active. |
| `CMD:BAT_OK` | None | `$ACK,BAT_OK,OK` | Clears `bat_low = false` and restores normal state LED color. |
| `CMD:BAT_MON=<0\|1>` | `0` = Disable, `1` = Enable | `$ACK,BAT_MON,0` or `$ACK,BAT_MON,1` | Enables/disables `ADC1` (`PA0`) automatic low-battery triggering. Sending `CMD:BAT_MON=0` immediately clears `bat_low = false` (useful on bench tests when `PA0` is floating). Note: `$TLM` still prints raw `BAT_MV` and `BAT_PCT`. |

---

### 2.6 Manual RGB LED Override

| Command | Arguments | Response (`$ACK`) | Behavior |
|---|---|---|---|
| `CMD:LED=<COLOR>,<PATTERN>` | **`<COLOR>`:** `WHITE`, `YELLOW`, `GREEN`, `ORANGE`, `RED`, `BLUE`, `OFF`<br>**`<PATTERN>`** *(optional)*: `SOLID`, `SLOW` (`1000 ms`), `FAST` (`260 ms`), `DOUBLE` (`2x120 ms / 1000 ms`) | `$ACK,LED,OK` | Locks LED strip to the specified color & blink pattern regardless of cart state (`led_override = true`). Omitting `,PATTERN` uses normal `600 ms` blink (`RGB_PATTERN_BLINK_NORMAL`). Unknown color defaults to `WHITE`. |
| `CMD:LED=AUTO` | `AUTO` | `$ACK,LED,AUTO` | Disables override (`led_override = false`) and immediately restores automatic FSM/alert LED control. |

**Examples:**
```text
CMD:LED=GREEN,SOLID
CMD:LED=ORANGE,DOUBLE
CMD:LED=RED,FAST
CMD:LED=OFF
CMD:LED=AUTO
```

---

## 3. Outgoing Events (STM32 → Host / RPi 5)

Events are emitted asynchronously the moment something happens on hardware timers or worker tasks:

| Event Frame | When It Is Sent | Fields / Notes |
|---|---|---|
| `$EVT,BOOT,FW=2.0,RTOS=1,SYSCLK=84MHz` | Sent automatically once each time USB CDC enumerates/connects to host (`CDC_IsConfigured()`). | Firmware v2.0, FreeRTOS enabled, 84 MHz SYSCLK. |
| `$EVT,STATE,OLD=<st1>,NEW=<st2>` | Sent whenever the FSM changes state (`old_state != next_state`). | See [Section 7](#7-cart-states-st--led-priority-rules) for all state names. |
| `$EVT,NFC,UID=<hex>,SAK=<2hex>,ATQA=<4hex>` | Sent by `NfcTask` (every `200 ms` poll) when a card enters the field or after **`2500 ms`** cooldown if held. | Example: `$EVT,NFC,UID=04:A1:B2:C3,SAK=08,ATQA=0004`.<br>If in `IDLE_WAIT_NFC`, automatically moves cart to `WAIT_POS` and plays `NFC_READ`. |
| `$EVT,WEIGHT_DELTA,SH=<1\|2>,W_MG=<int>,DLT_MG=<int>,TOT_MG=<int>,STB=1` | Sent by `LoadCellTask` when Shelf `1` or `2` settles (`STB=1`) and `\|W_MG - baseline[shelf]\| >= 5000 mg` (`>= 5.0 g`). | `SH`: shelf number (`1` or `2`).<br>`W_MG`: weight of that shelf (`mg`).<br>`DLT_MG`: signed delta on that shelf.<br>`TOT_MG`: combined cart weight (`W1_MG + W2_MG`). |
| `$EVT,BTN,STAFF_CALL` | Sent by `ActuatorTask` when Push Button (`PC13`) triggers `CLICK` or `LONG_PRESS` (`>= 1000 ms`). | Also plays `STAFF_CALL` (two-tone ding-dong). Double-click is intentionally ignored. |
| `$EVT,BAT,LOW,MV=<uint>,PCT=<uint>` | Sent by `GpsBatTask` (sampled every `2000 ms`) when `bat_mon_enabled=1` and battery falls `<= 10600 mV` for `3` consecutive samples (`~6 s`). | Switches LED to `RED_BLINK` (slow). |
| `$EVT,BAT,OK,MV=<uint>,PCT=<uint>` | Sent when battery recovers `>= 11000 mV` (`ECUAL_BAT_RECOVER_MV`). | Restores normal state LED. |
| `$EVT,GPS,OUTDOOR_THEFT,LAT=<lat_e6>,LON=<lon_e6>,SATS=<uint>` | Sent by `GpsBatTask` when GPS has valid fix with `SATS >= 3`, outside geofence, and state `!= PAID_WAIT_3M` continuously for `>= 3000 ms`. | Latches `THEFT=1`, `RED_FAST` LED, and `1.2 s` siren. Re-emits event at most once every `5000 ms` while condition holds. |
| `$EVT,DOCK_RESET,TIMEOUT_3MIN` | Sent automatically `180000 ms` (3 min) after `CMD:PAID` if `CMD:DOCKED` was not received. | Auto-tares both HX711 shelves and transitions back to `IDLE_WAIT_NFC`. |

---

## 4. Periodic Telemetry Frame (`$TLM`)

Broadcast automatically every **`500 ms`** (`SARE_TLM_PERIOD_MS`):

```text
$TLM,ST=<state>,LED=<led>,W1_MG=<w1>,W2_MG=<w2>,W_MG=<tot>,DLT_MG=<dlt>,STB1=<0|1>,STB2=<0|1>,BAT_MV=<mv>,BAT_PCT=<pct>,BAT_LOW=<0|1>,GPS_FIX=<0|1>,SATS=<n>,LAT=<lat>,LON=<lon>,THEFT=<0|1>,NFC_OK=<0|1>,HX1_OK=<0|1>,HX2_OK=<0|1>
```

**Example Frame:**
```text
$TLM,ST=SHOPPING,LED=YELLOW_BLINK,W1_MG=250100,W2_MG=202000,W_MG=452100,DLT_MG=202000,STB1=1,STB2=1,BAT_MV=11850,BAT_PCT=72,BAT_LOW=0,GPS_FIX=0,SATS=0,LAT=0,LON=0,THEFT=0,NFC_OK=1,HX1_OK=1,HX2_OK=1
```

| Field | Type / Range | Description |
|---|---|---|
| `ST` | String enum | Current FSM state (`IDLE_WAIT_NFC`, `WAIT_POS`, `SHOPPING`, `ITEM_OK`, `CAM_RETRY`, `PAID_WAIT_3M`). |
| `LED` | String enum | Active LED state (`WHITE_BLINK`, `WHITE_FAST`, `YELLOW_BLINK`, `GREEN_BLINK`, `ORANGE_BLINK`, `RED_BLINK`, `RED_FAST`, `BLUE_BLINK`, or solid names `WHITE`/`RED`/etc.). |
| `W1_MG` | Signed `int32` | Shelf 1 filtered weight (`PB0/PB1`) in milligrams (`1000 mg = 1 g`). `0` if disconnected. |
| `W2_MG` | Signed `int32` | Shelf 2 filtered weight (`PB12/PB13`) in milligrams. `0` if disconnected. |
| `W_MG` | Signed `int32` | Combined total cart weight (`W1_MG + W2_MG`) in milligrams. |
| `DLT_MG` | Signed `int32` | Most recent triggered weight delta across either shelf (`mg`). |
| `STB1` / `STB2` | `0` or `1` | `1` = Shelf 1 / Shelf 2 HX711 reading settled/stable. |
| `BAT_MV` | `uint16` | Filtered battery voltage in millivolts (read via `ADC1 PA0`). |
| `BAT_PCT` | `0..100` | Estimated battery State of Charge (`%`). |
| `BAT_LOW` | `0` or `1` | `1` = Low battery warning active. |
| `GPS_FIX` | `0` or `1` | `1` = Valid GNSS fix (`SIM7600E-H` on `USART1 PA9/PA10`). |
| `SATS` | `uint16` | Number of satellites used in fix. |
| `LAT` / `LON` | Signed `int32` | Coordinates scaled by `10^6` (divide by `1000000.0` for decimal degrees). |
| `THEFT` | `0` or `1` | `1` = Theft alarm latched (`RED_FAST` + siren). |
| `NFC_OK` | `0` or `1` | `1` = PN532 NFC (`SPI1 PA4..PA7`) initialized & responding (auto-retries every `3 s` if `0`). |
| `HX1_OK` / `HX2_OK` | `0` or `1` | `1` = Shelf 1 (`PB0/PB1`) / Shelf 2 (`PB12/PB13`) HX711 initialized and delivering valid samples. |

---

## 5. Command Acknowledgements (`$ACK` & `$ERR`)

### Success (`$ACK`)
| Reply | Trigger Command |
|---|---|
| `$ACK,PING,PONG` | `PING` |
| `$ACK,POS_OK,OK` | `POS_OK` |
| `$ACK,ITEM_OK,OK` | `ITEM_OK` |
| `$ACK,ITEM_REMOVED,OK` | `ITEM_REMOVED` |
| `$ACK,CAM_RETRY,OK` | `CAM_RETRY` / `CAM_ERR` |
| `$ACK,PAID,OK` | `PAID` / `CHECKOUT` |
| `$ACK,DOCKED,OK` | `DOCKED` |
| `$ACK,RESET,OK` | `RESET` |
| `$ACK,TARE,OK` | `TARE` / `TARE=ALL` |
| `$ACK,TARE,OK,<shelf>` | `TARE=<1\|2>` |
| `$ACK,CAL,OK,<shelf>,<grams>` | `CAL=<shelf>,<grams>` or `CAL=<grams>` |
| `$ACK,THEFT_ON,OK` | `THEFT_ON` |
| `$ACK,THEFT_OFF,OK` | `THEFT_OFF` |
| `$ACK,BAT_LOW,OK` | `BAT_LOW` |
| `$ACK,BAT_OK,OK` | `BAT_OK` |
| `$ACK,BAT_MON,<0\|1>` | `BAT_MON=<0\|1>` |
| `$ACK,GEOFENCE,OK` | `GEOFENCE=<lat>,<lon>,<rad>` |
| `$ACK,LED,OK` | `LED=<COLOR>[,<PATTERN>]` |
| `$ACK,LED,AUTO` | `LED=AUTO` |

### Errors (`$ERR`)
| Reply | Cause |
|---|---|
| `$ERR,POS_OK,NO_NFC` | `POS_OK` sent while cart is in `IDLE_WAIT_NFC` (no NFC card scanned yet). |
| `$ERR,POS_OK,STATE` | `POS_OK` sent when cart is not in `WAIT_POS` (e.g., already `SHOPPING` or `PAID_WAIT_3M`). |
| `$ERR,ITEM_OK,STATE` | `ITEM_OK` sent when not in an active shopping state (`SHOPPING` / `ITEM_OK` / `CAM_RETRY`). |
| `$ERR,ITEM_REMOVED,STATE` | `ITEM_REMOVED` sent when not in an active shopping state. |
| `$ERR,CAM_RETRY,STATE` | `CAM_RETRY` / `CAM_ERR` sent when not in an active shopping state. |
| `$ERR,PAID,STATE` | `PAID` / `CHECKOUT` sent when not in an active shopping state. |
| `$ERR,<CMD>,BUSY` | RTOS application event queue full when enqueueing `<CMD>`. |
| `$ERR,TARE,SHELF` | Invalid shelf in `TARE=<shelf>` (must be `1`, `2`, or `ALL`). |
| `$ERR,CAL,FORMAT` | Malformed syntax in `CAL=...`. |
| `$ERR,CAL,SHELF` | Invalid shelf in `CAL=<shelf>,<grams>` (must be `1` or `2`). |
| `$ERR,CAL,RANGE` | `CAL` weight was `<= 0` or `> 50000` grams. |
| `$ERR,GEOFENCE,FORMAT` | Missing commas or invalid format in `GEOFENCE=<lat_e6>,<lon_e6>,<radius_m>`. |
| `$ERR,UNKNOWN,<cmd>` | Unrecognized command string. |

---

## 6. Pre-RTOS UART2 Boot Banner

Printed once in `main()` on **`USART2` (`PA2`, `115200 8N1`)** right before `osKernelStart()` (useful for hardware bring-up before USB enumerates):

```text
[SARE-CART RTOS] Booting @ 84MHz | GPS=OK NFC=OK HX711=OK RGB=OK BZ=OK BTN=OK BAT=OK
```

---

## 7. Cart States (`ST`) & LED Priority Rules

### FSM State Strings
| C Enum (`sare_cart_state_t`) | `$TLM` / `$EVT` String | Default LED (`LED=`) | Purpose |
|---|---|---|---|
| `CART_STATE_IDLE_WAIT_NFC` | `IDLE_WAIT_NFC` | `WHITE_BLINK` (slow `1000 ms`) | Initial state waiting for customer NFC card |
| `CART_STATE_WAIT_POS` | `WAIT_POS` | `WHITE_FAST` (fast `260 ms`) | NFC read; waiting for POS Visa authorization (`CMD:POS_OK`) |
| `CART_STATE_SHOPPING_DEFAULT` | `SHOPPING` | `YELLOW_BLINK` (slow `1000 ms`) | Active shopping session |
| `CART_STATE_ITEM_OK` | `ITEM_OK` | `GREEN_BLINK` (fast `260 ms`, `3.5 s`) | 2x Cameras + weight confirmed item added |
| `CART_STATE_CAMERA_CONFUSED` | `CAM_RETRY` | `ORANGE_BLINK` (double flash, `3.5 s`) | Camera uncertain; prompt customer to re-show item |
| `CART_STATE_CHECKOUT_PAID` | `PAID_WAIT_3M` | `BLUE_BLINK` (normal `600 ms`, `3 min`) | Auto-checkout paid; waiting for dock or 3-min reset |

### Visual LED Priority (Highest → Lowest)
1. **Manual Override (`CMD:LED=...`)** — overrides everything until `CMD:LED=AUTO` or `CMD:RESET`.
2. **Theft Alert (`THEFT=1`)** — `RED_FAST` + repeating `1.2 s` siren.
3. **Temporary Item Feedback (`ITEM_OK` / `CAM_RETRY`)** — `GREEN_BLINK` / `ORANGE_BLINK` for `3.5 s` (overrides low-battery warning so shopper still sees scan feedback).
4. **Low Battery (`BAT_LOW=1`)** — `RED_BLINK` (slow).
5. **Normal State Color** (`WHITE_BLINK`, `WHITE_FAST`, `YELLOW_BLINK`, `BLUE_BLINK`).

---

## 8. Plain-Language Command Guide & Key Behavior Notes

### 8.1 `CAM_RETRY` vs `ITEM_REMOVED` LED Behavior

* **`CMD:CAM_RETRY`** (alias `CMD:CAM_ERR`):
  * **LED:** Flashes **Orange Double-Pulse (`ORANGE_BLINK`)** for **`3.5 seconds`** (`SARE_TEMP_FEEDBACK_MS`), then automatically returns to **Yellow Slow Blink (`YELLOW_BLINK` / `SHOPPING`)**.
  * **Buzzer:** Plays **3 warning tones** (`BUZZER_MELODY_CART_ERROR`) so the customer knows the cameras could not classify the item and needs to see it again.
* **`CMD:ITEM_REMOVED`**:
  * **LED:** **Does NOT change color.** It stays on whatever shopping color is active (normally **Yellow Slow Blink `YELLOW_BLINK`**, or finishes an active 3.5 s Green/Orange feedback flash and returns to Yellow).
  * **Buzzer:** Plays a **descending two-note chime (`E6 -> C6` / `BUZZER_MELODY_ITEM_REMOVED`)** confirming the item was removed cleanly.

> *(Both commands require an active shopping session `SHOPPING` / `ITEM_OK` / `CAM_RETRY`; otherwise STM32 rejects them with `$ERR,<CMD>,STATE` + `CART_ERROR` buzz).*

---

### 8.2 `DOCKED` vs `RESET` Comparison

Both `CMD:DOCKED` and `CMD:RESET` are accepted in **any state** and return the cart to **`IDLE_WAIT_NFC` (`WHITE_BLINK`)**, but they serve different purposes:

| Aspect | `CMD:DOCKED` | `CMD:RESET` |
|---|---|---|
| **When to use** | Customer finished and returned the empty cart to the **Docking Station** | Emergency / software host reset (e.g., clear a false theft alarm or exit manual `CMD:LED=...`) |
| **Active Timers** | Stops `3.5 s` feedback & `3 min` post-paid timers | Stops `3.5 s` feedback & `3 min` post-paid timers |
| **Dual Load Cells (`HX711`)** | **Auto-tares BOTH Shelf 1 & Shelf 2** (zeros out residual weight) | **Does NOT tare** the load cells |
| **Theft Alarm (`THEFT`) & Siren** | Leaves `theft_active` untouched if latched | **Clears `theft_active = false`** and stops the repeating siren |
| **Manual LED (`CMD:LED=...`)** | Leaves `led_override` untouched if active | **Clears `led_override = false`** back to automatic FSM control |
| **Buzzer Feedback** | Plays gentle return chime (`BUZZER_MELODY_DOCKED`) | Silent (only silences siren if active) |
| **Resulting State** | **`IDLE_WAIT_NFC`** (`WHITE_BLINK`) | **`IDLE_WAIT_NFC`** (`WHITE_BLINK`, or `RED_BLINK` if `BAT_LOW=1`) |

---

### 8.3 Simplified Summary of Every System Command

> Reminder: `CMD:` prefix is optional (`CMD:PING` and `PING` behave identically).

#### A. Session & Connection
1. **`CMD:PING`** — Health check ("are you alive?"). Replies `$ACK,PING,PONG`; changes nothing.
2. **`CMD:POS_OK`** — Visa card authorized at POS. **Allowed only after NFC scan (`WAIT_POS`)**; otherwise rejected (`$ERR,POS_OK,NO_NFC`). Plays activation chime and switches LED to **Yellow (`SHOPPING`)**.
3. **`CMD:PAID`** *(or `CMD:CHECKOUT`)* — Auto-checkout payment succeeded. **Allowed only during active shopping**. Plays victory chime, switches LED to **Blue (`PAID_WAIT_3M`)**, disables GPS theft alarm for 3 minutes, and auto-resets + tares after 3 minutes if not docked earlier.
4. **`CMD:DOCKED`** — Cart returned to dock. Plays dock chime, **auto-tares both shelves**, and returns to **White (`IDLE_WAIT_NFC`)**.
5. **`CMD:RESET`** — Host/emergency reset. Stops timers, clears theft siren & manual LED override, and returns to **White (`IDLE_WAIT_NFC`)** without taring scales.

#### B. Items & Cameras *(active shopping only)*
6. **`CMD:ITEM_OK`** — Cameras + weight confirmed item added. Plays ascending chime and flashes **Green (`GREEN_BLINK`) for 3.5 s**, then returns to Yellow.
7. **`CMD:ITEM_REMOVED`** — Item taken out of cart. Plays descending chime; **LED color stays unchanged**.
8. **`CMD:CAM_RETRY`** *(or `CMD:CAM_ERR`)* — Cameras unsure; customer should re-show item. Plays warning buzz and double-flashes **Orange (`ORANGE_BLINK`) for 3.5 s**, then returns to Yellow.

#### C. Dual-Shelf Scales (`HX711`)
9. **`CMD:TARE`** *(or `CMD:TARE=ALL` / `CMD:TARE=1` / `CMD:TARE=2`)* — Zeros empty cart load cell(s) (both shelves by default, or Shelf 1 / Shelf 2 individually).
10. **`CMD:CAL=<shelf>,<grams>`** *(e.g. `CMD:CAL=2,500`, or `CMD:CAL=500` for Shelf 1)* — Calibrates a shelf using a known weight (`1..50000` g) placed after `TARE`.

#### D. Security & GPS Geofence
11. **`CMD:THEFT_ON`** — Forces theft alarm: **Red Fast Blink (`RED_FAST`)** + repeating siren every `1.2 s`.
12. **`CMD:THEFT_OFF`** — Turns off theft alarm & siren and restores normal state LED.
13. **`CMD:GEOFENCE=<lat_e6>,<lon_e6>,<radius_m>`** — Sets store center & radius in meters (`radius_m = 0` means any outdoor `>= 3s` valid GPS fix with `>= 3` sats triggers theft).

#### E. Battery Monitor (`PA0`)
14. **`CMD:BAT_LOW`** — Forces low-battery visual warning (**Red Slow Blink `RED_BLINK`**).
15. **`CMD:BAT_OK`** — Clears low-battery warning back to normal state LED.
16. **`CMD:BAT_MON=<0|1>`** — Disables (`0`) or enables (`1`) automatic `ADC1 PA0` low-battery alerts (send `0` during bench testing when `PA0` is disconnected/floating).

#### F. Manual RGB LED Control
17. **`CMD:LED=<COLOR>,<PATTERN>`** — Locks LED to a fixed color (`WHITE`, `YELLOW`, `GREEN`, `ORANGE`, `RED`, `BLUE`, `OFF`) and pattern (`SOLID`, `SLOW`, `FAST`, `DOUBLE`, or omit for `NORMAL`).
18. **`CMD:LED=AUTO`** — Releases manual lock and restores automatic state/alert LED colors.
