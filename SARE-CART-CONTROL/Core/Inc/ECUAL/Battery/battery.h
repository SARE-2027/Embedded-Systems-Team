/******************* Section 0 : File Guard *******************/

#ifndef __BATTERY_H
#define __BATTERY_H

/******************* Section 1 : Includes *******************/

#include "../../MCAL/mcal_std_types.h"

/******************* Section 2 : Macros Declarations *******************/

#define BATTERY_VERSION_MAJOR         (1U)
#define BATTERY_VERSION_MINOR         (0U)
#define BATTERY_VERSION_PATCH         (0U)

#define BATTERY_ADC_MAX_COUNTS        (4095UL)
#define BATTERY_DEFAULT_SAMPLES       (8U)

/************** Section 4 : User Defined Data Types & Variables Declarations **************/

typedef struct {
    ADC_TypeDef *adc;             /* ADC peripheral instance (e.g. ADC1)      */
    uint8        channel;         /* ADC channel number (e.g. 0 = PA0)        */
    uint16       vref_mv;         /* MCU analog reference in mV (3300 mV)     */
    uint16       div_mul;         /* Voltage divider numerator: (R1 + R2)     */
    uint16       div_div;         /* Voltage divider denominator: R2          */
    uint16       empty_mv;        /* 0% battery voltage in mV (e.g. 9900 mV)  */
    uint16       low_mv;          /* Low-battery alert threshold (e.g. 10600) */
    uint16       recover_mv;      /* Hysteresis recovery threshold (11000)    */
    uint16       full_mv;         /* 100% battery voltage in mV (12600 mV)    */
} battery_cfg_t;

typedef struct {
    battery_cfg_t cfg;
    uint16        raw_adc;
    uint16        voltage_mv;
    uint8         percent;
    uint8         low_debounce_cnt;
    bool          is_low;
    bool          valid;
} battery_t;

/*************** Section 5 : Software Interfaces Declarations (APIs) ***************/

Std_ReturnType battery_init(battery_t *bat, const battery_cfg_t *cfg);
void           battery_task(battery_t *bat);
uint16         battery_get_mv(const battery_t *bat);
uint8          battery_get_percent(const battery_t *bat);
bool           battery_is_low(const battery_t *bat);
uint16         battery_get_raw_adc(const battery_t *bat);
bool           battery_is_valid(const battery_t *bat);

#endif /* __BATTERY_H */
