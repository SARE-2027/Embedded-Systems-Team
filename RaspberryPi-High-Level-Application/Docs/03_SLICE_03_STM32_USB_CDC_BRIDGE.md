# 03 — Slice 03: STM32 USB CDC Protocol Bridge (`Brain 1 ↔ Brain 2`)

> **Slice Goal:** Establish a rock-solid, deterministic USB CDC serial bridge between `Raspberry Pi 5` (`Brain 1`) and `STM32F401RCT6` (`Brain 2`), honoring 100% of the wire protocol and strict FSM guards defined in [05_USB_PROTOCOL_COMMANDS.md](../../SARE-CART-CONTROL/Docs/05_USB_PROTOCOL_COMMANDS.md).  
> **Depends On:** None for Python bridge development & Mac/STM32 testing (runs **in parallel** with Slices 01 & 02 via `/dev/cu.usbmodem*` or mock PTY); on-Pi deployment & `V3.01`–`V3.07` hardware gate runs on RPi 5 after [Slice 01](01_SLICE_01_HEADLESS_OS_AND_BASE_TOOLS.md) & [Slice 02 (`v1.0-base`)](02_SLICE_02_KIOSK_SHELL_AND_GOLDEN_IMAGE.md).  
> **Produces:** Persistent `/dev/sare_stm32` device mapping + resilient serial daemon/service + automated protocol verify suite.

---

## 1. Protocol & Hardware Interface Contract

Reference source of truth: [05_USB_PROTOCOL_COMMANDS.md](../../SARE-CART-CONTROL/Docs/05_USB_PROTOCOL_COMMANDS.md) and [04_USB_PROTOCOL_AND_TESTING.md](../../SARE-CART-CONTROL/Docs/04_USB_PROTOCOL_AND_TESTING.md).

* **Physical Link:** STM32 USB-C (`PA11/PA12`) → RPi 5 USB Type-A port (`115200 8N1`, `\r\n` terminated frames).
* **Do NOT use `GPIO14/15` (`UART`)** for commands — STM32 firmware only reads commands from USB CDC (`PA11/PA12`); `USART2 (PA2)` is a read-only debug mirror.
* **Incoming STM32 Frames (`STM32 → RPi 5`):**
  * `$EVT,BOOT,FW=2.0,RTOS=1,SYSCLK=84MHz`
  * `$EVT,STATE,OLD=<st1>,NEW=<st2>`
  * `$EVT,NFC,UID=<hex>,SAK=<2hex>,ATQA=<4hex>`
  * `$EVT,WEIGHT_DELTA,SH=<1|2>,W_MG=<int>,DLT_MG=<int>,TOT_MG=<int>,STB=1`
  * `$EVT,BTN,STAFF_CALL`
  * `$EVT,BAT,LOW,...` / `$EVT,BAT,OK,...`
  * `$EVT,GPS,OUTDOOR_THEFT,LAT=<lat>,LON=<lon>,SATS=<n>`
  * `$EVT,DOCK_RESET,TIMEOUT_3MIN`
  * `$TLM,ST=...,LED=...,W1_MG=...,W2_MG=...,W_MG=...,DLT_MG=...,STB1=...,STB2=...,BAT_MV=...,BAT_PCT=...,BAT_LOW=...,GPS_FIX=...,SATS=...,LAT=...,LON=...,THEFT=...,NFC_OK=...,HX1_OK=...,HX2_OK=...` (every `500 ms`)
  * `$ACK,...` and `$ERR,...`
* **Outgoing Commands (`RPi 5 → STM32`, all 18):**
  * Session: `CMD:PING`, `CMD:POS_OK`, `CMD:PAID` (`CHECKOUT`), `CMD:DOCKED`, `CMD:RESET`
  * Items: `CMD:ITEM_OK`, `CMD:ITEM_REMOVED`, `CMD:CAM_RETRY` (`CAM_ERR`)
  * Scales: `CMD:TARE`, `CMD:TARE=<1|2|ALL>`, `CMD:CAL=<1|2>,<grams>`
  * Security: `CMD:THEFT_ON`, `CMD:THEFT_OFF`, `CMD:GEOFENCE=<lat_e6>,<lon_e6>,<radius_m>`
  * Battery: `CMD:BAT_LOW`, `CMD:BAT_OK`, `CMD:BAT_MON=<0|1>`
  * LED Override: `CMD:LED=<COLOR>,<PATTERN>`, `CMD:LED=AUTO`

---

## 2. Architectural Design Decisions

1. **Persistent `udev` Symlink (`/dev/sare_stm32`):**
   * Linux assigns `/dev/ttyACM0`, `/dev/ttyACM1` dynamically depending on plug order (and a POS Visa reader or second serial device can collide).
   * Match STM32 USB CDC descriptors (`idVendor`, `idProduct`, `serial` / `ENV{ID_USB_INTERFACE_NUM}=="00"`) in `/etc/udev/rules.d/99-sare-stm32.rules` to create a stable symlink `/dev/sare_stm32` with `MODE="0660", GROUP="dialout"`.
2. **Thread-Safe Async Bridge Architecture:**
   * Single dedicated serial owner (async reader/writer loop) — no multiple processes opening `/dev/sare_stm32` simultaneously.
   * **Command Ack/Err Correlation:** Track pending command replies (`$ACK` / `$ERR`) with a short timeout (e.g. `500 ms`) and retry/log policy, while handling out-of-band `$EVT` and `$TLM` streams asynchronously.
   * **USB Hot-Plug & Reconnect:** Detect `SerialException` / `ENODEV` cleanly if STM32 resets or cable jiggles, back off (`1 s`), re-open `/dev/sare_stm32`, re-send `CMD:PING` + optional `CMD:BAT_MON=0` (bench flag) / `CMD:GEOFENCE=...`, and re-sync live state from `$TLM`.
   * **Bench vs Production Battery Flag:** Expose a config flag (`bench_disable_bat_mon`) so during bench testing (when `PA0` battery divider isn't wired), the bridge automatically sends `CMD:BAT_MON=0` after `$EVT,BOOT` to prevent false `BAT_LOW` red blinks.

---

## 3. Planned Deliverables

| Artifact | Purpose |
|---|---|
| `scripts/slice_03_install.sh` | Discovers connected STM32 USB VID/PID/serial, writes `/etc/udev/rules.d/99-sare-stm32.rules`, reloads `udevadm`, validates serial config file |
| `scripts/slice_03_verify.sh` | Runs live hardware-in-the-loop (or mock PTY fallback flag) protocol verification against STM32 |
| `system/udev/99-sare-stm32.rules` | Persistent symlink rule mapping STM32 CDC interface to `/dev/sare_stm32` |
| `src/stm32_bridge/` *(planned module)* | Serial transport, frame parser, FSM state mirror, command dispatcher |

---

## 4. Install Script Plan (`slice_03_install.sh`)

### Execution Steps (Idempotent Order)
1. **Detect STM32 USB CDC Descriptor:**
   * Query `lsusb` / `udevadm info` for STM32 Virtual COM Port (`0483:5740` or actual configured VID/PID in `usbd_desc.c`).
   * Fail loudly with clear wiring instructions if STM32 isn't plugged in during udev provisioning (or allow `--offline-template` mode using default ST CDC VID/PID).
2. **Install & Reload `udev` Rule:**
   * Copy `system/udev/99-sare-stm32.rules` to `/etc/udev/rules.d/`.
   * Run `udevadm control --reload-rules && udevadm trigger --subsystem-match=tty`.
3. **Verify Serial Permissions & Line Settings:**
   * Confirm no `ModemManager` interference on STM32 CDC port (`ENV{ID_MM_DEVICE_IGNORE}="1"` inside the same `udev` rule — critical on Linux so `ModemManager` doesn't probe `/dev/ttyACM*` with `AT` commands!).
4. **Write Bridge Config Template:**
   * Create `/opt/sare/config/stm32.yaml` (or `.json` / `.env`) containing port `/dev/sare_stm32`, baud `115200`, telemetry timeout threshold (`1500 ms`), and bench battery-monitor flag.

---

## 5. Verify Script Plan (`slice_03_verify.sh`)

### Verification Matrix (Pass/Fail Gates)

| Check ID | Verification Check | Action / Test | Pass Criteria |
|---|---|---|---|
| **V3.01** | Persistent `udev` Symlink | Check `ls -l /dev/sare_stm32` & `ID_MM_DEVICE_IGNORE` | Symlink exists, resolves to `ttyACM*`, group `dialout` |
| **V3.02** | Telemetry Stream Alive | Listen on `/dev/sare_stm32` for `3 s` | Receives at least `4` valid `$TLM,...` frames (`~500 ms` cadence) |
| **V3.03** | Hardware Readiness Flags | Parse `$TLM` fields `NFC_OK`, `HX1_OK`, `HX2_OK` | Reports sensor status clearly (`NFC_OK=1`, `HX1_OK=1`; flags `HX2_OK` state accurately) |
| **V3.04** | Link Heartbeat | Send `CMD:PING` | Receives `$ACK,PING,PONG` within `< 200 ms` |
| **V3.05** | Strict FSM Guard Verification | Send `CMD:RESET`, then send `CMD:POS_OK` *before* NFC | Receives `$ERR,POS_OK,NO_NFC` (proving STM32 security guard is active and parsed properly) |
| **V3.06** | Scale Tare & LED Override Test | Send `CMD:LED=BLUE,FAST`, verify `$TLM` `LED=BLUE_BLINK` / `BLUE`, then `CMD:LED=AUTO` and `CMD:TARE=1` | Receives `$ACK,LED,OK`, `$ACK,LED,AUTO`, and `$ACK,TARE,OK,1` |
| **V3.07** | Interactive / Bench Event Test | *(Interactive mode)* Tap NFC card (`$EVT,NFC`), add `> 10g` weight (`$EVT,WEIGHT_DELTA`), press `PC13` (`$EVT,BTN,STAFF_CALL`), then `CMD:DOCKED` | All expected `$EVT` frames arrive cleanly and cart returns to `IDLE_WAIT_NFC` |

---

## 6. Definition of Done (Slice 03 Gate)

* [ ] `/dev/sare_stm32` persists across reboots and USB re-plugs, ignored by `ModemManager`.
* [ ] `slice_03_verify.sh` passes `V3.01`–`V3.06` automatically (and `V3.07` during interactive bench check).
* [ ] Bridge handles USB disconnect/reconnect cleanly without crashing.
* [ ] Update [00_PROGRESS_AND_SLICES_ROADMAP.md](00_PROGRESS_AND_SLICES_ROADMAP.md) to reflect Slice 03 completion.
