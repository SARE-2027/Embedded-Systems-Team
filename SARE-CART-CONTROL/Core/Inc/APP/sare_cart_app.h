/******************* Section 0 : File Guard *******************/

#ifndef __SARE_CART_APP_H
#define __SARE_CART_APP_H

/******************* Section 1 : Includes *******************/

#include <stdint.h>
#include <stdbool.h>

/******************* Section 2 : Macros Declarations *******************/

/* Timing constants (ms) */
#define SARE_POST_PAID_RESET_MS       (180000UL) /* 3 minutes after payment -> White Blink */
#define SARE_TEMP_FEEDBACK_MS         (3500UL)   /* Green/Orange alert duration before returning to Yellow */
#define SARE_TLM_PERIOD_MS            (500UL)    /* USB CDC Telemetry broadcast period */
#define SARE_THEFT_FIX_DEBOUNCE_MS    (3000UL)   /* Continuous outdoor GPS fix duration to trigger theft */
#define SARE_WEIGHT_DELTA_THRESH_MG   (5000)     /* 5.0 g threshold to trigger WEIGHT_DELTA event */
#define SARE_UART2_DEBUG_MIRROR       (1U)       /* 1 = also mirror outgoing CDC frames to USART2 */

/************** Section 3 : User Defined Data Types **************/

/* SARE Cart System State Machine */
typedef enum {
    CART_STATE_IDLE_WAIT_NFC = 0, /* White Blink: Waiting for customer NFC */
    CART_STATE_WAIT_POS,          /* White Fast Blink: NFC read, waiting for POS Visa OK from RPi */
    CART_STATE_SHOPPING_DEFAULT,  /* Yellow Blink: Active shopping default state */
    CART_STATE_ITEM_OK,           /* Green Blink (3.5s): 2 Cameras + Weight confirmed product */
    CART_STATE_CAMERA_CONFUSED,   /* Orange Blink (3.5s): Camera error -> ask customer to re-show item */
    CART_STATE_CHECKOUT_PAID      /* Blue Blink (3 min): Paid automatically -> auto reset to White */
} sare_cart_state_t;

/*************** Section 4 : Software Interfaces Declarations ***************/

/**
 * @brief  Create all FreeRTOS synchronization primitives, timers, and threads.
 *         Called from MX_FREERTOS_Init() before osKernelStart().
 */
void sare_rtos_init(void);

/**
 * @brief  Notify RTOS tasks that MX_USB_DEVICE_Init() has completed inside StartDefaultTask.
 */
void sare_usb_device_ready_notify(void);

#endif /* __SARE_CART_APP_H */
