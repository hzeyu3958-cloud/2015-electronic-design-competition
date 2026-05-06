#ifndef __FUN_H
#define __FUN_H

#ifdef __cplusplus
extern "C" {
#endif

#include "bsp_system.h"

void FUN_MinimalSystemInit(void);
void FUN_MinimalSystemLoop(void);

void FUN_LED_On(void);
void FUN_LED_Off(void);
void FUN_LED_Toggle(void);

void FUN_UART_Printf(const char *fmt, ...);

void FUN_OLED_Init(void);
void FUN_OLED_Clear(void);
void FUN_OLED_ShowChar(uint8_t x, uint8_t page, char ch);
void FUN_OLED_ShowString(uint8_t x, uint8_t page, const char *str);
void FUN_OLED_ShowNum(uint8_t x, uint8_t page, uint32_t num, uint8_t len);

void FUN_TIM2_CaptureStart(void);
void FUN_DMA1_Channel5_IRQHandler(void);
void FUN_DMA1_Channel7_IRQHandler(void);

BSP_FreqData_t FUN_TIM2_GetFreqData(void);

#ifdef __cplusplus
}
#endif

#endif
