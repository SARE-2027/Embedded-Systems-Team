# 04 — USB CDC Internals, Build & Bench Testing Playbook

> **Full Command & Telemetry Spec:** [05_USB_PROTOCOL_COMMANDS.md](05_USB_PROTOCOL_COMMANDS.md)  
> **USB Sources:** [usbd_cdc_if.c](../USB_DEVICE/App/usbd_cdc_if.c) · [usbd_cdc_if.h](../USB_DEVICE/App/usbd_cdc_if.h) · [usbd_conf.c](../USB_DEVICE/Target/usbd_conf.c)

---

## 1. USB CDC Implementation Internals (`usbd_cdc_if.c`)

CubeMX generates standard `USB_DEVICE/App/usbd_cdc_if.c`, extended strictly inside `USER CODE` blocks for safe RTOS usage:

| Feature | Implementation Detail | Benefit |
|---|---|---|
| **512-Byte SPSC RX Ring Buffer** | `s_cdc_rx_ring[512]` written inside `CDC_Receive_FS()` ISR, read safely by `UsbRxTask` via `CDC_ReadBytes()` | Prevents dropped commands if host sends bursts faster than task wakeups |
| **Event-Driven ISR Notification** | `CDC_RegisterRxCallback(usb_rx_isr_notify)` sets thread flag `0x0001` on `UsbRxTask` | Instant command response instead of busy polling |
| **Configured State Guard** | `CDC_IsConfigured()` verifies `hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED && pClassData != NULL` | Prevents faults/hangs when USB cable is unplugged or host hasn't opened port |
| **Safe TX Buffer Ownership** | `CDC_Transmit_FS()` validates inputs, checks `TxState == 0` (`USBD_BUSY` otherwise), and copies payload into `UserTxBufferFS[1024]` before `USBD_CDC_TransmitPacket()` | Caller stack buffers remain safe after function return; `UsbTxTask` retries `25 × 2 ms` on busy |
| **CDC Line Coding Storage** | `CDC_Control_FS()` persists 7-byte `s_line_coding` (default `115200 8N1`) for `SET_LINE_CODING` / `GET_LINE_CODING` | Clean enumeration across macOS (`cu.usbmodem*`), Linux (`ttyACM*`), and Windows COM ports |
| **Dual Debug Output** | `UsbTxTask` mirrors all `$EVT`/`$TLM`/`$ACK`/`$ERR` frames to `huart2` (`PA2`, `115200`) when `SARE_UART2_DEBUG_MIRROR = 1` | Hardware bring-up visibility even if USB CDC isn't plugged in |

---

## 2. CubeMX `.ioc` Regeneration Safety Rules

All custom firmware edits inside CubeMX-generated files are wrapped strictly inside `USER CODE BEGIN / END` markers so re-generating from `SARE-CART-CONTROL.ioc` preserves functionality:

1. **Preserve `.ioc` Hardware Settings Before Generating:**
   * `USB_OTG_FS`: `Device_Only`, **`OTG_FS_IRQn` Preemption Priority = `5`** (must be `>= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`).
   * `SYS`: Timebase Source = **`TIM11`**.
   * `RCC`: **25 MHz HSE** $\rightarrow$ `PLLM=/25`, `PLLN=x336`, `PLLP=/4` (`84 MHz`), `PLLQ=/7` (`48 MHz`).
   * `FREERTOS`: `CMSIS_V2`, `configTOTAL_HEAP_SIZE = 20480`, `configCHECK_FOR_STACK_OVERFLOW = 2`.
2. **Never Leave Custom Code Outside `USER CODE` Blocks** in `main.c`, `adc.c`, `freertos.c`, `usbd_cdc_if.c`, `usbd_cdc_if.h`.
3. **Never Re-enable CubeMX `HAL_TIM` / `HAL_SPI` / `HAL_UART1` Pin Conflicts** on `PB0/1/7/8/9/10/12/13`, `PA4..PA10`, or `PC13` — those peripherals are owned directly by ECUAL drivers at runtime.

---

## 3. Build & Toolchain Verification

Built with STM32CubeIDE's GNU Tools for STM32 (`arm-none-eabi-gcc 14.3.rel1`):

```bash
PATH="/Applications/STMicroelectronics/STM32CubeIDE.app/Contents/Eclipse/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3.rel1.macosaarch64_1.0.0.202602081740/tools/bin:/usr/bin:/bin" \
make -C Debug -j4 all
```

**Latest Verified ELF Footprint (`SARE-CART-CONTROL.elf`):**
* **`text` (Flash Code + Constants):** `94,708 B` (~36.1% of 256 KB)
* **`data` (Initialized SRAM):** `376 B`
* **`bss` (Zero-Init SRAM + 20 KB RTOS Heap + Buffers):** `33,904 B` (Static RAM total `34,280 B` / ~52.3% of 64 KB)

---

## 4. Complete Bench Test Playbook (Without RPi 5)

### Step 0 — Connect & Open USB CDC Terminal
1. Plug the **STM32 USB-C port (`PA11/PA12`)** into your computer (RPi 5 / macOS).
2. *(Optional)* Connect USB-to-TTL RX to `PA2` (`115200 8N1`) in a second terminal only if you want to watch the pre-RTOS boot banner. **Send all commands on the USB-C CDC port.**
3. On macOS, discover the USB CDC port and open it (CoolTerm w/ `CR+LF` + Local Echo, or `screen`):
   ```bash
   ls /dev/cu.usbmodem*
   screen /dev/cu.usbmodemXXXX 115200
   ```

### Step-by-Step Verification Sequence

| Step | Action / Command Sent | Expected Output & Hardware Behavior |
|---|---|---|
| **1** | Open USB CDC port | Receive `$EVT,BOOT,FW=2.0,RTOS=1,SYSCLK=84MHz`, then `$TLM,ST=IDLE_WAIT_NFC,...` every `500 ms`. Verify **`NFC_OK=1`**, **`HX1_OK=1`**, **`HX2_OK=1`**. LED flashes **White Slow (`1000 ms`)** + boot chime. |
| **2** | Send `CMD:PING` then `CMD:BAT_MON=0` | Receive `$ACK,PING,PONG` and `$ACK,BAT_MON,0` (suppresses false red low-battery warning if `PA0` battery divider isn't wired yet). |
| **3** | Send **`CMD:POS_OK`** *before* NFC *(Guard Check)* | Must be **rejected**: emits **`$ERR,POS_OK,NO_NFC`** + `CART_ERROR` buzzer. LED stays **`WHITE_BLINK`** (does NOT turn yellow). |
| **4** | Tap **NFC Card** on PN532 | Emits `$EVT,NFC,UID=...,SAK=...,ATQA=...` and `$EVT,STATE,OLD=IDLE_WAIT_NFC,NEW=WAIT_POS`. Buzzer plays `NFC_READ`; LED turns **`WHITE_FAST` (`260 ms`)**. |
| **5** | Now send **`CMD:POS_OK`** | Emits `$ACK,POS_OK,OK` and `$EVT,STATE,OLD=WAIT_POS,NEW=SHOPPING`. Buzzer plays `CART_READY`; LED turns **`YELLOW_BLINK` (`1000 ms`)**. |
| **6** | Place weight `> 10 g` on **Shelf 1** then **Shelf 2** | Emits **`$EVT,WEIGHT_DELTA,SH=1,...`** when Shelf 1 settles and **`$EVT,WEIGHT_DELTA,SH=2,...,TOT_MG=...`** when Shelf 2 settles. Verify `W1_MG`, `W2_MG`, and total `W_MG` in `$TLM`. |
| **7** | Send `CMD:ITEM_OK` | Emits `$ACK,ITEM_OK,OK` + `ITEM_ADDED` chime + **`GREEN_BLINK` (`260 ms`)** for **`3.5 s`**, then automatically emits `$EVT,STATE,OLD=ITEM_OK,NEW=SHOPPING` (**`YELLOW_BLINK`**). |
| **8** | Send `CMD:CAM_RETRY` | Emits `$ACK,CAM_RETRY,OK` + `CART_ERROR` buzz + **`ORANGE_BLINK` (double flash)** for **`3.5 s`**, then returns to `SHOPPING` (**`YELLOW_BLINK`**). |
| **9** | Remove weight, send `CMD:ITEM_REMOVED` | That shelf emits negative `$EVT,WEIGHT_DELTA,SH=...,W_MG=0,DLT_MG=-...,TOT_MG=...,STB=1`; `ITEM_REMOVED` plays descending chime. |
| **10** | Press **Button (`PC13`)** | Immediately plays `STAFF_CALL` (ding-dong) and emits **`$EVT,BTN,STAFF_CALL`**. |
| **11** | Test Dual-Shelf Scale Tare & Calibration | Empty both shelves $\rightarrow$ `CMD:TARE` (`$ACK,TARE,OK`) or `CMD:TARE=1`/`CMD:TARE=2`. Put known `500 g` weight on Shelf 1 (`CMD:CAL=1,500` $\rightarrow$ `$ACK,CAL,OK,1,500`) and Shelf 2 (`CMD:CAL=2,500` $\rightarrow$ `$ACK,CAL,OK,2,500`). |
| **12** | Test Theft & Battery Alerts | `CMD:THEFT_ON` $\rightarrow$ **`RED_FAST`** + `1.2 s` siren loop. `CMD:THEFT_OFF` restores `YELLOW_BLINK`. `CMD:BAT_LOW` $\rightarrow$ **`RED_BLINK`**; `CMD:BAT_OK` restores `YELLOW_BLINK`. |
| **13** | Send `CMD:PAID` then `CMD:DOCKED` | `CMD:PAID` plays `SUCCESS`, switches to `PAID_WAIT_3M` (**`BLUE_BLINK`** `600 ms`). Sending `CMD:DOCKED` (or waiting 3 minutes for `$EVT,DOCK_RESET,TIMEOUT_3MIN`) tares both shelves and returns to `IDLE_WAIT_NFC` (**`WHITE_BLINK`**). |
| **14** | *(Optional)* Outdoor GPS Theft Test | Move GPS antenna near window. Once `GPS_FIX=1` & `SATS>=3` for `3 s` outside `PAID_WAIT_3M`, emits `$EVT,GPS,OUTDOOR_THEFT,...` + siren. Clear with `CMD:THEFT_OFF`. |

---

## 5. Python RPi 5 Simulator Script (`pyserial`)

Install dependency once (`pip3 install pyserial`) and run this script on macOS/Linux/RPi to simulate the Raspberry Pi 5 brain talking to STM32 in real time:

```python
import serial
import time

PORT = "/dev/cu.usbmodem1101"  # Replace with: ls /dev/cu.usbmodem* (or /dev/ttyACM0 on RPi 5)
ser = serial.Serial(PORT, 115200, timeout=0.2)

time.sleep(0.5)
ser.write(b"CMD:BAT_MON=0\r\n")  # Ignore floating PA0 ADC during bench testing

print("RPi 5 Simulator Active. Tap NFC card, add weight, or press Button...")
while True:
    line = ser.readline().decode(errors="ignore").strip()
    if not line:
        continue
    print("[STM -> RPi]", line)

    if line.startswith("$EVT,NFC,"):
        print(" -> Simulating POS Visa check (2s)...")
        time.sleep(2.0)
        ser.write(b"CMD:POS_OK\r\n")

    elif line.startswith("$EVT,WEIGHT_DELTA,"):
        if "DLT_MG=-" in line:
            ser.write(b"CMD:ITEM_REMOVED\r\n")
        else:
            print(" -> Simulating 2x Camera classification (1s)...")
            time.sleep(1.0)
            ser.write(b"CMD:ITEM_OK\r\n")
```

---

## 6. Bench & Bring-Up Troubleshooting Guide

| Symptom | Root Cause | Solution |
|---|---|---|
| LED turns **`RED_BLINK`** ~6 seconds after boot (`$EVT,BAT,LOW` in log) | **`PA0` (`ADC1_IN0`) is floating** (battery voltage divider not connected) | Send **`CMD:BAT_MON=0`** over USB CDC during bench tests, or wire the divider / tie `PA0` via resistor for bench test. |
| Commands typed in Serial Terminal are ignored | Terminal was connected to **USB-to-TTL (`USART2 PA2/PA3`)** instead of STM32 **USB-C (`PA11/PA12`)** | Send all `CMD:...` commands on the STM32 USB CDC port (`/dev/cu.usbmodem*` or `/dev/ttyACM*`). `PA2/PA3` is read-only debug output. |
| **`HX1_OK=0` / `HX2_OK=0`** in `$TLM` / no weight readings | `HX711` `DT` and `SCK` wires swapped, loose GND/VCC, or sensor disconnected | Shelf 1: verify `PB0 -> PD_SCK`, `PB1 -> DOUT`. Shelf 2: verify `PB12 -> PD_SCK`, `PB13 -> DOUT`. Check `3.3V/GND`. |
| **`NFC_OK=0`** in `$TLM` | PN532 DIP switches not in SPI mode, swapped MISO/MOSI, or loose CS (`PA4`) | Check PN532 SPI jumper settings & `PA4..PA7` wiring; `NfcTask` auto-retries every `3 s`. |
| **`GPS_FIX=0, SATS=0`** indoors | Normal indoor satellite attenuation | Expected indoors; test near a window/outdoors to verify `GPS_FIX=1`. Keep indoor `GEOFENCE` (`radius=0`) off or test `PAID` before moving outdoors. |
| **`$ERR,POS_OK,NO_NFC`** when sending `CMD:POS_OK` | Security FSM guard blocked `POS_OK` because no NFC card was scanned first | Scan an NFC card (`$EVT,NFC,...` $\rightarrow$ `WAIT_POS`) before sending `CMD:POS_OK`. |
| Build fails or USB hangs after CubeMX `.ioc` generation | `OTG_FS_IRQn` priority reset to `0`, `HAL` timebase reverted to `SysTick`, or clock reverted to `HSI 16 MHz` | Check `OTG_FS_IRQn = 5`, `SYS Timebase = TIM11`, and `PLLCLK = 84 MHz` / `USB = 48 MHz` in `.ioc` before generating. |
