/******************* Section 0 : File Header *******************/

/**
 *  rgb_led.c  -  Universal RGB LED Strip Driver (STM32F401RCTx)
 *
 *  Features:
 *    - Supports both Hardware Timer PWM (e.g. TIM4 CH2/CH3/CH4 on PB7/PB8/PB9)
 *      with zero CPU flicker, AND software GPIO fallback when tim == NULL.
 *    - Supports both Common Anode and Common Cathode LED strips.
 *    - Rich preset color palette + 24-bit custom RGB + brightness scaling.
 *    - Built-in non-blocking blink pattern engine (SOLID / SLOW / NORMAL / FAST / DOUBLE).
 */

/******************* Section 1 : Includes *******************/

#include "../../../Inc/ECUAL/RGB_LED/rgb_led.h"

/******************* Section 2 : Macros Declarations *******************/

#define RGB_DEFAULT_BRIGHTNESS        (100U)

/******************* Section 3 : Variables Definitions *******************/

/* Preset Color Table: maps rgb_color_t to standard (R, G, B) triples */
static const rgb_color_val_t m_color_palette[] = {
    [RGB_COLOR_OFF]        = {   0U,   0U,   0U },
    [RGB_COLOR_RED]        = { 255U,   0U,   0U },
    [RGB_COLOR_GREEN]      = {   0U, 255U,   0U },
    [RGB_COLOR_BLUE]       = {   0U,   0U, 255U },
    [RGB_COLOR_WHITE]      = { 255U, 255U, 255U },
    [RGB_COLOR_WARM_WHITE] = { 255U, 230U, 180U },
    [RGB_COLOR_YELLOW]     = { 255U, 255U,   0U },
    [RGB_COLOR_CYAN]       = {   0U, 255U, 255U },
    [RGB_COLOR_MAGENTA]    = { 255,    0U, 255U },
    [RGB_COLOR_ORANGE]     = { 255U, 120U,   0U },
    [RGB_COLOR_PURPLE]     = { 160U,  32U, 240U },
    [RGB_COLOR_PINK]       = { 255U, 105U, 180U },
    [RGB_COLOR_AMBER]      = { 255U, 191U,   0U },
    [RGB_COLOR_LIME]       = {  50U, 205U,  50U },
    [RGB_COLOR_TEAL]       = {   0U, 128U, 128U },
    [RGB_COLOR_INDIGO]     = {  75U,   0U, 130U },
    [RGB_COLOR_GOLD]       = { 255U, 215U,   0U },
    [RGB_COLOR_VIOLET]     = { 238U, 130U, 238U },
    [RGB_COLOR_TURQUOISE]  = {  64U, 224U, 208U }
};

#define PALETTE_SIZE (sizeof(m_color_palette) / sizeof(m_color_palette[0]))

/************** Section 4 : Helper Functions Declarations **************/

static GPIO_TypeDef *rgb_led_port_of(uint8 pin_id);
static void          rgb_led_gpio_clk_enable(const GPIO_TypeDef *port);
static void          rgb_led_tim_clk_enable(const TIM_TypeDef *tim);
static uint32        rgb_led_tim_clk_hz(const TIM_TypeDef *tim);
static void          rgb_led_hw_pwm_cfg_ch(TIM_TypeDef *tim, uint8 ch);
static void          rgb_led_hw_pwm_set_ch(TIM_TypeDef *tim, uint8 ch, rgb_led_type_t type, uint8 val);
static void          rgb_led_write_channel(GPIO_TypeDef *port, uint16 pin, rgb_led_type_t type, bool state);
static void          rgb_led_update_active_val(rgb_led_t *led);
static void          rgb_led_apply_output(rgb_led_t *led, bool output_on);

/*************** Section 5 : Software Interfaces Definitions (APIs) ****************/

Std_ReturnType rgb_led_init(rgb_led_t *led, const rgb_led_cfg_t *cfg)
{
    GPIO_InitTypeDef gpio = {0};

    if ((NULL == led) || (NULL == cfg)) {
        return E_NOT_OK;
    }

    led->red_port   = rgb_led_port_of(cfg->red_pin);
    led->red_pin    = (uint16)(1U << (cfg->red_pin & 0x0FU));
    led->green_port = rgb_led_port_of(cfg->green_pin);
    led->green_pin  = (uint16)(1U << (cfg->green_pin & 0x0FU));
    led->blue_port  = rgb_led_port_of(cfg->blue_pin);
    led->blue_pin   = (uint16)(1U << (cfg->blue_pin & 0x0FU));

    if ((NULL == led->red_port) || (NULL == led->green_port) || (NULL == led->blue_port)) {
        return E_NOT_OK;
    }

    led->type           = cfg->type;
    led->tim            = cfg->tim;
    led->red_ch         = cfg->red_ch;
    led->green_ch       = cfg->green_ch;
    led->blue_ch        = cfg->blue_ch;
    led->brightness     = RGB_DEFAULT_BRIGHTNESS;
    led->current_color  = RGB_COLOR_OFF;
    led->pattern        = RGB_PATTERN_SOLID;
    led->target_val     = (rgb_color_val_t){0U, 0U, 0U};
    led->active_val     = (rgb_color_val_t){0U, 0U, 0U};
    led->pwm_step       = 0U;
    led->pattern_tick   = HAL_GetTick();
    led->blink_phase_on = true;
    led->is_on          = false;

    rgb_led_gpio_clk_enable(led->red_port);
    rgb_led_gpio_clk_enable(led->green_port);
    rgb_led_gpio_clk_enable(led->blue_port);

    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;

    if (led->tim != NULL) {
        /* Hardware PWM output (zero CPU flicker under RTOS) */
        gpio.Mode      = GPIO_MODE_AF_PP;
        gpio.Alternate = (cfg->tim_af != 0U) ? cfg->tim_af : GPIO_AF2_TIM4;

        gpio.Pin = led->red_pin;
        HAL_GPIO_Init(led->red_port, &gpio);

        gpio.Pin = led->green_pin;
        HAL_GPIO_Init(led->green_port, &gpio);

        gpio.Pin = led->blue_pin;
        HAL_GPIO_Init(led->blue_port, &gpio);

        rgb_led_tim_clk_enable(led->tim);

        /* Configure timer base at 1 MHz tick, ARR = 255 -> ~3.9 kHz PWM */
        uint32 tim_clk = rgb_led_tim_clk_hz(led->tim);
        uint32 psc = (tim_clk / RGB_LED_HW_PWM_FREQ_HZ);
        if (psc > 0U) { psc -= 1U; }

        led->tim->CR1 &= ~TIM_CR1_CEN;
        led->tim->PSC  = (uint16)psc;
        led->tim->ARR  = RGB_LED_HW_PWM_ARR;

        rgb_led_hw_pwm_cfg_ch(led->tim, led->red_ch);
        rgb_led_hw_pwm_cfg_ch(led->tim, led->green_ch);
        rgb_led_hw_pwm_cfg_ch(led->tim, led->blue_ch);

#if defined(TIM1)
        if (led->tim == TIM1) {
            led->tim->BDTR |= TIM_BDTR_MOE;
        }
#endif
        led->tim->CR1 |= TIM_CR1_ARPE;
        led->tim->EGR |= TIM_EGR_UG;
        led->tim->CR1 |= TIM_CR1_CEN;
    } else {
        /* Fallback GPIO Push-Pull */
        gpio.Mode = GPIO_MODE_OUTPUT_PP;

        gpio.Pin = led->red_pin;
        HAL_GPIO_Init(led->red_port, &gpio);

        gpio.Pin = led->green_pin;
        HAL_GPIO_Init(led->green_port, &gpio);

        gpio.Pin = led->blue_pin;
        HAL_GPIO_Init(led->blue_port, &gpio);
    }

    (void)rgb_led_off(led);

    return E_OK;
}

Std_ReturnType rgb_led_set_color(rgb_led_t *led, rgb_color_t color)
{
    return rgb_led_set_pattern(led, color, RGB_PATTERN_SOLID);
}

Std_ReturnType rgb_led_set_pattern(rgb_led_t *led, rgb_color_t color, rgb_pattern_t pattern)
{
    if ((NULL == led) || ((uint8)color >= PALETTE_SIZE)) {
        return E_NOT_OK;
    }

    led->current_color  = color;
    led->pattern        = pattern;
    led->target_val     = m_color_palette[(uint8)color];
    led->is_on          = (color != RGB_COLOR_OFF);
    led->pattern_tick   = HAL_GetTick();
    led->blink_phase_on = led->is_on;

    rgb_led_update_active_val(led);
    rgb_led_apply_output(led, led->blink_phase_on);

    return E_OK;
}

Std_ReturnType rgb_led_set_rgb(rgb_led_t *led, uint8 r, uint8 g, uint8 b)
{
    if (NULL == led) {
        return E_NOT_OK;
    }

    led->current_color  = RGB_COLOR_CUSTOM;
    led->pattern        = RGB_PATTERN_SOLID;
    led->target_val     = (rgb_color_val_t){ r, g, b };
    led->is_on          = ((r > 0U) || (g > 0U) || (b > 0U));
    led->blink_phase_on = led->is_on;

    rgb_led_update_active_val(led);
    rgb_led_apply_output(led, led->blink_phase_on);

    return E_OK;
}

Std_ReturnType rgb_led_set_brightness(rgb_led_t *led, uint8 brightness_pct)
{
    if (NULL == led) {
        return E_NOT_OK;
    }

    if (brightness_pct > 100U) {
        brightness_pct = 100U;
    }

    led->brightness = brightness_pct;
    rgb_led_update_active_val(led);
    rgb_led_apply_output(led, led->is_on && led->blink_phase_on);

    return E_OK;
}

Std_ReturnType rgb_led_off(rgb_led_t *led)
{
    if (NULL == led) {
        return E_NOT_OK;
    }

    led->current_color  = RGB_COLOR_OFF;
    led->pattern        = RGB_PATTERN_SOLID;
    led->target_val     = (rgb_color_val_t){ 0U, 0U, 0U };
    led->active_val     = (rgb_color_val_t){ 0U, 0U, 0U };
    led->is_on          = false;
    led->blink_phase_on = false;

    rgb_led_apply_output(led, false);

    return E_OK;
}

Std_ReturnType rgb_led_toggle(rgb_led_t *led)
{
    if (NULL == led) {
        return E_NOT_OK;
    }

    if (led->is_on) {
        return rgb_led_off(led);
    }
    return rgb_led_set_color(led, RGB_COLOR_WHITE);
}

rgb_color_t rgb_led_get_color(const rgb_led_t *led)
{
    if (NULL == led) {
        return RGB_COLOR_OFF;
    }
    return led->current_color;
}

rgb_pattern_t rgb_led_get_pattern(const rgb_led_t *led)
{
    if (NULL == led) {
        return RGB_PATTERN_SOLID;
    }
    return led->pattern;
}

Std_ReturnType rgb_led_get_rgb(const rgb_led_t *led, rgb_color_val_t *out)
{
    if ((NULL == led) || (NULL == out)) {
        return E_NOT_OK;
    }
    *out = led->target_val;
    return E_OK;
}

void rgb_led_task(rgb_led_t *led)
{
    if ((NULL == led) || !led->is_on) {
        return;
    }

    /* Update blink phase state machine */
    if (led->pattern != RGB_PATTERN_SOLID) {
        uint32 now     = HAL_GetTick();
        uint32 elapsed = now - led->pattern_tick;
        bool   want_on = true;

        switch (led->pattern) {
            case RGB_PATTERN_BLINK_SLOW:
                want_on = ((elapsed % 1000UL) < 500UL);
                break;

            case RGB_PATTERN_BLINK_NORMAL:
                want_on = ((elapsed % 600UL) < 300UL);
                break;

            case RGB_PATTERN_BLINK_FAST:
                want_on = ((elapsed % 260UL) < 130UL);
                break;

            case RGB_PATTERN_BLINK_DOUBLE: {
                uint32 phase = elapsed % 1000UL;
                want_on = ((phase < 120UL) || ((phase >= 240UL) && (phase < 360UL)));
                break;
            }

            default:
                want_on = true;
                break;
        }

        if (want_on != led->blink_phase_on) {
            led->blink_phase_on = want_on;
            rgb_led_apply_output(led, want_on);
        }
    }

    /* Software PWM fallback ONLY when no hardware timer is assigned */
    if ((led->tim == NULL) && led->blink_phase_on) {
        uint8 r_steps = (uint8)(((uint16)led->active_val.r * (uint16)RGB_LED_PWM_STEPS) >> 8U);
        uint8 g_steps = (uint8)(((uint16)led->active_val.g * (uint16)RGB_LED_PWM_STEPS) >> 8U);
        uint8 b_steps = (uint8)(((uint16)led->active_val.b * (uint16)RGB_LED_PWM_STEPS) >> 8U);

        if (((r_steps == 0U) || (r_steps >= (RGB_LED_PWM_STEPS - 1U))) &&
            ((g_steps == 0U) || (g_steps >= (RGB_LED_PWM_STEPS - 1U))) &&
            ((b_steps == 0U) || (b_steps >= (RGB_LED_PWM_STEPS - 1U)))) {
            return;
        }

        led->pwm_step = (uint8)((led->pwm_step + 1U) % RGB_LED_PWM_STEPS);

        rgb_led_write_channel(led->red_port,   led->red_pin,   led->type, (led->pwm_step < r_steps));
        rgb_led_write_channel(led->green_port, led->green_pin, led->type, (led->pwm_step < g_steps));
        rgb_led_write_channel(led->blue_port,  led->blue_pin,  led->type, (led->pwm_step < b_steps));
    }
}

/************** Section 6 : Helper Functions Definitions **************/

static GPIO_TypeDef *rgb_led_port_of(uint8 pin_id)
{
    switch (pin_id >> 4U) {
        case RGB_LED_PORT_A: return GPIOA;
        case RGB_LED_PORT_B: return GPIOB;
        case RGB_LED_PORT_C: return GPIOC;
        case RGB_LED_PORT_D: return GPIOD;
        case RGB_LED_PORT_E: return GPIOE;
        case RGB_LED_PORT_H: return GPIOH;
        default:             return NULL;
    }
}

static void rgb_led_gpio_clk_enable(const GPIO_TypeDef *port)
{
    if      (port == GPIOA) { __HAL_RCC_GPIOA_CLK_ENABLE(); }
    else if (port == GPIOB) { __HAL_RCC_GPIOB_CLK_ENABLE(); }
    else if (port == GPIOC) { __HAL_RCC_GPIOC_CLK_ENABLE(); }
#if defined(GPIOD)
    else if (port == GPIOD) { __HAL_RCC_GPIOD_CLK_ENABLE(); }
#endif
#if defined(GPIOE)
    else if (port == GPIOE) { __HAL_RCC_GPIOE_CLK_ENABLE(); }
#endif
#if defined(GPIOH)
    else if (port == GPIOH) { __HAL_RCC_GPIOH_CLK_ENABLE(); }
#endif
}

static void rgb_led_tim_clk_enable(const TIM_TypeDef *tim)
{
    if (tim == NULL) { return; }
#if defined(TIM1)
    if (tim == TIM1) { __HAL_RCC_TIM1_CLK_ENABLE(); return; }
#endif
#if defined(TIM2)
    if (tim == TIM2) { __HAL_RCC_TIM2_CLK_ENABLE(); return; }
#endif
#if defined(TIM3)
    if (tim == TIM3) { __HAL_RCC_TIM3_CLK_ENABLE(); return; }
#endif
#if defined(TIM4)
    if (tim == TIM4) { __HAL_RCC_TIM4_CLK_ENABLE(); return; }
#endif
#if defined(TIM5)
    if (tim == TIM5) { __HAL_RCC_TIM5_CLK_ENABLE(); return; }
#endif
}

static uint32 rgb_led_tim_clk_hz(const TIM_TypeDef *tim)
{
#if defined(TIM1)
    if (tim == TIM1) {
        uint32 ppre2 = (RCC->CFGR & RCC_CFGR_PPRE2) >> RCC_CFGR_PPRE2_Pos;
        uint32 pclk2 = HAL_RCC_GetPCLK2Freq();
        return (ppre2 >= 4U) ? (pclk2 * 2UL) : pclk2;
    }
#endif
    (void)tim;
    uint32 ppre1 = (RCC->CFGR & RCC_CFGR_PPRE1) >> RCC_CFGR_PPRE1_Pos;
    uint32 pclk1 = HAL_RCC_GetPCLK1Freq();
    return (ppre1 >= 4U) ? (pclk1 * 2UL) : pclk1;
}

static void rgb_led_hw_pwm_cfg_ch(TIM_TypeDef *tim, uint8 ch)
{
    if ((tim == NULL) || (ch < 1U) || (ch > 4U)) { return; }

    switch (ch) {
        case 1U:
            tim->CCMR1 = (tim->CCMR1 & ~0x00FFUL) | (6U << 4U) | TIM_CCMR1_OC1PE;
            tim->CCER  = (tim->CCER & ~TIM_CCER_CC1P) | TIM_CCER_CC1E;
            break;
        case 2U:
            tim->CCMR1 = (tim->CCMR1 & ~0xFF00UL) | (6U << 12U) | TIM_CCMR1_OC2PE;
            tim->CCER  = (tim->CCER & ~TIM_CCER_CC2P) | TIM_CCER_CC2E;
            break;
        case 3U:
            tim->CCMR2 = (tim->CCMR2 & ~0x00FFUL) | (6U << 4U) | TIM_CCMR2_OC3PE;
            tim->CCER  = (tim->CCER & ~TIM_CCER_CC3P) | TIM_CCER_CC3E;
            break;
        case 4U:
            tim->CCMR2 = (tim->CCMR2 & ~0xFF00UL) | (6U << 12U) | TIM_CCMR2_OC4PE;
            tim->CCER  = (tim->CCER & ~TIM_CCER_CC4P) | TIM_CCER_CC4E;
            break;
        default:
            break;
    }
}

static void rgb_led_hw_pwm_set_ch(TIM_TypeDef *tim, uint8 ch, rgb_led_type_t type, uint8 val)
{
    if ((tim == NULL) || (ch < 1U) || (ch > 4U)) { return; }

    uint8 effective = (type == RGB_LED_COMMON_ANODE) ? (uint8)(255U - val) : val;
    /* ARR = 255: CCR=0 -> strictly 0% high; CCR=256 (> ARR) -> strictly 100% high */
    uint32 ccr = (effective >= 255U) ? 256UL : (uint32)effective;

    switch (ch) {
        case 1U: tim->CCR1 = ccr; break;
        case 2U: tim->CCR2 = ccr; break;
        case 3U: tim->CCR3 = ccr; break;
        case 4U: tim->CCR4 = ccr; break;
        default: break;
    }
}

static void rgb_led_update_active_val(rgb_led_t *led)
{
    if (!led->is_on) {
        led->active_val = (rgb_color_val_t){ 0U, 0U, 0U };
        return;
    }

    led->active_val.r = (uint8)(((uint16)led->target_val.r * (uint16)led->brightness) / 100U);
    led->active_val.g = (uint8)(((uint16)led->target_val.g * (uint16)led->brightness) / 100U);
    led->active_val.b = (uint8)(((uint16)led->target_val.b * (uint16)led->brightness) / 100U);
}

static void rgb_led_write_channel(GPIO_TypeDef *port, uint16 pin, rgb_led_type_t type, bool state)
{
    bool pin_high = (type == RGB_LED_COMMON_ANODE) ? !state : state;

    if (pin_high) {
        port->BSRR = (uint32)pin;
    } else {
        port->BSRR = ((uint32)pin) << 16U;
    }
}

static void rgb_led_apply_output(rgb_led_t *led, bool output_on)
{
    uint8 r = output_on ? led->active_val.r : 0U;
    uint8 g = output_on ? led->active_val.g : 0U;
    uint8 b = output_on ? led->active_val.b : 0U;

    if (led->tim != NULL) {
        rgb_led_hw_pwm_set_ch(led->tim, led->red_ch,   led->type, r);
        rgb_led_hw_pwm_set_ch(led->tim, led->green_ch, led->type, g);
        rgb_led_hw_pwm_set_ch(led->tim, led->blue_ch,  led->type, b);
    } else {
        rgb_led_write_channel(led->red_port,   led->red_pin,   led->type, (r > 127U));
        rgb_led_write_channel(led->green_port, led->green_pin, led->type, (g > 127U));
        rgb_led_write_channel(led->blue_port,  led->blue_pin,  led->type, (b > 127U));
    }
}
