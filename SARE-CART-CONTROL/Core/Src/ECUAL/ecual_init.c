/******************* Section 0 : Includes *******************/

#include "../../Inc/ECUAL/ecual_init.h"

/******************* Section 1 : Variables Definitions *******************/

/* GPS Channel Pin & Hardware Mapping */
#define ECUAL_GPS_UART_ID           (SIM7600_UART_1)
#define ECUAL_GPS_TX_PIN            (SIM7600_PIN_PA9)
#define ECUAL_GPS_RX_PIN            (SIM7600_PIN_PA10)
#define ECUAL_GPS_BAUD              (115200UL)
#define ECUAL_GPS_RX_BUF_BYTES      (1024U)
#define ECUAL_GPS_NVIC_PRI          (8U)

/* HX711 Load Cell Pin & Calibration Mapping (Dual Shelf) */
#define ECUAL_HX711_1_SCK_PIN       (HX711_PIN(B, 0))   /* Shelf 1 SCK:  PB0  */
#define ECUAL_HX711_1_DOUT_PIN      (HX711_PIN(B, 1))   /* Shelf 1 DOUT: PB1  */
#define ECUAL_HX711_1_GAIN          (HX711_GAIN_128)
#define ECUAL_HX711_1_SCALE_CPK     (122500)

#define ECUAL_HX711_2_SCK_PIN       (HX711_PIN(B, 12))  /* Shelf 2 SCK:  PB12 */
#define ECUAL_HX711_2_DOUT_PIN      (HX711_PIN(B, 13))  /* Shelf 2 DOUT: PB13 */
#define ECUAL_HX711_2_GAIN          (HX711_GAIN_128)
#define ECUAL_HX711_2_SCALE_CPK     (122500)

/* NFC Module Pin & Hardware Mapping */
#define ECUAL_NFC_SPI_ID            (NFC_SPI_1)
#define ECUAL_NFC_MOSI_PIN          (NFC_PIN(A, 7))  /* PA7: MOSI */
#define ECUAL_NFC_MISO_PIN          (NFC_PIN(A, 6))  /* PA6: MISO */
#define ECUAL_NFC_SCK_PIN           (NFC_PIN(A, 5))  /* PA5: SCK  */
#define ECUAL_NFC_CS_PIN            (NFC_PIN(A, 4))  /* PA4: CS   */
#define ECUAL_NFC_BAUD_PRESCALER    (NFC_SPI_BAUD_DIV_16)

/* RGB LED Strip Pin & Hardware PWM Mapping (TIM4 CH2/CH3/CH4 on PB7/PB8/PB9) */
#define ECUAL_RGB_RED_PIN           (RGB_LED_PIN(B, 7)) /* PB7: Red   -> TIM4_CH2 */
#define ECUAL_RGB_GREEN_PIN         (RGB_LED_PIN(B, 8)) /* PB8: Green -> TIM4_CH3 */
#define ECUAL_RGB_BLUE_PIN          (RGB_LED_PIN(B, 9)) /* PB9: Blue  -> TIM4_CH4 */
#define ECUAL_RGB_TYPE              (RGB_LED_COMMON_CATHODE)

/* Buzzer Pin & Type Mapping */
#define ECUAL_BUZZER_PIN            (BUZZER_PIN(B, 10)) /* PB10: TIM2_CH3 */
#define ECUAL_BUZZER_TYPE           (BUZZER_TYPE_ACTIVE)
#define ECUAL_BUZZER_ACTIVE_HIGH    (true)

/* User Push Button (Staff Call) Pin & EXTI Mapping */
#define ECUAL_BUTTON_PIN            (BUTTON_PIN(C, 13)) /* PC13: EXTI13 */
#define ECUAL_BUTTON_ACTIVE         (BUTTON_ACTIVE_LOW)
#define ECUAL_BUTTON_PULL           (BUTTON_PULL_UP)
#define ECUAL_BUTTON_MODE           (BUTTON_MODE_EXTI)

/* Battery ADC Monitor (PA0 = ADC1_IN0) for 3S 12V Li-ion via 100k/27k divider */
#define ECUAL_BAT_ADC               (ADC1)
#define ECUAL_BAT_CHANNEL           (0U)
#define ECUAL_BAT_VREF_MV           (3300U)
#define ECUAL_BAT_DIV_MUL           (127U)   /* R_top + R_bot = 100k + 27k */
#define ECUAL_BAT_DIV_DIV           (27U)    /* R_bot = 27k -> max ~15.5V  */
#define ECUAL_BAT_EMPTY_MV          (9900U)  /* 3.3V/cell = 0%             */
#define ECUAL_BAT_LOW_MV            (10600U) /* Trigger Red Blink warning  */
#define ECUAL_BAT_RECOVER_MV        (11000U) /* Hysteresis recovery        */
#define ECUAL_BAT_FULL_MV           (12600U) /* 4.2V/cell = 100%           */

/* GPS RX Ring Buffer */
static uint8 m_gps_rx_buf[ECUAL_GPS_RX_BUF_BYTES];

/* Port Configuration for SIM7600 GPS */
static sim7600_port_config_t m_gps_port_cfg = {
    .uart_id        = ECUAL_GPS_UART_ID,
    .tx_pin         = ECUAL_GPS_TX_PIN,
    .rx_pin         = ECUAL_GPS_RX_PIN,
    .baud_rate      = ECUAL_GPS_BAUD,
    .word_len       = SIM7600_WORD_LEN_8,
    .parity         = SIM7600_PARITY_NONE,
    .stop_bits      = SIM7600_STOP_BITS_1,
    .oversampling   = SIM7600_OVERSAMPLE_16,
    .flow_control   = SIM7600_FLOW_NONE,
    .cts_pin        = SIM7600_PIN_NONE,
    .rts_pin        = SIM7600_PIN_NONE,
    .rx_buffer      = &m_gps_rx_buf[0],
    .rx_buffer_size = (uint16)ECUAL_GPS_RX_BUF_BYTES,
    .nvic_priority  = ECUAL_GPS_NVIC_PRI
};

/* Keep auto_power_on = false during main() boot so RTOS & USB CDC start immediately;
 * GpsBatteryTask enables GNSS cleanly inside the scheduler.
 */
static sim7600_gps_cfg_t m_gps_cfg = {
    .port_cfg        = &m_gps_port_cfg,
    .auto_power_on   = false,
    .checksum_strict = true
};

/* HX711 Port Configurations & Instances (Shelf 1 + Shelf 2) */
static const hx711_cfg_t m_hx711_cfg[ECUAL_HX711_COUNT] = {
    [ECUAL_HX711_SHELF_1] = {
        .sck_pin  = ECUAL_HX711_1_SCK_PIN,
        .dout_pin = ECUAL_HX711_1_DOUT_PIN,
        .gain     = ECUAL_HX711_1_GAIN
    },
    [ECUAL_HX711_SHELF_2] = {
        .sck_pin  = ECUAL_HX711_2_SCK_PIN,
        .dout_pin = ECUAL_HX711_2_DOUT_PIN,
        .gain     = ECUAL_HX711_2_GAIN
    }
};
static const int32 m_hx711_default_scale[ECUAL_HX711_COUNT] = {
    [ECUAL_HX711_SHELF_1] = ECUAL_HX711_1_SCALE_CPK,
    [ECUAL_HX711_SHELF_2] = ECUAL_HX711_2_SCALE_CPK
};
static hx711_t m_hx711[ECUAL_HX711_COUNT];

/* NFC Configuration & Instance */
static const nfc_cfg_t m_nfc_cfg = {
    .spi_id         = ECUAL_NFC_SPI_ID,
    .mosi_pin       = ECUAL_NFC_MOSI_PIN,
    .miso_pin       = ECUAL_NFC_MISO_PIN,
    .sck_pin        = ECUAL_NFC_SCK_PIN,
    .cs_pin         = ECUAL_NFC_CS_PIN,
    .baud_prescaler = ECUAL_NFC_BAUD_PRESCALER
};
static nfc_t m_nfc;

/* RGB LED Configuration & Instance (Hardware PWM via TIM4) */
static const rgb_led_cfg_t m_rgb_cfg = {
    .red_pin   = ECUAL_RGB_RED_PIN,
    .green_pin = ECUAL_RGB_GREEN_PIN,
    .blue_pin  = ECUAL_RGB_BLUE_PIN,
    .type      = ECUAL_RGB_TYPE,
    .tim       = TIM4,
    .red_ch    = 2U,
    .green_ch  = 3U,
    .blue_ch   = 4U,
    .tim_af    = GPIO_AF2_TIM4
};
static rgb_led_t m_rgb_led;

/* Buzzer Configuration & Instance */
static const buzzer_cfg_t m_buzzer_cfg = {
    .pin         = ECUAL_BUZZER_PIN,
    .type        = ECUAL_BUZZER_TYPE,
    .active_high = ECUAL_BUZZER_ACTIVE_HIGH,
    .tim         = TIM2,
    .tim_channel = 3U
};
static buzzer_t m_buzzer;

/* Button Configuration & Instance */
static const button_cfg_t m_button_cfg = {
    .pin                   = ECUAL_BUTTON_PIN,
    .active_level          = ECUAL_BUTTON_ACTIVE,
    .pull                  = ECUAL_BUTTON_PULL,
    .mode                  = ECUAL_BUTTON_MODE,
    .exti_preempt_priority = 6U,
    .exti_sub_priority     = 0U,
    .debounce_ms           = 20U,
    .long_press_ms         = 1000U,
    .double_click_ms       = 250U,
    .callback              = NULL,
    .user_data             = NULL
};
static button_t m_button;

/* Battery ADC Configuration & Instance */
static const battery_cfg_t m_bat_cfg = {
    .adc        = ECUAL_BAT_ADC,
    .channel    = ECUAL_BAT_CHANNEL,
    .vref_mv    = ECUAL_BAT_VREF_MV,
    .div_mul    = ECUAL_BAT_DIV_MUL,
    .div_div    = ECUAL_BAT_DIV_DIV,
    .empty_mv   = ECUAL_BAT_EMPTY_MV,
    .low_mv     = ECUAL_BAT_LOW_MV,
    .recover_mv = ECUAL_BAT_RECOVER_MV,
    .full_mv    = ECUAL_BAT_FULL_MV
};
static battery_t m_battery;

/* Initialization state flags */
static bool m_gps_initialized     = false;
static bool m_hx711_initialized[ECUAL_HX711_COUNT] = { false, false };
static bool m_nfc_initialized     = false;
static bool m_rgb_initialized     = false;
static bool m_buzzer_initialized  = false;
static bool m_button_initialized  = false;
static bool m_battery_initialized = false;

/*************** Section 3 : Software Interfaces Definitions (APIs) ****************/

Std_ReturnType ecual_init(void)
{
    Std_ReturnType Retval = E_OK;

    m_gps_initialized     = false;
    for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
        m_hx711_initialized[i] = false;
    }
    m_nfc_initialized     = false;
    m_rgb_initialized     = false;
    m_buzzer_initialized  = false;
    m_button_initialized  = false;
    m_battery_initialized = false;

    if (E_OK == sim7600_gps_init(&m_gps_cfg)) {
        m_gps_initialized = true;
    } else {
        Retval = E_NOT_OK;
    }

    for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
        if (E_OK == hx711_init(&m_hx711[i], &m_hx711_cfg[i])) {
            m_hx711_initialized[i] = true;
            (void)hx711_set_scale(&m_hx711[i], m_hx711_default_scale[i]);
        } else {
            Retval = E_NOT_OK;
        }
    }

    if (E_OK == nfc_init(&m_nfc, &m_nfc_cfg)) {
        m_nfc_initialized = true;
    } else {
        Retval = E_NOT_OK;
    }

    if (E_OK == rgb_led_init(&m_rgb_led, &m_rgb_cfg)) {
        m_rgb_initialized = true;
        (void)rgb_led_set_pattern(&m_rgb_led, RGB_COLOR_WHITE, RGB_PATTERN_BLINK_SLOW);
    } else {
        Retval = E_NOT_OK;
    }

    if (E_OK == buzzer_init(&m_buzzer, &m_buzzer_cfg)) {
        m_buzzer_initialized = true;
        (void)buzzer_stop(&m_buzzer);
    } else {
        Retval = E_NOT_OK;
    }

    if (E_OK == button_init(&m_button, &m_button_cfg)) {
        m_button_initialized = true;
    } else {
        Retval = E_NOT_OK;
    }

    if (E_OK == battery_init(&m_battery, &m_bat_cfg)) {
        m_battery_initialized = true;
    } else {
        Retval = E_NOT_OK;
    }

    return Retval;
}

void ecual_task(void)
{
    ecual_gps_task();
    ecual_hx711_task();
    ecual_nfc_task();
    ecual_rgb_task();
    ecual_buzzer_task();
    ecual_button_task();
    ecual_battery_task();
}

void ecual_gps_task(void)     { if (m_gps_initialized)     { sim7600_gps_task(); } }
void ecual_hx711_task(void)
{
    for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
        if (m_hx711_initialized[i]) {
            hx711_task(&m_hx711[i]);
        }
    }
}
void ecual_nfc_task(void)     { if (m_nfc_initialized)     { nfc_task(&m_nfc); } }
void ecual_rgb_task(void)     { if (m_rgb_initialized)     { rgb_led_task(&m_rgb_led); } }
void ecual_buzzer_task(void)  { if (m_buzzer_initialized)  { buzzer_task(&m_buzzer); } }
void ecual_button_task(void)  { if (m_button_initialized)  { button_task_all(); } }
void ecual_battery_task(void) { if (m_battery_initialized) { battery_task(&m_battery); } }

bool ecual_gps_is_ready(void)     { return m_gps_initialized; }
bool ecual_hx711_is_ready(void)   { return m_hx711_initialized[0] && m_hx711_initialized[1]; }
bool ecual_hx711_ch_is_ready(uint8 ch)
{
    return (ch < ECUAL_HX711_COUNT) ? m_hx711_initialized[ch] : false;
}
bool ecual_nfc_is_ready(void)     { return m_nfc_initialized; }
bool ecual_rgb_led_is_ready(void) { return m_rgb_initialized; }
bool ecual_buzzer_is_ready(void)  { return m_buzzer_initialized; }
bool ecual_button_is_ready(void)  { return m_button_initialized; }
bool ecual_battery_is_ready(void) { return m_battery_initialized; }

/* GPS APIs */
Std_ReturnType ecual_gps_power_on(uint32 timeout_ms)
{
    if (!m_gps_initialized) { return E_NOT_OK; }
    return sim7600_gps_gnss_on(timeout_ms);
}

Std_ReturnType ecual_gps_get_data(sim7600_gps_data_t *out)
{
    if (!m_gps_initialized || (NULL == out)) { return E_NOT_OK; }
    return sim7600_gps_get_data(out);
}

Std_ReturnType ecual_gps_get_diag(sim7600_gps_diag_t *out)
{
    if (!m_gps_initialized || (NULL == out)) { return E_NOT_OK; }
    return sim7600_gps_get_diag(out);
}

/* HX711 APIs (Per-Channel + Legacy Wrappers) */
Std_ReturnType ecual_hx711_ch_tare(uint8 ch, uint8 samples)
{
    if (!ecual_hx711_ch_is_ready(ch)) { return E_NOT_OK; }
    return hx711_tare(&m_hx711[ch], samples);
}

bool ecual_hx711_ch_get_weight_mg(uint8 ch, int32 *weight_mg)
{
    if (!ecual_hx711_ch_is_ready(ch)) { return false; }
    return hx711_get_latest_weight_mg(&m_hx711[ch], weight_mg);
}

bool ecual_hx711_ch_is_stable(uint8 ch)
{
    if (!ecual_hx711_ch_is_ready(ch)) { return false; }
    return hx711_is_stable(&m_hx711[ch]);
}

Std_ReturnType ecual_hx711_ch_calibrate(uint8 ch, uint32 known_weight_g, uint8 samples)
{
    if (!ecual_hx711_ch_is_ready(ch)) { return E_NOT_OK; }
    return hx711_calibrate(&m_hx711[ch], known_weight_g, samples);
}

Std_ReturnType ecual_hx711_ch_set_scale(uint8 ch, int32 counts_per_kg)
{
    if (!ecual_hx711_ch_is_ready(ch)) { return E_NOT_OK; }
    return hx711_set_scale(&m_hx711[ch], counts_per_kg);
}

Std_ReturnType ecual_hx711_ch_set_offset(uint8 ch, int32 offset)
{
    if (!ecual_hx711_ch_is_ready(ch)) { return E_NOT_OK; }
    return hx711_set_offset(&m_hx711[ch], offset);
}

Std_ReturnType ecual_hx711_ch_get_scale(uint8 ch, int32 *counts_per_kg)
{
    if (!ecual_hx711_ch_is_ready(ch) || (NULL == counts_per_kg)) { return E_NOT_OK; }
    *counts_per_kg = m_hx711[ch].scale_cpk;
    return E_OK;
}

Std_ReturnType ecual_hx711_ch_get_offset(uint8 ch, int32 *offset)
{
    if (!ecual_hx711_ch_is_ready(ch) || (NULL == offset)) { return E_NOT_OK; }
    *offset = m_hx711[ch].offset;
    return E_OK;
}

bool ecual_hx711_ch_get_raw(uint8 ch, int32 *raw)
{
    if (!ecual_hx711_ch_is_ready(ch) || (NULL == raw)) { return false; }
    return hx711_get_latest_raw(&m_hx711[ch], raw);
}

Std_ReturnType ecual_hx711_tare(uint8 samples)
{
    Std_ReturnType ret = E_OK;
    for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
        if (ecual_hx711_ch_tare(i, samples) != E_OK) {
            ret = E_NOT_OK;
        }
    }
    return ret;
}

bool ecual_hx711_get_weight_mg(int32 *weight_mg)
{
    if (NULL == weight_mg) { return false; }
    int32 total = 0;
    bool any = false;
    for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
        int32 w = 0;
        if (ecual_hx711_ch_get_weight_mg(i, &w)) {
            total += w;
            any = true;
        }
    }
    *weight_mg = total;
    return any;
}

bool ecual_hx711_is_stable(void)
{
    bool stb = true;
    for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
        if (ecual_hx711_ch_is_ready(i) && !ecual_hx711_ch_is_stable(i)) {
            stb = false;
        }
    }
    return stb;
}

Std_ReturnType ecual_hx711_calibrate(uint32 known_weight_g, uint8 samples) { return ecual_hx711_ch_calibrate(ECUAL_HX711_SHELF_1, known_weight_g, samples); }
Std_ReturnType ecual_hx711_set_scale(int32 counts_per_kg)                 { return ecual_hx711_ch_set_scale(ECUAL_HX711_SHELF_1, counts_per_kg); }
Std_ReturnType ecual_hx711_set_offset(int32 offset)                       { return ecual_hx711_ch_set_offset(ECUAL_HX711_SHELF_1, offset); }
Std_ReturnType ecual_hx711_get_scale(int32 *counts_per_kg)                { return ecual_hx711_ch_get_scale(ECUAL_HX711_SHELF_1, counts_per_kg); }
Std_ReturnType ecual_hx711_get_offset(int32 *offset)                      { return ecual_hx711_ch_get_offset(ECUAL_HX711_SHELF_1, offset); }
bool           ecual_hx711_get_raw(int32 *raw)                            { return ecual_hx711_ch_get_raw(ECUAL_HX711_SHELF_1, raw); }

/* NFC APIs */
bool ecual_nfc_get_card(nfc_card_t *out_card)
{
    if (!m_nfc_initialized || (NULL == out_card)) { return false; }
    return nfc_get_card(&m_nfc, out_card);
}

Std_ReturnType ecual_nfc_get_error(nfc_error_t *err)
{
    if (NULL == err) { return E_NOT_OK; }
    *err = m_nfc.last_error;
    return E_OK;
}

bool ecual_nfc_try_reinit(void)
{
    if (m_nfc_initialized) { return true; }
    if (E_OK == nfc_init(&m_nfc, &m_nfc_cfg)) {
        m_nfc_initialized = true;
        return true;
    }
    return false;
}

/* RGB LED APIs */
Std_ReturnType ecual_rgb_set_color(rgb_color_t color)
{
    if (!m_rgb_initialized) { return E_NOT_OK; }
    return rgb_led_set_color(&m_rgb_led, color);
}

Std_ReturnType ecual_rgb_set_pattern(rgb_color_t color, rgb_pattern_t pattern)
{
    if (!m_rgb_initialized) { return E_NOT_OK; }
    return rgb_led_set_pattern(&m_rgb_led, color, pattern);
}

Std_ReturnType ecual_rgb_set_rgb(uint8 r, uint8 g, uint8 b)
{
    if (!m_rgb_initialized) { return E_NOT_OK; }
    return rgb_led_set_rgb(&m_rgb_led, r, g, b);
}

Std_ReturnType ecual_rgb_set_brightness(uint8 brightness_pct)
{
    if (!m_rgb_initialized) { return E_NOT_OK; }
    return rgb_led_set_brightness(&m_rgb_led, brightness_pct);
}

Std_ReturnType ecual_rgb_turn_off(void)
{
    if (!m_rgb_initialized) { return E_NOT_OK; }
    return rgb_led_off(&m_rgb_led);
}

rgb_color_t ecual_rgb_get_color(void)
{
    if (!m_rgb_initialized) { return RGB_COLOR_OFF; }
    return rgb_led_get_color(&m_rgb_led);
}

rgb_pattern_t ecual_rgb_get_pattern(void)
{
    if (!m_rgb_initialized) { return RGB_PATTERN_SOLID; }
    return rgb_led_get_pattern(&m_rgb_led);
}

Std_ReturnType ecual_rgb_get_rgb(rgb_color_val_t *out)
{
    if (!m_rgb_initialized || (NULL == out)) { return E_NOT_OK; }
    return rgb_led_get_rgb(&m_rgb_led, out);
}

/* Buzzer APIs */
Std_ReturnType ecual_buzzer_beep(uint16 duration_ms)
{
    if (!m_buzzer_initialized) { return E_NOT_OK; }
    return buzzer_beep(&m_buzzer, duration_ms);
}

Std_ReturnType ecual_buzzer_play_preset(buzzer_preset_t preset)
{
    if (!m_buzzer_initialized) { return E_NOT_OK; }
    return buzzer_play_preset(&m_buzzer, preset);
}

Std_ReturnType ecual_buzzer_play_tone(uint16 freq_hz, uint16 duration_ms)
{
    if (!m_buzzer_initialized) { return E_NOT_OK; }
    return buzzer_play_tone(&m_buzzer, freq_hz, duration_ms);
}

Std_ReturnType ecual_buzzer_play_melody(const buzzer_note_t *notes, uint8 note_count)
{
    if (!m_buzzer_initialized) { return E_NOT_OK; }
    return buzzer_play_melody(&m_buzzer, notes, note_count);
}

Std_ReturnType ecual_buzzer_stop(void)
{
    if (!m_buzzer_initialized) { return E_NOT_OK; }
    return buzzer_stop(&m_buzzer);
}

bool ecual_buzzer_is_busy(void)
{
    if (!m_buzzer_initialized) { return false; }
    return buzzer_is_busy(&m_buzzer);
}

/* Push Button APIs */
button_state_t ecual_button_get_state(void)
{
    if (!m_button_initialized) { return BUTTON_STATE_RELEASED; }
    return button_get_state(&m_button);
}

bool ecual_button_is_pressed(void)
{
    if (!m_button_initialized) { return false; }
    return button_is_pressed(&m_button);
}

void ecual_button_set_callback(button_callback_t cb, void *user_data)
{
    if (!m_button_initialized) { return; }
    button_set_callback(&m_button, cb, user_data);
}

/* Battery APIs */
uint16 ecual_battery_get_mv(void)
{
    if (!m_battery_initialized) { return 0U; }
    return battery_get_mv(&m_battery);
}

uint8 ecual_battery_get_pct(void)
{
    if (!m_battery_initialized) { return 0U; }
    return battery_get_percent(&m_battery);
}

bool ecual_battery_is_low(void)
{
    if (!m_battery_initialized) { return false; }
    return battery_is_low(&m_battery);
}

uint16 ecual_battery_get_raw(void)
{
    if (!m_battery_initialized) { return 0U; }
    return battery_get_raw_adc(&m_battery);
}

bool ecual_battery_is_valid(void)
{
    if (!m_battery_initialized) { return false; }
    return battery_is_valid(&m_battery);
}
