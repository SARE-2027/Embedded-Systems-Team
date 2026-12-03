/******************* Section 0 : File Header *******************/

/**
 *  sare_cart_app.c  -  SARE Smart Cart FreeRTOS Application & USB CDC Protocol
 *
 *  Tasks Architecture (CMSIS-RTOS v2 / FreeRTOS):
 *    1. UsbRxTask (defaultTask) : Event-driven USB CDC command parser (RPi 5 -> STM32)
 *    2. UsbTxTask               : Thread-safe USB CDC + optional UART2 transmitter
 *    3. AppCtrlTask             : Central SARE Cart FSM, alerts, & 3-min post-pay timer
 *    4. LoadCellTask            : Dual-shelf HX711 filtering & delta detection (>= 5g)
 *    5. NfcTask                 : PN532 polling + hot-plug auto-recovery
 *    6. GpsBatTask              : SIM7600 GNSS NMEA + theft check + PA0 battery ADC
 *    7. ActuatorTask            : Exclusive owner of TIM4 RGB PWM, TIM2 Buzzer, Button
 */

/******************* Section 1 : Includes *******************/

#include "APP/sare_cart_app.h"
#include "main.h"
#include "cmsis_os.h"
#include "usbd_cdc_if.h"
#include "usart.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/******************* Section 2 : Macros Declarations *******************/

#define SARE_USB_RX_FLAG_DATA         (0x0001UL)
#define SARE_LOADCELL_FLAG_TARE_1     (0x0001UL)
#define SARE_LOADCELL_FLAG_TARE_2     (0x0002UL)
#define SARE_LOADCELL_FLAG_TARE_ALL   (SARE_LOADCELL_FLAG_TARE_1 | SARE_LOADCELL_FLAG_TARE_2)
#define SARE_LOADCELL_FLAG_CAL_1      (0x0004UL)
#define SARE_LOADCELL_FLAG_CAL_2      (0x0008UL)

#define SARE_USB_TX_MSG_MAX_LEN       (256U)
#define SARE_USB_RX_LINE_MAX_LEN      (128U)

#define SARE_NFC_REPEAT_COOLDOWN_MS   (2500UL)
#define SARE_NFC_REINIT_RETRY_MS      (3000UL)
#define SARE_BAT_SAMPLE_PERIOD_MS     (2000UL)
#define SARE_GPS_POWER_ON_DELAY_MS    (1000UL)

/******************* Section 3 : Private Data Types *******************/

typedef enum {
    APP_EVT_NFC_SCANNED = 0,
    APP_EVT_BTN_STAFF_CALL,
    APP_EVT_WEIGHT_DELTA,
    APP_EVT_BAT_LOW_CHANGED,
    APP_EVT_GPS_THEFT_DETECTED,
    APP_EVT_TEMP_FEEDBACK_DONE,
    APP_EVT_POST_PAID_TIMEOUT,
    /* Commands from Raspberry Pi 5 */
    APP_EVT_CMD_POS_OK,
    APP_EVT_CMD_ITEM_OK,
    APP_EVT_CMD_ITEM_REMOVED,
    APP_EVT_CMD_CAM_RETRY,
    APP_EVT_CMD_PAID,
    APP_EVT_CMD_DOCKED,
    APP_EVT_CMD_RESET,
    APP_EVT_CMD_THEFT_ON,
    APP_EVT_CMD_THEFT_OFF,
    APP_EVT_CMD_BAT_LOW,
    APP_EVT_CMD_BAT_OK,
    APP_EVT_CMD_LED_OVERRIDE
} app_event_type_t;

typedef struct {
    app_event_type_t type;
    union {
        struct {
            uint8 uid[NFC_UID_MAX_LEN];
            uint8 uid_len;
            uint8 sak;
            uint16 atqa;
        } nfc;
        struct {
            uint8 shelf;
            int32 weight_mg;
            int32 delta_mg;
            int32 total_mg;
        } weight;
        struct {
            int32  lat_e6;
            int32  lon_e6;
            uint16 sats;
        } gps;
        struct {
            uint16 mv;
            uint8  pct;
            bool   is_low;
        } bat;
        struct {
            rgb_color_t   color;
            rgb_pattern_t pattern;
            bool          enable;
        } led;
    } data;
} app_event_t;

typedef enum {
    ACT_CMD_RGB_PATTERN = 0,
    ACT_CMD_BUZZER_PRESET,
    ACT_CMD_BUZZER_STOP
} actuator_cmd_type_t;

typedef struct {
    actuator_cmd_type_t type;
    rgb_color_t         color;
    rgb_pattern_t       pattern;
    buzzer_preset_t     melody;
} actuator_cmd_t;

typedef struct {
    char   buf[SARE_USB_TX_MSG_MAX_LEN];
    uint16 len;
} usb_tx_msg_t;

typedef struct {
    sare_cart_state_t state;
    rgb_color_t       led_color;
    rgb_pattern_t     led_pattern;
    int32             weight_mg[ECUAL_HX711_COUNT];
    int32             total_weight_mg;
    int32             last_delta_mg;
    bool              weight_stable[ECUAL_HX711_COUNT];
    bool              hx_ok[ECUAL_HX711_COUNT];
    bool              nfc_ok;
    uint16            bat_mv;
    uint8             bat_pct;
    bool              bat_low;
    bool              bat_mon_enabled;
    bool              gps_fix;
    uint16            gps_sats;
    int32             gps_lat_e6;
    int32             gps_lon_e6;
    bool              theft_active;
    bool              led_override;
    rgb_color_t       override_color;
    rgb_pattern_t     override_pattern;
    /* Geofence config */
    bool              geofence_active;
    int32             fence_lat_e6;
    int32             fence_lon_e6;
    uint32            fence_radius_m;
    /* Calibration request args (per shelf) */
    uint32            pending_cal_grams[ECUAL_HX711_COUNT];
} sare_shared_state_t;

/******************* Section 4 : RTOS Handles & State Storage *******************/

static osMessageQueueId_t s_app_evt_queue  = NULL;
static osMessageQueueId_t s_usb_tx_queue   = NULL;
static osMessageQueueId_t s_actuator_queue = NULL;
static osMutexId_t        s_state_mutex    = NULL;

static osTimerId_t        s_temp_fb_timer   = NULL;
static osTimerId_t        s_post_paid_timer = NULL;

static osThreadId_t       s_usb_rx_tid    = NULL;
static osThreadId_t       s_usb_tx_tid    = NULL;
static osThreadId_t       s_app_ctrl_tid  = NULL;
static osThreadId_t       s_loadcell_tid  = NULL;
static osThreadId_t       s_nfc_tid       = NULL;
static osThreadId_t       s_gps_bat_tid   = NULL;
static osThreadId_t       s_actuator_tid  = NULL;

static sare_shared_state_t s_shared;

/******************* Section 5 : Static Helper Declarations *******************/

static void usb_rx_task_entry(void *arg);
static void app_ctrl_task_entry(void *arg);
static void usb_tx_task_entry(void *arg);
static void loadcell_task_entry(void *arg);
static void nfc_task_entry(void *arg);
static void gps_bat_task_entry(void *arg);
static void actuator_task_entry(void *arg);

static void temp_feedback_timer_cb(void *arg);
static void post_paid_timer_cb(void *arg);
static void usb_rx_isr_notify(void);
static void on_button_callback(struct button_s *btn, button_event_t event, void *user_data);

static void        usb_enqueue_line(const char *fmt, ...);
static void        actuator_set_led(rgb_color_t color, rgb_pattern_t pattern);
static void        actuator_play_sound(buzzer_preset_t melody);
static void        apply_visual_state(void);
static void        transition_cart_state(sare_cart_state_t next_state);
static void        process_usb_command(char *line);
static void        publish_telemetry_frame(void);
static bool        is_gps_outside_geofence(int32 lat_e6, int32 lon_e6);
static const char *state_to_str(sare_cart_state_t st);
static const char *led_to_str(rgb_color_t col, rgb_pattern_t pat);

/******************* Section 6 : Hook Overrides *******************/

/* Override weak yield in sim7600_gps.c so AT waits release CPU under FreeRTOS */
void sim7600_gps_yield_ms(uint32 ms)
{
    if (osKernelGetState() == osKernelRunning) {
        (void)osDelay(ms);
    } else {
        HAL_Delay(ms);
    }
}

/******************* Section 7 : RTOS Initialization *******************/

static volatile bool s_usb_device_ready = false;

void sare_usb_device_ready_notify(void)
{
    s_usb_device_ready = true;
}

void sare_rtos_init(void)
{
    memset(&s_shared, 0, sizeof(s_shared));
    s_shared.state           = CART_STATE_IDLE_WAIT_NFC;
    s_shared.led_color       = RGB_COLOR_WHITE;
    s_shared.led_pattern     = RGB_PATTERN_BLINK_SLOW;
    s_shared.bat_mon_enabled = true;

    /* Create Synchronization Primitives */
    const osMutexAttr_t mutex_attr = { .name = "StateMutex" };
    s_state_mutex = osMutexNew(&mutex_attr);

    s_app_evt_queue  = osMessageQueueNew(16U, sizeof(app_event_t),    NULL);
    s_usb_tx_queue   = osMessageQueueNew(8U,  sizeof(usb_tx_msg_t),   NULL);
    s_actuator_queue = osMessageQueueNew(10U, sizeof(actuator_cmd_t), NULL);

    /* Create Software Timers */
    s_temp_fb_timer   = osTimerNew(temp_feedback_timer_cb, osTimerOnce, NULL, NULL);
    s_post_paid_timer = osTimerNew(post_paid_timer_cb,     osTimerOnce, NULL, NULL);

    /* Create Worker Threads (fitted comfortably within 20 KB FreeRTOS heap) */
    const osThreadAttr_t usb_rx_attr = {
        .name = "UsbRxTask", .stack_size = 512U * 4U, .priority = osPriorityHigh
    };
    const osThreadAttr_t usb_tx_attr = {
        .name = "UsbTxTask", .stack_size = 384U * 4U, .priority = osPriorityAboveNormal
    };
    const osThreadAttr_t app_attr = {
        .name = "AppCtrlTask", .stack_size = 512U * 4U, .priority = osPriorityAboveNormal
    };
    const osThreadAttr_t lc_attr = {
        .name = "LoadCellTask", .stack_size = 320U * 4U, .priority = osPriorityAboveNormal
    };
    const osThreadAttr_t nfc_attr = {
        .name = "NfcTask", .stack_size = 320U * 4U, .priority = osPriorityNormal
    };
    const osThreadAttr_t gps_bat_attr = {
        .name = "GpsBatTask", .stack_size = 448U * 4U, .priority = osPriorityNormal
    };
    const osThreadAttr_t act_attr = {
        .name = "ActuatorTask", .stack_size = 320U * 4U, .priority = osPriorityNormal
    };

    s_usb_rx_tid   = osThreadNew(usb_rx_task_entry,   NULL, &usb_rx_attr);
    s_usb_tx_tid   = osThreadNew(usb_tx_task_entry,   NULL, &usb_tx_attr);
    s_app_ctrl_tid = osThreadNew(app_ctrl_task_entry, NULL, &app_attr);
    s_loadcell_tid = osThreadNew(loadcell_task_entry, NULL, &lc_attr);
    s_nfc_tid      = osThreadNew(nfc_task_entry,      NULL, &nfc_attr);
    s_gps_bat_tid  = osThreadNew(gps_bat_task_entry,  NULL, &gps_bat_attr);
    s_actuator_tid = osThreadNew(actuator_task_entry, NULL, &act_attr);
}

/******************* Section 8 : USB CDC RX & TX Tasks *******************/

static void usb_rx_isr_notify(void)
{
    if (s_usb_rx_tid != NULL) {
        (void)osThreadFlagsSet(s_usb_rx_tid, SARE_USB_RX_FLAG_DATA);
    }
}

static void usb_rx_task_entry(void *arg)
{
    (void)arg;
    char    line_buf[SARE_USB_RX_LINE_MAX_LEN];
    uint16  line_len = 0U;
    uint8_t rx_chunk[64];
    bool    was_connected = false;

    /* Wait cleanly until StartDefaultTask completes MX_USB_DEVICE_Init() */
    while (!s_usb_device_ready) {
        (void)osDelay(5U);
    }

    CDC_RegisterRxCallback(usb_rx_isr_notify);

    for (;;) {
        bool connected = CDC_IsConfigured();
        if (connected && !was_connected) {
            was_connected = true;
            usb_enqueue_line("$EVT,BOOT,FW=2.0,RTOS=1,SYSCLK=84MHz\r\n");
        } else if (!connected) {
            was_connected = false;
        }

        /* Drain any pending bytes from USB CDC lock-free RX ring buffer */
        uint16 n = CDC_ReadBytes(rx_chunk, sizeof(rx_chunk));
        while (n > 0U) {
            for (uint16 i = 0U; i < n; i++) {
                char ch = (char)rx_chunk[i];
                if ((ch == '\r') || (ch == '\n')) {
                    if (line_len > 0U) {
                        line_buf[line_len] = '\0';
                        process_usb_command(line_buf);
                        line_len = 0U;
                    }
                } else if (line_len < (SARE_USB_RX_LINE_MAX_LEN - 1U)) {
                    line_buf[line_len++] = ch;
                } else {
                    line_len = 0U; /* Overflow protection: discard malformed oversized line */
                }
            }
            n = CDC_ReadBytes(rx_chunk, sizeof(rx_chunk));
        }

        /* Wait until USB RX ISR wakes us (or 250ms timeout to detect USB connect/disconnect) */
        (void)osThreadFlagsWait(SARE_USB_RX_FLAG_DATA, osFlagsWaitAny, 250U);
    }
}

static void usb_tx_task_entry(void *arg)
{
    (void)arg;
    usb_tx_msg_t msg;

    for (;;) {
        if (osMessageQueueGet(s_usb_tx_queue, &msg, NULL, osWaitForever) == osOK) {
            if (msg.len == 0U) {
                continue;
            }

            /* 1. Send to Raspberry Pi 5 over USB CDC (retry if IN endpoint busy) */
            if (CDC_IsConfigured()) {
                for (uint8 retry = 0U; retry < 25U; retry++) {
                    uint8_t st = CDC_Transmit_FS((uint8_t *)msg.buf, msg.len);
                    if (st != USBD_BUSY) {
                        break;
                    }
                    (void)osDelay(2U);
                }
            }

#if SARE_UART2_DEBUG_MIRROR
            /* 2. Optional debug console mirror over USART2 (PA2/PA3) */
            (void)HAL_UART_Transmit(&huart2, (uint8_t *)msg.buf, msg.len, 40U);
#endif
        }
    }
}

/******************* Section 9 : USB Command Parser *******************/

static bool post_simple_event(app_event_type_t type)
{
    app_event_t evt = { .type = type };
    return (osMessageQueuePut(s_app_evt_queue, &evt, 0U, 10U) == osOK);
}

/* State-guarded session commands defer $ACK/$ERR to AppCtrlTask so validation is race-free */
static void enqueue_session_cmd(app_event_type_t evt_type, const char *err_tag)
{
    if (!post_simple_event(evt_type)) {
        usb_enqueue_line("$ERR,%s,BUSY\r\n", err_tag);
    }
}

static void process_usb_command(char *line)
{
    /* Trim leading whitespace */
    while ((*line == ' ') || (*line == '\t')) {
        line++;
    }

    /* Strip optional "CMD:" prefix so both "CMD:POS_OK" and "POS_OK" work cleanly */
    const char *cmd = line;
    if (strncmp(cmd, "CMD:", 4U) == 0) {
        cmd += 4U;
    }

    if (strcmp(cmd, "PING") == 0) {
        usb_enqueue_line("$ACK,PING,PONG\r\n");
    } else if (strcmp(cmd, "POS_OK") == 0) {
        enqueue_session_cmd(APP_EVT_CMD_POS_OK, "POS_OK");
    } else if (strcmp(cmd, "ITEM_OK") == 0) {
        enqueue_session_cmd(APP_EVT_CMD_ITEM_OK, "ITEM_OK");
    } else if (strcmp(cmd, "ITEM_REMOVED") == 0) {
        enqueue_session_cmd(APP_EVT_CMD_ITEM_REMOVED, "ITEM_REMOVED");
    } else if ((strcmp(cmd, "CAM_RETRY") == 0) || (strcmp(cmd, "CAM_ERR") == 0)) {
        enqueue_session_cmd(APP_EVT_CMD_CAM_RETRY, "CAM_RETRY");
    } else if ((strcmp(cmd, "PAID") == 0) || (strcmp(cmd, "CHECKOUT") == 0)) {
        enqueue_session_cmd(APP_EVT_CMD_PAID, "PAID");
    } else if (strcmp(cmd, "DOCKED") == 0) {
        post_simple_event(APP_EVT_CMD_DOCKED);
        usb_enqueue_line("$ACK,DOCKED,OK\r\n");
    } else if (strcmp(cmd, "RESET") == 0) {
        post_simple_event(APP_EVT_CMD_RESET);
        usb_enqueue_line("$ACK,RESET,OK\r\n");
    } else if ((strcmp(cmd, "TARE") == 0) || (strcmp(cmd, "TARE=ALL") == 0)) {
        if (s_loadcell_tid != NULL) {
            (void)osThreadFlagsSet(s_loadcell_tid, SARE_LOADCELL_FLAG_TARE_ALL);
        }
        usb_enqueue_line("$ACK,TARE,OK\r\n");
    } else if (strncmp(cmd, "TARE=", 5U) == 0) {
        const char *arg = cmd + 5U;
        if (strcmp(arg, "1") == 0) {
            if (s_loadcell_tid != NULL) {
                (void)osThreadFlagsSet(s_loadcell_tid, SARE_LOADCELL_FLAG_TARE_1);
            }
            usb_enqueue_line("$ACK,TARE,OK,1\r\n");
        } else if (strcmp(arg, "2") == 0) {
            if (s_loadcell_tid != NULL) {
                (void)osThreadFlagsSet(s_loadcell_tid, SARE_LOADCELL_FLAG_TARE_2);
            }
            usb_enqueue_line("$ACK,TARE,OK,2\r\n");
        } else {
            usb_enqueue_line("$ERR,TARE,SHELF\r\n");
        }
    } else if (strncmp(cmd, "CAL=", 4U) == 0) {
        const char *arg = cmd + 4U;
        const char *comma = strchr(arg, ',');
        long shelf = 1L;
        long grams = 0L;
        bool bad_format = false;
        char *endp = NULL;

        if (comma != NULL) {
            shelf = strtol(arg, &endp, 10);
            if ((endp == arg) || (endp != comma)) {
                bad_format = true;
            } else {
                grams = strtol(comma + 1, &endp, 10);
                if ((endp == (comma + 1)) || (*endp != '\0')) {
                    bad_format = true;
                }
            }
        } else {
            grams = strtol(arg, &endp, 10);
            if ((endp == arg) || (*endp != '\0')) {
                bad_format = true;
            }
        }

        if (bad_format) {
            usb_enqueue_line("$ERR,CAL,FORMAT\r\n");
        } else if ((shelf < 1L) || (shelf > (long)ECUAL_HX711_COUNT)) {
            usb_enqueue_line("$ERR,CAL,SHELF\r\n");
        } else if ((grams <= 0L) || (grams > 50000L)) {
            usb_enqueue_line("$ERR,CAL,RANGE\r\n");
        } else {
            uint8 ch = (uint8)(shelf - 1L);
            if (osMutexAcquire(s_state_mutex, 50U) == osOK) {
                s_shared.pending_cal_grams[ch] = (uint32)grams;
                (void)osMutexRelease(s_state_mutex);
            }
            if (s_loadcell_tid != NULL) {
                uint32 flag = (ch == ECUAL_HX711_SHELF_1)
                                  ? SARE_LOADCELL_FLAG_CAL_1
                                  : SARE_LOADCELL_FLAG_CAL_2;
                (void)osThreadFlagsSet(s_loadcell_tid, flag);
            }
            usb_enqueue_line("$ACK,CAL,OK,%ld,%ld\r\n", shelf, grams);
        }
    } else if (strcmp(cmd, "THEFT_ON") == 0) {
        post_simple_event(APP_EVT_CMD_THEFT_ON);
        usb_enqueue_line("$ACK,THEFT_ON,OK\r\n");
    } else if (strcmp(cmd, "THEFT_OFF") == 0) {
        post_simple_event(APP_EVT_CMD_THEFT_OFF);
        usb_enqueue_line("$ACK,THEFT_OFF,OK\r\n");
    } else if (strcmp(cmd, "BAT_LOW") == 0) {
        post_simple_event(APP_EVT_CMD_BAT_LOW);
        usb_enqueue_line("$ACK,BAT_LOW,OK\r\n");
    } else if (strcmp(cmd, "BAT_OK") == 0) {
        post_simple_event(APP_EVT_CMD_BAT_OK);
        usb_enqueue_line("$ACK,BAT_OK,OK\r\n");
    } else if (strncmp(cmd, "BAT_MON=", 8U) == 0) {
        bool en = (atoi(cmd + 8U) != 0);
        if (osMutexAcquire(s_state_mutex, 50U) == osOK) {
            s_shared.bat_mon_enabled = en;
            if (!en) {
                s_shared.bat_low = false;
            }
            (void)osMutexRelease(s_state_mutex);
        }
        if (!en) {
            post_simple_event(APP_EVT_CMD_BAT_OK);
        }
        usb_enqueue_line("$ACK,BAT_MON,%d\r\n", en ? 1 : 0);
    } else if (strncmp(cmd, "GEOFENCE=", 9U) == 0) {
        /* Format: CMD:GEOFENCE=<lat_e6>,<lon_e6>,<radius_m>  (radius=0 -> trigger on any GPS fix) */
        const char *p = cmd + 9U;
        char *endp = NULL;
        long lat = strtol(p, &endp, 10);
        if ((endp != NULL) && (*endp == ',')) {
            long lon = strtol(endp + 1, &endp, 10);
            if ((endp != NULL) && (*endp == ',')) {
                long rad = strtol(endp + 1, NULL, 10);
                if (osMutexAcquire(s_state_mutex, 50U) == osOK) {
                    s_shared.geofence_active = (rad > 0L);
                    s_shared.fence_lat_e6    = (int32)lat;
                    s_shared.fence_lon_e6    = (int32)lon;
                    s_shared.fence_radius_m  = (rad > 0L) ? (uint32)rad : 0UL;
                    (void)osMutexRelease(s_state_mutex);
                }
                usb_enqueue_line("$ACK,GEOFENCE,OK\r\n");
                return;
            }
        }
        usb_enqueue_line("$ERR,GEOFENCE,FORMAT\r\n");
    } else if (strncmp(cmd, "LED=", 4U) == 0) {
        /* Manual override: CMD:LED=RED,FAST or CMD:LED=AUTO */
        const char *arg = cmd + 4U;
        app_event_t evt = { .type = APP_EVT_CMD_LED_OVERRIDE };
        if (strcmp(arg, "AUTO") == 0) {
            evt.data.led.enable = false;
            (void)osMessageQueuePut(s_app_evt_queue, &evt, 0U, 10U);
            usb_enqueue_line("$ACK,LED,AUTO\r\n");
        } else {
            rgb_color_t col = RGB_COLOR_WHITE;
            rgb_pattern_t pat = RGB_PATTERN_BLINK_NORMAL;
            if      (strncmp(arg, "WHITE",  5U) == 0) { col = RGB_COLOR_WHITE;  }
            else if (strncmp(arg, "YELLOW", 6U) == 0) { col = RGB_COLOR_YELLOW; }
            else if (strncmp(arg, "GREEN",  5U) == 0) { col = RGB_COLOR_GREEN;  }
            else if (strncmp(arg, "ORANGE", 6U) == 0) { col = RGB_COLOR_ORANGE; }
            else if (strncmp(arg, "RED",    3U) == 0) { col = RGB_COLOR_RED;    }
            else if (strncmp(arg, "BLUE",   4U) == 0) { col = RGB_COLOR_BLUE;   }
            else if (strncmp(arg, "OFF",    3U) == 0) { col = RGB_COLOR_OFF;    }

            const char *comma = strchr(arg, ',');
            if (comma != NULL) {
                comma++;
                if      (strcmp(comma, "SOLID")  == 0) { pat = RGB_PATTERN_SOLID;        }
                else if (strcmp(comma, "SLOW")   == 0) { pat = RGB_PATTERN_BLINK_SLOW;   }
                else if (strcmp(comma, "FAST")   == 0) { pat = RGB_PATTERN_BLINK_FAST;   }
                else if (strcmp(comma, "DOUBLE") == 0) { pat = RGB_PATTERN_BLINK_DOUBLE; }
            }
            evt.data.led.enable  = true;
            evt.data.led.color   = col;
            evt.data.led.pattern = pat;
            (void)osMessageQueuePut(s_app_evt_queue, &evt, 0U, 10U);
            usb_enqueue_line("$ACK,LED,OK\r\n");
        }
    } else {
        usb_enqueue_line("$ERR,UNKNOWN,%s\r\n", cmd);
    }
}

/******************* Section 10 : Controller Task & State Machine *******************/

static void temp_feedback_timer_cb(void *arg)
{
    (void)arg;
    post_simple_event(APP_EVT_TEMP_FEEDBACK_DONE);
}

static void post_paid_timer_cb(void *arg)
{
    (void)arg;
    post_simple_event(APP_EVT_POST_PAID_TIMEOUT);
}

static void apply_visual_state(void)
{
    rgb_color_t   col = RGB_COLOR_WHITE;
    rgb_pattern_t pat = RGB_PATTERN_BLINK_SLOW;

    if (s_shared.led_override) {
        col = s_shared.override_color;
        pat = s_shared.override_pattern;
    } else if (s_shared.theft_active) {
        /* Highest priority security visual alert: Fast Red Blink */
        col = RGB_COLOR_RED;
        pat = RGB_PATTERN_BLINK_FAST;
    } else if ((s_shared.state == CART_STATE_ITEM_OK) ||
               (s_shared.state == CART_STATE_CAMERA_CONFUSED)) {
        /* Brief product-feedback flashes take visual precedence so shopper sees them */
        col = (s_shared.state == CART_STATE_ITEM_OK) ? RGB_COLOR_GREEN : RGB_COLOR_ORANGE;
        pat = (s_shared.state == CART_STATE_ITEM_OK) ? RGB_PATTERN_BLINK_FAST : RGB_PATTERN_BLINK_DOUBLE;
    } else if (s_shared.bat_low) {
        /* Low battery needs recharge: Red Blink */
        col = RGB_COLOR_RED;
        pat = RGB_PATTERN_BLINK_SLOW;
    } else {
        switch (s_shared.state) {
            case CART_STATE_IDLE_WAIT_NFC:
                col = RGB_COLOR_WHITE;
                pat = RGB_PATTERN_BLINK_SLOW;
                break;

            case CART_STATE_WAIT_POS:
                col = RGB_COLOR_WHITE;
                pat = RGB_PATTERN_BLINK_FAST;
                break;

            case CART_STATE_SHOPPING_DEFAULT:
                col = RGB_COLOR_YELLOW;
                pat = RGB_PATTERN_BLINK_SLOW;
                break;

            case CART_STATE_CHECKOUT_PAID:
                col = RGB_COLOR_BLUE;
                pat = RGB_PATTERN_BLINK_NORMAL;
                break;

            default:
                col = RGB_COLOR_WHITE;
                pat = RGB_PATTERN_BLINK_SLOW;
                break;
        }
    }

    if (osMutexAcquire(s_state_mutex, 50U) == osOK) {
        s_shared.led_color   = col;
        s_shared.led_pattern = pat;
        (void)osMutexRelease(s_state_mutex);
    }

    actuator_set_led(col, pat);
}

static void transition_cart_state(sare_cart_state_t next_state)
{
    sare_cart_state_t old_state = s_shared.state;
    s_shared.state = next_state;

    if (old_state != next_state) {
        usb_enqueue_line("$EVT,STATE,OLD=%s,NEW=%s\r\n",
                         state_to_str(old_state), state_to_str(next_state));
    }

    apply_visual_state();
}

static bool is_shopping_active(sare_cart_state_t st)
{
    return (st == CART_STATE_SHOPPING_DEFAULT) ||
           (st == CART_STATE_ITEM_OK) ||
           (st == CART_STATE_CAMERA_CONFUSED);
}

static void reject_cmd_state(const char *cmd_name, const char *reason)
{
    actuator_play_sound(BUZZER_MELODY_CART_ERROR);
    usb_enqueue_line("$ERR,%s,%s\r\n", cmd_name, reason);
}

static void app_ctrl_task_entry(void *arg)
{
    (void)arg;
    app_event_t evt;
    uint32      last_tlm_tick   = HAL_GetTick();
    uint32      last_siren_tick = 0UL;

    /* Initial boot visual + welcome tone */
    apply_visual_state();
    actuator_play_sound(BUZZER_MELODY_BOOT);

    for (;;) {
        osStatus_t status = osMessageQueueGet(s_app_evt_queue, &evt, NULL, 100U);
        if (status == osOK) {
            switch (evt.type) {
                case APP_EVT_NFC_SCANNED: {
                    /* Always report scanned NFC UID to Raspberry Pi 5 */
                    char uid_str[32];
                    int  pos = 0;
                    for (uint8 i = 0U; (i < evt.data.nfc.uid_len) && (i < NFC_UID_MAX_LEN); i++) {
                        pos += snprintf(uid_str + pos, sizeof(uid_str) - (size_t)pos,
                                        "%02X%s", evt.data.nfc.uid[i],
                                        (i + 1U < evt.data.nfc.uid_len) ? ":" : "");
                    }
                    usb_enqueue_line("$EVT,NFC,UID=%s,SAK=%02X,ATQA=%04X\r\n",
                                     uid_str, evt.data.nfc.sak, evt.data.nfc.atqa);

                    if ((s_shared.state == CART_STATE_IDLE_WAIT_NFC) ||
                        (s_shared.state == CART_STATE_WAIT_POS)) {
                        actuator_play_sound(BUZZER_MELODY_NFC_READ);
                        transition_cart_state(CART_STATE_WAIT_POS);
                    }
                    break;
                }

                case APP_EVT_CMD_POS_OK:
                    if (s_shared.state == CART_STATE_WAIT_POS) {
                        usb_enqueue_line("$ACK,POS_OK,OK\r\n");
                        (void)osTimerStop(s_temp_fb_timer);
                        (void)osTimerStop(s_post_paid_timer);
                        actuator_play_sound(BUZZER_MELODY_CART_READY);
                        transition_cart_state(CART_STATE_SHOPPING_DEFAULT);
                    } else if (s_shared.state == CART_STATE_IDLE_WAIT_NFC) {
                        reject_cmd_state("POS_OK", "NO_NFC");
                    } else {
                        reject_cmd_state("POS_OK", "STATE");
                    }
                    break;

                case APP_EVT_CMD_ITEM_OK:
                    if (is_shopping_active(s_shared.state)) {
                        usb_enqueue_line("$ACK,ITEM_OK,OK\r\n");
                        actuator_play_sound(BUZZER_MELODY_ITEM_ADDED);
                        transition_cart_state(CART_STATE_ITEM_OK);
                        (void)osTimerStart(s_temp_fb_timer, SARE_TEMP_FEEDBACK_MS);
                    } else {
                        reject_cmd_state("ITEM_OK", "STATE");
                    }
                    break;

                case APP_EVT_CMD_ITEM_REMOVED:
                    if (is_shopping_active(s_shared.state)) {
                        usb_enqueue_line("$ACK,ITEM_REMOVED,OK\r\n");
                        actuator_play_sound(BUZZER_MELODY_ITEM_REMOVED);
                    } else {
                        reject_cmd_state("ITEM_REMOVED", "STATE");
                    }
                    break;

                case APP_EVT_CMD_CAM_RETRY:
                    if (is_shopping_active(s_shared.state)) {
                        usb_enqueue_line("$ACK,CAM_RETRY,OK\r\n");
                        actuator_play_sound(BUZZER_MELODY_CART_ERROR);
                        transition_cart_state(CART_STATE_CAMERA_CONFUSED);
                        (void)osTimerStart(s_temp_fb_timer, SARE_TEMP_FEEDBACK_MS);
                    } else {
                        reject_cmd_state("CAM_RETRY", "STATE");
                    }
                    break;

                case APP_EVT_TEMP_FEEDBACK_DONE:
                    if ((s_shared.state == CART_STATE_ITEM_OK) ||
                        (s_shared.state == CART_STATE_CAMERA_CONFUSED)) {
                        transition_cart_state(CART_STATE_SHOPPING_DEFAULT);
                    }
                    break;

                case APP_EVT_CMD_PAID:
                    if (is_shopping_active(s_shared.state)) {
                        usb_enqueue_line("$ACK,PAID,OK\r\n");
                        (void)osTimerStop(s_temp_fb_timer);
                        actuator_play_sound(BUZZER_MELODY_SUCCESS);
                        transition_cart_state(CART_STATE_CHECKOUT_PAID);
                        (void)osTimerStart(s_post_paid_timer, SARE_POST_PAID_RESET_MS);
                    } else {
                        reject_cmd_state("PAID", "STATE");
                    }
                    break;

                case APP_EVT_POST_PAID_TIMEOUT:
                    if (s_shared.state == CART_STATE_CHECKOUT_PAID) {
                        usb_enqueue_line("$EVT,DOCK_RESET,TIMEOUT_3MIN\r\n");
                        if (s_loadcell_tid != NULL) {
                            (void)osThreadFlagsSet(s_loadcell_tid, SARE_LOADCELL_FLAG_TARE_ALL);
                        }
                        transition_cart_state(CART_STATE_IDLE_WAIT_NFC);
                    }
                    break;

                case APP_EVT_CMD_DOCKED:
                    (void)osTimerStop(s_temp_fb_timer);
                    (void)osTimerStop(s_post_paid_timer);
                    actuator_play_sound(BUZZER_MELODY_DOCKED);
                    if (s_loadcell_tid != NULL) {
                        (void)osThreadFlagsSet(s_loadcell_tid, SARE_LOADCELL_FLAG_TARE_ALL);
                    }
                    transition_cart_state(CART_STATE_IDLE_WAIT_NFC);
                    break;

                case APP_EVT_CMD_RESET:
                    (void)osTimerStop(s_temp_fb_timer);
                    (void)osTimerStop(s_post_paid_timer);
                    s_shared.theft_active = false;
                    s_shared.led_override = false;
                    transition_cart_state(CART_STATE_IDLE_WAIT_NFC);
                    break;

                case APP_EVT_BTN_STAFF_CALL:
                    actuator_play_sound(BUZZER_MELODY_STAFF_CALL);
                    usb_enqueue_line("$EVT,BTN,STAFF_CALL\r\n");
                    break;

                case APP_EVT_WEIGHT_DELTA:
                    usb_enqueue_line("$EVT,WEIGHT_DELTA,SH=%u,W_MG=%ld,DLT_MG=%ld,TOT_MG=%ld,STB=1\r\n",
                                     evt.data.weight.shelf,
                                     (long)evt.data.weight.weight_mg,
                                     (long)evt.data.weight.delta_mg,
                                     (long)evt.data.weight.total_mg);
                    break;

                case APP_EVT_BAT_LOW_CHANGED:
                    if (s_shared.bat_mon_enabled) {
                        s_shared.bat_low = evt.data.bat.is_low;
                        if (evt.data.bat.is_low) {
                            usb_enqueue_line("$EVT,BAT,LOW,MV=%u,PCT=%u\r\n",
                                             evt.data.bat.mv, evt.data.bat.pct);
                        } else {
                            usb_enqueue_line("$EVT,BAT,OK,MV=%u,PCT=%u\r\n",
                                             evt.data.bat.mv, evt.data.bat.pct);
                        }
                        apply_visual_state();
                    }
                    break;

                case APP_EVT_CMD_BAT_LOW:
                    s_shared.bat_low = true;
                    apply_visual_state();
                    break;

                case APP_EVT_CMD_BAT_OK:
                    s_shared.bat_low = false;
                    apply_visual_state();
                    break;

                case APP_EVT_GPS_THEFT_DETECTED:
                    if (!s_shared.theft_active) {
                        s_shared.theft_active = true;
                        last_siren_tick = HAL_GetTick();
                        actuator_play_sound(BUZZER_MELODY_THEFT_ALARM);
                        apply_visual_state();
                    }
                    usb_enqueue_line("$EVT,GPS,OUTDOOR_THEFT,LAT=%ld,LON=%ld,SATS=%u\r\n",
                                     (long)evt.data.gps.lat_e6,
                                     (long)evt.data.gps.lon_e6,
                                     evt.data.gps.sats);
                    break;

                case APP_EVT_CMD_THEFT_ON:
                    s_shared.theft_active = true;
                    last_siren_tick = HAL_GetTick();
                    actuator_play_sound(BUZZER_MELODY_THEFT_ALARM);
                    apply_visual_state();
                    break;

                case APP_EVT_CMD_THEFT_OFF:
                    s_shared.theft_active = false;
                    apply_visual_state();
                    break;

                case APP_EVT_CMD_LED_OVERRIDE:
                    s_shared.led_override     = evt.data.led.enable;
                    s_shared.override_color   = evt.data.led.color;
                    s_shared.override_pattern = evt.data.led.pattern;
                    apply_visual_state();
                    break;

                default:
                    break;
            }
        }

        /* Repeat theft siren burst every 1.2s while theft alarm is active */
        uint32 now = HAL_GetTick();
        if (s_shared.theft_active && ((now - last_siren_tick) >= 1200UL)) {
            last_siren_tick = now;
            actuator_play_sound(BUZZER_MELODY_THEFT_ALARM);
        }

        /* Periodic telemetry broadcast to RPi 5 */
        if ((now - last_tlm_tick) >= SARE_TLM_PERIOD_MS) {
            last_tlm_tick = now;
            publish_telemetry_frame();
        }
    }
}

/******************* Section 11 : Sensor & Actuator Worker Tasks *******************/

static void loadcell_task_entry(void *arg)
{
    (void)arg;
    static const uint32 tare_flags[ECUAL_HX711_COUNT] = {
        SARE_LOADCELL_FLAG_TARE_1,
        SARE_LOADCELL_FLAG_TARE_2
    };
    static const uint32 cal_flags[ECUAL_HX711_COUNT] = {
        SARE_LOADCELL_FLAG_CAL_1,
        SARE_LOADCELL_FLAG_CAL_2
    };

    int32 settled_baseline_mg[ECUAL_HX711_COUNT] = { 0, 0 };
    bool  prev_stable[ECUAL_HX711_COUNT]         = { false, false };

    /* Brief power-up settling delay inside RTOS (does NOT delay USB boot!) */
    (void)osDelay(450U);
    (void)ecual_hx711_tare(8U);

    for (;;) {
        uint32 flags = osThreadFlagsGet();

        for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
            if ((flags & tare_flags[i]) != 0UL) {
                (void)osThreadFlagsClear(tare_flags[i]);
                (void)ecual_hx711_ch_tare(i, 8U);
                settled_baseline_mg[i] = 0;
                prev_stable[i]         = false;
            }
            if ((flags & cal_flags[i]) != 0UL) {
                (void)osThreadFlagsClear(cal_flags[i]);
                uint32 cal_g = 0U;
                if (osMutexAcquire(s_state_mutex, 50U) == osOK) {
                    cal_g = s_shared.pending_cal_grams[i];
                    (void)osMutexRelease(s_state_mutex);
                }
                if (cal_g > 0U) {
                    (void)ecual_hx711_ch_calibrate(i, cal_g, 8U);
                    settled_baseline_mg[i] = (int32)(cal_g * 1000UL);
                    prev_stable[i]         = false;
                }
            }
        }

        ecual_hx711_task();

        int32 w_mg[ECUAL_HX711_COUNT]  = { 0, 0 };
        bool  has_w[ECUAL_HX711_COUNT] = { false, false };
        bool  stb[ECUAL_HX711_COUNT]   = { false, false };
        bool  ok[ECUAL_HX711_COUNT]    = { false, false };
        int32 total_mg                 = 0;

        for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
            has_w[i] = ecual_hx711_ch_get_weight_mg(i, &w_mg[i]);
            stb[i]   = ecual_hx711_ch_is_stable(i);
            ok[i]    = ecual_hx711_ch_is_ready(i) && has_w[i];
            if (has_w[i]) {
                total_mg += w_mg[i];
            } else {
                w_mg[i] = 0;
            }
        }

        if (osMutexAcquire(s_state_mutex, 20U) == osOK) {
            for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
                s_shared.hx_ok[i]         = ok[i];
                s_shared.weight_mg[i]     = w_mg[i];
                s_shared.weight_stable[i] = stb[i];
            }
            s_shared.total_weight_mg = total_mg;
            (void)osMutexRelease(s_state_mutex);
        }

        for (uint8 i = 0U; i < ECUAL_HX711_COUNT; i++) {
            if (has_w[i] && stb[i] && !prev_stable[i]) {
                int32 delta     = w_mg[i] - settled_baseline_mg[i];
                int32 abs_delta = (delta < 0) ? -delta : delta;
                if (abs_delta >= SARE_WEIGHT_DELTA_THRESH_MG) {
                    settled_baseline_mg[i] = w_mg[i];
                    if (osMutexAcquire(s_state_mutex, 20U) == osOK) {
                        s_shared.last_delta_mg = delta;
                        (void)osMutexRelease(s_state_mutex);
                    }
                    app_event_t evt = { .type = APP_EVT_WEIGHT_DELTA };
                    evt.data.weight.shelf     = (uint8)(i + 1U);
                    evt.data.weight.weight_mg = w_mg[i];
                    evt.data.weight.delta_mg  = delta;
                    evt.data.weight.total_mg  = total_mg;
                    (void)osMessageQueuePut(s_app_evt_queue, &evt, 0U, 0U);
                }
            }
            prev_stable[i] = stb[i];
        }

        (void)osDelay(25U);
    }
}

static void nfc_task_entry(void *arg)
{
    (void)arg;
    nfc_card_t card;
    uint8      last_uid[NFC_UID_MAX_LEN] = {0};
    uint8      last_uid_len = 0U;
    bool       was_present  = false;
    uint32     last_emit_tick = 0UL;
    uint32     last_reinit_tick = 0UL;

    for (;;) {
        if (!ecual_nfc_is_ready()) {
            uint32 now = HAL_GetTick();
            if ((now - last_reinit_tick) >= SARE_NFC_REINIT_RETRY_MS) {
                last_reinit_tick = now;
                (void)ecual_nfc_try_reinit();
            }
        } else {
            ecual_nfc_task();

            bool present = ecual_nfc_get_card(&card);
            uint32 now   = HAL_GetTick();

            if (present) {
                bool same_uid = (card.uid_len == last_uid_len) &&
                                (memcmp(card.uid, last_uid, card.uid_len) == 0);
                if (!was_present || !same_uid || ((now - last_emit_tick) >= SARE_NFC_REPEAT_COOLDOWN_MS)) {
                    last_uid_len   = (card.uid_len <= NFC_UID_MAX_LEN) ? card.uid_len : NFC_UID_MAX_LEN;
                    memcpy(last_uid, card.uid, last_uid_len);
                    last_emit_tick = now;

                    app_event_t evt = { .type = APP_EVT_NFC_SCANNED };
                    evt.data.nfc.uid_len = last_uid_len;
                    memcpy(evt.data.nfc.uid, card.uid, last_uid_len);
                    evt.data.nfc.sak  = card.sak;
                    evt.data.nfc.atqa = card.atqa;
                    (void)osMessageQueuePut(s_app_evt_queue, &evt, 0U, 10U);
                }
            }
            was_present = present;
        }

        if (osMutexAcquire(s_state_mutex, 20U) == osOK) {
            s_shared.nfc_ok = ecual_nfc_is_ready();
            (void)osMutexRelease(s_state_mutex);
        }

        (void)osDelay(200U);
    }
}

static bool is_gps_outside_geofence(int32 lat_e6, int32 lon_e6)
{
    if (!s_shared.geofence_active || (s_shared.fence_radius_m == 0UL)) {
        /* When indoors/unconfigured fence, getting an outdoor 3D fix itself means cart left building */
        return true;
    }

    int64 dy_m = ((int64)(lat_e6 - s_shared.fence_lat_e6) * 111LL) / 1000LL;
    int64 dx_m = ((int64)(lon_e6 - s_shared.fence_lon_e6) * 96LL) / 1000LL;
    int64 dist_sq = (dx_m * dx_m) + (dy_m * dy_m);
    int64 rad_sq  = (int64)s_shared.fence_radius_m * (int64)s_shared.fence_radius_m;

    return (dist_sq > rad_sq);
}

static void gps_bat_task_entry(void *arg)
{
    (void)arg;
    bool               gnss_booted      = false;
    bool               prev_bat_low     = false;
    uint32             last_bat_tick    = 0UL;
    uint32             fix_start_tick   = 0UL;
    uint32             last_theft_evt   = 0UL;
    sim7600_gps_data_t gps_data;

    for (;;) {
        uint32 now = HAL_GetTick();

        /* 1. Asynchronous GNSS power-on 1s after RTOS boot */
        if (!gnss_booted && (now >= SARE_GPS_POWER_ON_DELAY_MS)) {
            gnss_booted = true;
            (void)ecual_gps_power_on(500UL);
        }

        /* 2. Pump GPS NMEA UART1 ring buffer */
        ecual_gps_task();

        if (E_OK == ecual_gps_get_data(&gps_data)) {
            if (osMutexAcquire(s_state_mutex, 20U) == osOK) {
                s_shared.gps_fix    = gps_data.valid;
                s_shared.gps_sats   = gps_data.sats_used;
                s_shared.gps_lat_e6 = gps_data.lat_e6;
                s_shared.gps_lon_e6 = gps_data.lon_e6;
                (void)osMutexRelease(s_state_mutex);
            }

            /* Local GPS theft monitor: 3D fix >= 3 satellites continuously >= 3s (and not paid) */
            bool is_paid_session = (s_shared.state == CART_STATE_CHECKOUT_PAID);
            bool outdoor_trigger = gps_data.valid && (gps_data.sats_used >= 3U) &&
                                   !is_paid_session &&
                                   is_gps_outside_geofence(gps_data.lat_e6, gps_data.lon_e6);
            if (outdoor_trigger) {
                if (fix_start_tick == 0UL) {
                    fix_start_tick = now;
                } else if (((now - fix_start_tick) >= SARE_THEFT_FIX_DEBOUNCE_MS) &&
                           ((last_theft_evt == 0UL) || ((now - last_theft_evt) >= 5000UL))) {
                    last_theft_evt = now;
                    app_event_t evt = { .type = APP_EVT_GPS_THEFT_DETECTED };
                    evt.data.gps.lat_e6 = gps_data.lat_e6;
                    evt.data.gps.lon_e6 = gps_data.lon_e6;
                    evt.data.gps.sats   = gps_data.sats_used;
                    (void)osMessageQueuePut(s_app_evt_queue, &evt, 0U, 0U);
                }
            } else {
                fix_start_tick = 0UL;
            }
        }

        /* 3. Periodic Battery ADC read on PA0 */
        if ((now - last_bat_tick) >= SARE_BAT_SAMPLE_PERIOD_MS) {
            last_bat_tick = now;
            ecual_battery_task();

            uint16 mv  = ecual_battery_get_mv();
            uint8  pct = ecual_battery_get_pct();
            bool   low = ecual_battery_is_low();

            if (osMutexAcquire(s_state_mutex, 20U) == osOK) {
                s_shared.bat_mv  = mv;
                s_shared.bat_pct = pct;
                (void)osMutexRelease(s_state_mutex);
            }

            if (low != prev_bat_low) {
                prev_bat_low = low;
                app_event_t evt = { .type = APP_EVT_BAT_LOW_CHANGED };
                evt.data.bat.mv     = mv;
                evt.data.bat.pct    = pct;
                evt.data.bat.is_low = low;
                (void)osMessageQueuePut(s_app_evt_queue, &evt, 0U, 0U);
            }
        }

        (void)osDelay(50U);
    }
}

static void on_button_callback(struct button_s *btn, button_event_t event, void *user_data)
{
    (void)btn;
    (void)user_data;

    if ((event == BUTTON_EVENT_CLICK) || (event == BUTTON_EVENT_LONG_PRESS)) {
        post_simple_event(APP_EVT_BTN_STAFF_CALL);
    }
}

static void actuator_task_entry(void *arg)
{
    (void)arg;
    actuator_cmd_t cmd;

    ecual_button_set_callback(on_button_callback, NULL);

    for (;;) {
        /* Drain pending actuator commands */
        while (osMessageQueueGet(s_actuator_queue, &cmd, NULL, 0U) == osOK) {
            switch (cmd.type) {
                case ACT_CMD_RGB_PATTERN:
                    (void)ecual_rgb_set_pattern(cmd.color, cmd.pattern);
                    break;
                case ACT_CMD_BUZZER_PRESET:
                    (void)ecual_buzzer_play_preset(cmd.melody);
                    break;
                case ACT_CMD_BUZZER_STOP:
                    (void)ecual_buzzer_stop();
                    break;
                default:
                    break;
            }
        }

        /* Service RGB blinking, Buzzer sequencer, and Button debouncing */
        ecual_rgb_task();
        ecual_buzzer_task();
        ecual_button_task();

        (void)osDelay(15U);
    }
}

/******************* Section 12 : Helper Utilities *******************/

static void usb_enqueue_line(const char *fmt, ...)
{
    if (s_usb_tx_queue == NULL) { return; }

    usb_tx_msg_t msg;
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(msg.buf, sizeof(msg.buf), fmt, args);
    va_end(args);

    if (n > 0) {
        msg.len = (n >= (int)sizeof(msg.buf)) ? (uint16)(sizeof(msg.buf) - 1U) : (uint16)n;
        (void)osMessageQueuePut(s_usb_tx_queue, &msg, 0U, 5U);
    }
}

static void actuator_set_led(rgb_color_t color, rgb_pattern_t pattern)
{
    if (s_actuator_queue == NULL) { return; }
    actuator_cmd_t cmd = {
        .type    = ACT_CMD_RGB_PATTERN,
        .color   = color,
        .pattern = pattern
    };
    (void)osMessageQueuePut(s_actuator_queue, &cmd, 0U, 5U);
}

static void actuator_play_sound(buzzer_preset_t melody)
{
    if (s_actuator_queue == NULL) { return; }
    actuator_cmd_t cmd = {
        .type   = ACT_CMD_BUZZER_PRESET,
        .melody = melody
    };
    (void)osMessageQueuePut(s_actuator_queue, &cmd, 0U, 5U);
}

static void publish_telemetry_frame(void)
{
    sare_shared_state_t snap;

    if (osMutexAcquire(s_state_mutex, 20U) == osOK) {
        snap = s_shared;
        (void)osMutexRelease(s_state_mutex);
    } else {
        return;
    }

    usb_enqueue_line(
        "$TLM,ST=%s,LED=%s,W1_MG=%ld,W2_MG=%ld,W_MG=%ld,DLT_MG=%ld,STB1=%u,STB2=%u,BAT_MV=%u,BAT_PCT=%u,BAT_LOW=%u,GPS_FIX=%u,SATS=%u,LAT=%ld,LON=%ld,THEFT=%u,NFC_OK=%u,HX1_OK=%u,HX2_OK=%u\r\n",
        state_to_str(snap.state),
        led_to_str(snap.led_color, snap.led_pattern),
        (long)snap.weight_mg[ECUAL_HX711_SHELF_1],
        (long)snap.weight_mg[ECUAL_HX711_SHELF_2],
        (long)snap.total_weight_mg,
        (long)snap.last_delta_mg,
        snap.weight_stable[ECUAL_HX711_SHELF_1] ? 1U : 0U,
        snap.weight_stable[ECUAL_HX711_SHELF_2] ? 1U : 0U,
        snap.bat_mv,
        snap.bat_pct,
        snap.bat_low ? 1U : 0U,
        snap.gps_fix ? 1U : 0U,
        snap.gps_sats,
        (long)snap.gps_lat_e6,
        (long)snap.gps_lon_e6,
        snap.theft_active ? 1U : 0U,
        snap.nfc_ok ? 1U : 0U,
        snap.hx_ok[ECUAL_HX711_SHELF_1] ? 1U : 0U,
        snap.hx_ok[ECUAL_HX711_SHELF_2] ? 1U : 0U
    );
}

static const char *state_to_str(sare_cart_state_t st)
{
    switch (st) {
        case CART_STATE_IDLE_WAIT_NFC:    return "IDLE_WAIT_NFC";
        case CART_STATE_WAIT_POS:         return "WAIT_POS";
        case CART_STATE_SHOPPING_DEFAULT: return "SHOPPING";
        case CART_STATE_ITEM_OK:          return "ITEM_OK";
        case CART_STATE_CAMERA_CONFUSED:  return "CAM_RETRY";
        case CART_STATE_CHECKOUT_PAID:    return "PAID_WAIT_3M";
        default:                          return "UNKNOWN";
    }
}

static const char *led_to_str(rgb_color_t col, rgb_pattern_t pat)
{
    const char *c = "OFF";
    switch (col) {
        case RGB_COLOR_WHITE:  c = "WHITE";  break;
        case RGB_COLOR_YELLOW: c = "YELLOW"; break;
        case RGB_COLOR_GREEN:  c = "GREEN";  break;
        case RGB_COLOR_ORANGE: c = "ORANGE"; break;
        case RGB_COLOR_RED:    c = "RED";    break;
        case RGB_COLOR_BLUE:   c = "BLUE";   break;
        default:               c = "CUSTOM"; break;
    }

    if (col == RGB_COLOR_OFF) { return "OFF"; }
    if (pat == RGB_PATTERN_SOLID) { return c; }

    switch (col) {
        case RGB_COLOR_WHITE:  return (pat == RGB_PATTERN_BLINK_FAST) ? "WHITE_FAST" : "WHITE_BLINK";
        case RGB_COLOR_YELLOW: return "YELLOW_BLINK";
        case RGB_COLOR_GREEN:  return "GREEN_BLINK";
        case RGB_COLOR_ORANGE: return "ORANGE_BLINK";
        case RGB_COLOR_RED:    return (pat == RGB_PATTERN_BLINK_FAST) ? "RED_FAST" : "RED_BLINK";
        case RGB_COLOR_BLUE:   return "BLUE_BLINK";
        default:               return "BLINK";
    }
}
