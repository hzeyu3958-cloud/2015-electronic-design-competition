#ifndef __BSP_SYSTEM_H
#define __BSP_SYSTEM_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "main.h"
#include "gpio.h"
#include "i2c.h"
#include "tim.h"
#include "usart.h"

/*
 * Fixed pins for this project:
 * PB6  -> I2C1_SCL
 * PB7  -> I2C1_SDA
 * PA9  -> USART1_TX
 * PA10 -> USART1_RX
 * PC13 -> On-board LED
 * PA0  -> TIM2_CH1
 * PA1  -> TIM2_CH2
 */

#define BSP_LED_GPIO_Port         GPIOC
#define BSP_LED_Pin               GPIO_PIN_13
#define BSP_LED_ON_LEVEL          GPIO_PIN_RESET
#define BSP_LED_OFF_LEVEL         GPIO_PIN_SET

#define BSP_KEY_GPIO_Port         GPIOB
#define BSP_KEY_Pin               GPIO_PIN_12
#define BSP_KEY_ACTIVE_LEVEL      GPIO_PIN_RESET
#define BSP_KEY_IDLE_LEVEL        GPIO_PIN_SET
#define BSP_KEY_DEBOUNCE_MS       30U

/*
 * Current assembly status:
 * - MCU, OLED and the PA0 single-wire measurement front-end are populated.
 * - Connect the conditioned signal to PA0 and show it directly on OLED.
 */
#define BSP_HW_HAS_OLED               1U
#define BSP_HW_HAS_KEY                1U
#define BSP_HW_HAS_MEASURE_FRONTEND   1U
#define BSP_OLED_PAGE_INTERVAL_MS     2500UL
/* OLED repaint cadence only; it is not the measurement refresh period. */
#define BSP_OLED_REFRESH_MS            50UL

#define BSP_UART_BAUDRATE         115200U
#define BSP_UART_TIMEOUT_MS       100U

#define BSP_OLED_I2C_ADDR         (0x3CU << 1)
#define BSP_OLED_WIDTH            128U
#define BSP_OLED_PAGES            8U
#define BSP_OLED_COLUMN_OFFSET    0U

#define BSP_TIM2_INPUT_CLK_HZ     72000000UL
/*
 * TIM2 is only 16-bit on STM32F103. Keep the counter slow enough that one
 * wrap is longer than a typical OLED/I2C service slice, then extend the DMA
 * capture stream in software.
 */
#define BSP_TIM2_COUNTER_CLK_HZ   1000000UL
#define BSP_TIM2_COUNTER_MAX_TICKS 65536UL
#if ((BSP_TIM2_INPUT_CLK_HZ % BSP_TIM2_COUNTER_CLK_HZ) != 0UL)
#error "BSP_TIM2_COUNTER_CLK_HZ must divide BSP_TIM2_INPUT_CLK_HZ exactly."
#endif
#define BSP_TIM2_IC_FILTER        0U
#define BSP_ADC_DMA_BUFFER_LENGTH 2048U
#define BSP_ADC_DMA_BLOCK_SAMPLES (BSP_ADC_DMA_BUFFER_LENGTH / 2U)
#define BSP_ADC_DC_FILTER_SHIFT   7U
#define BSP_ADC_ENV_FILTER_SHIFT  6U
#define BSP_ADC_MIN_AMPLITUDE_COUNTS 8U
#define BSP_ADC_MIN_HYST_COUNTS   4U

#define BSP_CAPTURE_FILTER_DEPTH   8U
#define BSP_CAPTURE_VALID_MIN_SAMPLES 2U
#define BSP_CAPTURE_RESET_PERCENT 35U
#define BSP_CAPTURE_OLED_DELTA_NS 250UL
#define BSP_CAPTURE_TIMEOUT_MIN_MS 100UL
#define BSP_CAPTURE_TIMEOUT_MAX_MS 10000UL
#define BSP_CAPTURE_TIMEOUT_PERIODS 4UL
typedef struct
{
    uint32_t freq_hz;
    /* Raw measurement ticks at BSP_TIM2_COUNTER_CLK_HZ. */
    uint32_t period_ticks;
    uint32_t high_ticks;
    uint16_t duty_x10;
    uint8_t  freq_valid;
    uint8_t  duty_valid;
} BSP_FreqData_t;

#ifdef __cplusplus
}
#endif

#endif
