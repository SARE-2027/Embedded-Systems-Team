/******************* Section 0 : File Header *******************/

/**
 *  battery.c  -  ADC Battery Voltage Monitor Driver (STM32F401RCTx)
 *
 *  Samples ADC1 channel (e.g. PA0 / ADC1_IN0) through a resistor voltage divider,
 *  averages multiple conversions, applies fixed-point EMA smoothing, computes SoC %,
 *  and raises low-battery flag with hysteresis.
 */

/******************* Section 1 : Includes *******************/

#include "../../../Inc/ECUAL/Battery/battery.h"

/******************* Section 2 : Macros Declarations *******************/

#define BATTERY_CONV_TIMEOUT_MS       (10UL)
#define BATTERY_LOW_DEBOUNCE_SAMPLES  (3U)

/************** Section 4 : Static Helper Functions **************/

static uint16 battery_sample_once(ADC_TypeDef *adc, uint8 channel, bool *ok)
{
    uint32 start;

    if (adc == NULL) {
        *ok = false;
        return 0U;
    }

    /* Enable ADC if disabled */
    if ((adc->CR2 & ADC_CR2_ADON) == 0U) {
        adc->CR2 |= ADC_CR2_ADON;
    }

    /* Configure single regular conversion on selected channel */
    adc->SQR1 &= ~ADC_SQR1_L;
    adc->SQR3  = (uint32)(channel & 0x1FU);

    /* Clear EOC flag & start conversion */
    adc->SR  &= ~(ADC_SR_EOC | ADC_SR_STRT);
    adc->CR2 |= ADC_CR2_SWSTART;

    start = HAL_GetTick();
    while ((adc->SR & ADC_SR_EOC) == 0U) {
        if ((HAL_GetTick() - start) >= BATTERY_CONV_TIMEOUT_MS) {
            *ok = false;
            return 0U;
        }
    }

    *ok = true;
    return (uint16)(adc->DR & 0x0FFFU);
}

/*************** Section 5 : Software Interfaces Definitions (APIs) ***************/

Std_ReturnType battery_init(battery_t *bat, const battery_cfg_t *cfg)
{
    if ((bat == NULL) || (cfg == NULL) || (cfg->adc == NULL) || (cfg->div_div == 0U)) {
        return E_NOT_OK;
    }

    bat->cfg              = *cfg;
    bat->raw_adc          = 0U;
    bat->voltage_mv       = 0U;
    bat->percent          = 0U;
    bat->low_debounce_cnt = 0U;
    bat->is_low           = false;
    bat->valid            = false;

    /* Ensure ADC1 peripheral clock & GPIO PA0 analog mode are active */
    if (cfg->adc == ADC1) {
        __HAL_RCC_ADC1_CLK_ENABLE();
    }

    return E_OK;
}

void battery_task(battery_t *bat)
{
    if ((bat == NULL) || (bat->cfg.adc == NULL)) {
        return;
    }

    uint32 sum = 0UL;
    uint8  good = 0U;

    for (uint8 i = 0U; i < BATTERY_DEFAULT_SAMPLES; i++) {
        bool ok = false;
        uint16 sample = battery_sample_once(bat->cfg.adc, bat->cfg.channel, &ok);
        if (ok) {
            sum += (uint32)sample;
            good++;
        }
    }

    if (good == 0U) {
        return;
    }

    uint16 avg_raw = (uint16)(sum / (uint32)good);
    bat->raw_adc = avg_raw;

    /* Convert raw ADC counts -> pin mV -> divided battery mV (fixed-point 32-bit) */
    uint32 pin_mv = ((uint32)avg_raw * (uint32)bat->cfg.vref_mv) / BATTERY_ADC_MAX_COUNTS;
    uint32 inst_mv = (pin_mv * (uint32)bat->cfg.div_mul) / (uint32)bat->cfg.div_div;

    if (!bat->valid) {
        bat->voltage_mv = (uint16)inst_mv;
        bat->valid      = true;
    } else {
        /* Smooth 75% old + 25% new to suppress step motor / buzzer load dips */
        bat->voltage_mv = (uint16)(((uint32)bat->voltage_mv * 3UL + inst_mv) / 4UL);
    }

    /* Map to 0-100 % */
    if (bat->voltage_mv <= bat->cfg.empty_mv) {
        bat->percent = 0U;
    } else if (bat->voltage_mv >= bat->cfg.full_mv) {
        bat->percent = 100U;
    } else {
        uint32 span = (uint32)(bat->cfg.full_mv - bat->cfg.empty_mv);
        uint32 num  = (uint32)(bat->voltage_mv - bat->cfg.empty_mv) * 100UL;
        bat->percent = (span > 0UL) ? (uint8)(num / span) : 0U;
    }

    /* Hysteresis + debounce for low battery threshold */
    if (!bat->is_low) {
        if (bat->voltage_mv <= bat->cfg.low_mv) {
            if (bat->low_debounce_cnt < BATTERY_LOW_DEBOUNCE_SAMPLES) {
                bat->low_debounce_cnt++;
            }
            if (bat->low_debounce_cnt >= BATTERY_LOW_DEBOUNCE_SAMPLES) {
                bat->is_low = true;
            }
        } else {
            bat->low_debounce_cnt = 0U;
        }
    } else {
        if (bat->voltage_mv >= bat->cfg.recover_mv) {
            bat->is_low           = false;
            bat->low_debounce_cnt = 0U;
        }
    }
}

uint16 battery_get_mv(const battery_t *bat)
{
    return (bat != NULL) ? bat->voltage_mv : 0U;
}

uint8 battery_get_percent(const battery_t *bat)
{
    return (bat != NULL) ? bat->percent : 0U;
}

bool battery_is_low(const battery_t *bat)
{
    return (bat != NULL) ? bat->is_low : false;
}

uint16 battery_get_raw_adc(const battery_t *bat)
{
    return (bat != NULL) ? bat->raw_adc : 0U;
}

bool battery_is_valid(const battery_t *bat)
{
    return (bat != NULL) ? bat->valid : false;
}
