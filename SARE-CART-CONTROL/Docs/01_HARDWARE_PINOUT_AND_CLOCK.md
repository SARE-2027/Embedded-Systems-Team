# 01 — Hardware Pinout, Clock Tree, NVIC & Wiring

> **Target MCU:** `STM32F401RCT6` (`STM32F401RCTx`, LQFP64 package — Black Pill / custom carrier)  
> **Memory:** `256 KB` Flash (`0x08000000`) · `64 KB` SRAM (`0x20000000`) · Power Supply `3.3 V` (`VDD / VDDA`)  
> **Source Files:** [main.c](../Core/Src/main.c) · [ecual_init.c](../Core/Src/ECUAL/ecual_init.c) · [adc.c](../Core/Src/adc.c) · [usbd_conf.c](../USB_DEVICE/Target/usbd_conf.c) · [SARE-CART-CONTROL.ioc](../SARE-CART-CONTROL.ioc)

---

## 1. System Clock Tree (`25 MHz` Crystal $\rightarrow$ `84 MHz` SYSCLK & `48 MHz` USB)

Configured in `SystemClock_Config()` ([main.c](../Core/Src/main.c#L144-L183)):

| Parameter / Clock Node | Setting / Formula | Resulting Frequency | Notes |
|---|---|---|---|
| **HSE Crystal** (`PH0 / PH1`) | External High-Speed Oscillator (`RCC_HSE_ON`) | **`25.0 MHz`** | Standard Black Pill external crystal |
| **PLL Source** | `RCC_PLLSOURCE_HSE` | `25.0 MHz` | Required for USB Full-Speed crystal accuracy |
| **VCO Input (`HSE / PLLM`)** | `PLLM = 25` | **`1.0 MHz`** | Optimal PLL VCO input frequency (`1–2 MHz`) |
| **VCO Output (`× PLLN`)** | `PLLN = 336` | **`336.0 MHz`** | — |
| **SYSCLK (`PLLCLK = VCO / PLLP`)** | `PLLP = RCC_PLLP_DIV4` | **`84.0 MHz`** | Max rated STM32F401 clock (`FLASH_LATENCY_2`, Voltage Scale 2) |
| **USB 48 MHz Clock (`VCO / PLLQ`)** | `PLLQ = 7` | **`48.0 MHz`** | Exact `48 MHz` required by `USB_OTG_FS` |
| **AHB / HCLK (`SYSCLK / 1`)** | `AHBCLKDivider = RCC_SYSCLK_DIV1` | **`84.0 MHz`** | CPU, Cortex SysTick (`1000 Hz` RTOS tick), DMA, GPIO |
| **APB1 Peripheral (`PCLK1`)** | `APB1CLKDivider = RCC_HCLK_DIV2` | **`42.0 MHz`** | Max APB1 peripheral clock (`USART2`, `TIM2`, `TIM4` buses) |
| **APB1 Timer Clock** | `PPRE1 != 1` $\rightarrow$ `2 × PCLK1` | **`84.0 MHz`** | Feeds `TIM4` (RGB PWM) & `TIM2` (Buzzer) |
| **APB2 Peripheral & Timers (`PCLK2`)** | `APB2CLKDivider = RCC_HCLK_DIV1` | **`84.0 MHz`** | Feeds `USART1`, `SPI1`, `ADC1`, `TIM11` |
| **ADC1 Clock (`ADCCLK`)** | `ADC_CLOCK_SYNC_PCLK_DIV4` ([adc.c](../Core/Src/adc.c#L73)) | **`21.0 MHz`** | Safely below `36 MHz` F401 ADC ceiling; `480`-cycle sample time |

---

## 2. Master MCU Pinout Map

Every pin assigned across CubeMX (`SARE-CART-CONTROL.ioc`) and ECUAL runtime drivers ([ecual_init.c](../Core/Src/ECUAL/ecual_init.c#L7-L56)):

| Pin | Function / Signal | Peripheral / Driver | Direction | Config Details |
|---|---|---|---|---|
| **`PA0`** | `ADC1_IN0` (Battery Voltage) | `battery.c` / `MX_ADC1_Init` | Analog In | 12-bit ADC, `480` cycles, No Pull (`0..3.3V` max!) |
| **`PA2`** | `USART2_TX` (Debug Console Mirror) | `MX_USART2_UART_Init` | AF7 Push-Pull | `115200 8N1`, prints boot banner + CDC TX mirror |
| **`PA3`** | `USART2_RX` | `MX_USART2_UART_Init` | AF7 Push-Pull | Configured by HAL; unused by app parser (USB CDC is RX) |
| **`PA4`** | `NFC_CS` (Chip Select) | `nfc.c` (`SPI1` SW NSS) | Output Push-Pull | Pull-up, idle HIGH |
| **`PA5`** | `SPI1_SCK` | `nfc.c` | AF5 Push-Pull | `APB2 / 16` = `5.25 MHz`, Mode 0 (`CPOL=0, CPHA=0`) |
| **`PA6`** | `SPI1_MISO` | `nfc.c` | AF5 Push-Pull (Pull-Up) | Reads PN532 frames (LSB-first) |
| **`PA7`** | `SPI1_MOSI` | `nfc.c` | AF5 Push-Pull | Sends PN532 commands (LSB-first) |
| **`PA9`** | `USART1_TX` $\rightarrow$ SIM7600 `RXD` | `sim7600_port.c` | AF7 Push-Pull | `115200 8N1`, RM0368 register-level |
| **`PA10`** | `USART1_RX` $\leftarrow$ SIM7600 `TXD` | `sim7600_port.c` | AF7 Input (Pull-Up) | Interrupt RX into `1024 B` ring buffer |
| **`PA11`** | `USB_OTG_FS_DM` (`D-`) | `USB_DEVICE CDC` | AF10 | Virtual COM Port to Raspberry Pi 5 / Host |
| **`PA12`** | `USB_OTG_FS_DP` (`D+`) | `USB_DEVICE CDC` | AF10 | Virtual COM Port to Raspberry Pi 5 / Host |
| **`PA13`** | `SYS_JTMS-SWDIO` | ST-Link SWD | SWD | Reserved for debugging & flashing |
| **`PA14`** | `SYS_JTCK-SWCLK` | ST-Link SWD | SWD | Reserved for debugging & flashing |
| **`PB0`** | `HX711_1_PD_SCK` (Shelf 1 Clock) | `hx711.c` | Output Push-Pull | Bit-banged `1 us` clock pulses, idle LOW |
| **`PB1`** | `HX711_1_DOUT` (Shelf 1 Data) | `hx711.c` | Input Pull-Up | Ready when `DOUT == 0` (`~10 SPS`) |
| **`PB7`** | `RGB_RED` (`TIM4_CH2`) | `rgb_led.c` | AF2 TIM4 PWM | `1 MHz` tick, `ARR = 255` (`~3.9 kHz` PWM) |
| **`PB8`** | `RGB_GREEN` (`TIM4_CH3`) | `rgb_led.c` | AF2 TIM4 PWM | `~3.9 kHz` hardware PWM |
| **`PB9`** | `RGB_BLUE` (`TIM4_CH4`) | `rgb_led.c` | AF2 TIM4 PWM | `~3.9 kHz` hardware PWM |
| **`PB10`** | `BUZZER` (`TIM2_CH3` capable) | `buzzer.c` | Output Push-Pull | Currently `BUZZER_TYPE_ACTIVE`, `active_high = true` |
| **`PB12`** | `HX711_2_PD_SCK` (Shelf 2 Clock) | `hx711.c` | Output Push-Pull | Bit-banged `1 us` clock pulses, idle LOW |
| **`PB13`** | `HX711_2_DOUT` (Shelf 2 Data) | `hx711.c` | Input Pull-Up | Ready when `DOUT == 0` (`~10 SPS`) |
| **`PC13`** | `BTN_STAFF_CALL` | `button.c` | EXTI13 Rising/Falling | Internal Pull-Up, `BUTTON_ACTIVE_LOW` (GND on press) |
| **`PH0`** | `RCC_OSC_IN` | `RCC` HSE | Oscillator | `25 MHz` crystal |
| **`PH1`** | `RCC_OSC_OUT` | `RCC` HSE | Oscillator | `25 MHz` crystal |

---

## 3. NVIC Interrupt Priority Map

CubeMX uses **`NVIC_PRIORITYGROUP_4`** (4 bits preemption priority `0..15`, 0 sub-priority bits).  
Per [FreeRTOSConfig.h](../Core/Inc/FreeRTOSConfig.h#L143), **`configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY = 5`** — **any ISR calling FreeRTOS `*FromISR()` APIs MUST have preemption priority `>= 5` (numeric value `5..15`).**

| Interrupt Vector | Preemption Priority | Owner | Calls FreeRTOS ISR API? | Notes |
|---|---|---|---|---|
| `SVCall_IRQn` | `0` | FreeRTOS Kernel | Kernel SVC | Do not modify |
| **`OTG_FS_IRQn`** | **`5`** | `USB_DEVICE` (`usbd_conf.c`) | **Yes** (`osThreadFlagsSet` via `CDC_Receive_FS`) | Highest allowed syscall-safe ISR priority |
| **`EXTI15_10_IRQn`** | **`6`** | `button.c` (`PC13`) | Indirect (`exti_flag`) | Handled safely above max syscall boundary |
| **`USART1_IRQn`** | **`8`** | `sim7600_port.c` (`GPS`) | No (Lock-free ring write) | Can preempt `TIM11` and `PendSV` |
| **`TIM1_TRG_COM_TIM11_IRQn`** | **`15`** | HAL Timebase (`HAL_IncTick`) | No | `TIM11` keeps HAL `HAL_GetTick()` ticking inside ISRs |
| `SysTick_IRQn` | `15` | FreeRTOS Kernel | Kernel Tick | Dedicated `1000 Hz` RTOS scheduler tick |
| `PendSV_IRQn` | `15` | FreeRTOS Kernel | Context Switch | Lowest priority context switch |

---

## 4. Peripheral Wiring & Hardware Notes

### 4.1 USB & Debug Connections (Important Distinction)
* **Primary Communication Port (`PA11 / PA12` USB-C connector on Black Pill):**
  * Enumerates on Raspberry Pi 5 / macOS as USB CDC Virtual COM (`/dev/ttyACM*` or `/dev/cu.usbmodem*`).
  * **Bidirectional:** Carries outgoing `$EVT`/`$TLM`/`$ACK`/`$ERR` frames **and** is the **only port** that receives `CMD:...` commands.
* **Debug Console Mirror (`PA2 / PA3` $\rightarrow$ External USB-to-TTL):**
  * **Read-only mirror (`TX` on `PA2`, `115200 8N1`)** when `SARE_UART2_DEBUG_MIRROR = 1`.
  * Outputs the pre-RTOS boot line (`[SARE-CART RTOS] Booting @ 84MHz ...`) plus a copy of all outgoing CDC lines. Sending `CMD:` text into `PA3` has no effect.

### 4.2 Load Cells (`HX711` — Dual Shelf)
```text
--- Shelf 1 HX711 ---
STM32 PB0  ────>  HX711 #1 PD_SCK  (CLK / SCK)
STM32 PB1  <────  HX711 #1 DOUT    (DATA / DT)

--- Shelf 2 HX711 ---
STM32 PB12 ────>  HX711 #2 PD_SCK  (CLK / SCK)
STM32 PB13 <────  HX711 #2 DOUT    (DATA / DT)

--- Shared Power ---
3.3V / 5V  ────>  HX711 #1 & #2 VCC  (3.3V recommended for 3.3V logic match)
GND        ────   HX711 #1 & #2 GND
```
* **Common Wiring Pitfall:** Swapping `DT` and `SCK` leaves `DOUT` stuck at `1` (`HX1_OK=0` or `HX2_OK=0` in `$TLM`). Verify `PB0 -> SCK / PB1 -> DT` for Shelf 1, and `PB12 -> SCK / PB13 -> DT` for Shelf 2.

### 4.3 PN532 NFC Reader (`SPI1`)
* Configure the PN532 module DIP switches/jumpers for **SPI mode**.
```text
STM32 PA4  ────>  PN532 SS / NSS (CS)
STM32 PA5  ────>  PN532 SCK
STM32 PA6  <────  PN532 MISO
STM32 PA7  ────>  PN532 MOSI
3.3V / GND ────   PN532 VCC / GND
```

### 4.4 SIM7600E-H GNSS (`USART1`)
```text
STM32 PA9  (USART1_TX) ────> SIM7600 RXD
STM32 PA10 (USART1_RX) <──── SIM7600 TXD
STM32 GND              ────  SIM7600 GND
```
* SIM7600 UART logic is `1.8V–3.3V` compatible depending on carrier board level shifter; STM32 `USART1` is `115200 8N1`. Ensure the GNSS active/passive antenna is connected outdoors or near a window for a satellite fix.

### 4.5 RGB LED Strip (`TIM4`) & Buzzer (`PB10`)
* **RGB (`PB7=R`, `PB8=G`, `PB9=B`):** Firmware drives **Common Cathode** hardware PWM (`High = ON`). If driving a 12V or high-current RGB LED strip, drive through N-channel MOSFETs or NPN/ULN2003 stages (do not exceed STM32 GPIO `20 mA`/pin current limits).
* **Buzzer (`PB10`):** Set up for an **Active Buzzer** (`BUZZER_TYPE_ACTIVE`, `active_high = true`). Note arrays in [buzzer.c](../Core/Src/ECUAL/Buzzer/buzzer.c) include `NOTE_REST` pauses so melodies sound crisp on both active and passive buzzers (for passive buzzer, switch `ECUAL_BUZZER_TYPE` to `BUZZER_TYPE_PASSIVE` in [ecual_init.c](../Core/Src/ECUAL/ecual_init.c#L37)).

### 4.6 Push Button (`PC13`)
```text
STM32 PC13 ──┬── [ Push Button ] ──> GND
             └── (Internal Pull-Up enabled in software)
```
* No external pull-up resistor needed; `BUTTON_PULL_UP` pulls `PC13` high when released, and pressing shorts to `GND` (`BUTTON_ACTIVE_LOW`). *(Note: If using the on-board `PC13` LED on some Black Pill boards, ensure the external button wiring doesn't conflict).*

### 4.7 Battery Voltage Divider (`PA0`)
* **Maximum safe ADC pin voltage:** **`3.3 V`** (`ECUAL_BAT_VREF_MV = 3300`).

#### Formula in [battery.c](../Core/Src/ECUAL/Battery/battery.c#L106-L107)
$$V_{\text{pin}} = \frac{\text{raw\_adc} \times 3300}{4095}, \qquad V_{\text{bat}} = V_{\text{pin}} \times \frac{\text{ECUAL\_BAT\_DIV\_MUL}}{\text{ECUAL\_BAT\_DIV\_DIV}} = V_{\text{pin}} \times \frac{R_{\text{top}} + R_{\text{bot}}}{R_{\text{bot}}}$$

```text
Battery (+) ────[ R_top ]────┬────> PA0 (ADC1_IN0)
                             │
                         [ R_bot ]
                             │
Battery (-) ─────────────────┴────> GND (Common Ground)
```

| Supply Option | Recommended `R_top` / `R_bot` | Divider Ratio (`MUL/DIV`) | Firmware Config State (`ecual_init.c`) |
|---|---|---|---|
| **Current Default: 3S Li-ion (`9.9V–12.6V`)** | `R_top = 100 kΩ`, `R_bot = 27 kΩ` | `127 / 27` (`~15.5V` max) | **Active in code:** `EMPTY=9900`, `LOW=10600`, `RECOVER=11000`, `FULL=12600` mV |
| **5V Power Bank (`5V` Regulated Rail)** | `R_top = 10 kΩ`, `R_bot = 10 kΩ` | `2 / 1` (`2.5V @ 5.0V`) | Requires updating `ecual_init.c` `ECUAL_BAT_*` constants (note: 5V boost output stays ~5.0V flat until near cutoff) |
| **Bench Test without Battery Connected** | N/A | N/A | Send `CMD:BAT_MON=0` over USB CDC to avoid false `BAT_LOW` red-blink from floating `PA0` |
