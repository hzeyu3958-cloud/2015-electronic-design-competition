#include "fun.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define BSP_TIM2_DMA_DEPTH 1024U
#define BSP_TIM2_DMA_MASK  (BSP_TIM2_DMA_DEPTH - 1U)

typedef struct
{
    volatile uint32_t last_rise_capture;
    volatile uint32_t last_rise_tick_ms;
    volatile uint32_t last_fall_tick_ms;
    volatile uint32_t pending_high_ticks;
    volatile uint8_t  rise_ready;
    volatile uint8_t  pending_high_valid;
    volatile uint32_t overflow_count;
    uint32_t period_window[BSP_CAPTURE_FILTER_DEPTH];
    uint32_t high_window[BSP_CAPTURE_FILTER_DEPTH];
    uint32_t period_sum;
    uint32_t high_sum;
    uint8_t  period_index;
    uint8_t  high_index;
    uint8_t  period_count;
    uint8_t  high_count;
    volatile BSP_FreqData_t data;
} CaptureContext_t;

typedef struct
{
    uint32_t last_tick;
    uint16_t last_raw;
    uint8_t  valid;
} CaptureExtendState_t;

typedef enum
{
    OLED_PAGE_FREQ = 0,
    OLED_PAGE_PERIOD,
    OLED_PAGE_DUTY,
    OLED_PAGE_STATUS,
    OLED_PAGE_MAX
} OledPage_t;

typedef enum
{
    OLED_FIELD_FREQ_PAGE_FREQ = 0,
    OLED_FIELD_FREQ_PAGE_TIME,
    OLED_FIELD_FREQ_PAGE_DUTY,
    OLED_FIELD_PERIOD_PAGE_FREQ,
    OLED_FIELD_PERIOD_PAGE_TIME,
    OLED_FIELD_DUTY_PAGE_DUTY,
    OLED_FIELD_DUTY_PAGE_HIGH,
    OLED_FIELD_STATUS_PAGE_FREQ,
    OLED_FIELD_STATUS_PAGE_TIME,
    OLED_FIELD_STATUS_PAGE_DUTY,
    OLED_FIELD_MAX
} OledFieldId_t;

typedef enum
{
    OLED_CN_SHU = 0,
    OLED_CN_ZI,
    OLED_CN_PIN,
    OLED_CN_LV,
    OLED_CN_JI,
    OLED_CN_JIN,
    OLED_CN_ZHUANG,
    OLED_CN_ZHU,
    OLED_CN_KONG_CTRL,
    OLED_CN_PING,
    OLED_CN_CE,
    OLED_CN_LIANG,
    OLED_CN_JIE,
    OLED_CN_KOU,
    OLED_CN_YU,
    OLED_CN_LIU,
    OLED_CN_DENG,
    OLED_CN_DAI,
    OLED_CN_BU,
    OLED_CN_QI,
    OLED_CN_JIAN_PART,
    OLED_CN_SHI,
    OLED_CN_JIAN_TIME,
    OLED_CN_GE,
    OLED_CN_ZHAN,
    OLED_CN_KONG_EMPTY,
    OLED_CN_BI,
    OLED_CN_DANG,
    OLED_CN_QIAN,
    OLED_CN_ZHUANG_STATE,
    OLED_CN_TAI
} OledCnGlyph_t;

#if (BSP_HW_HAS_KEY != 0U)
typedef enum
{
    KEY_STATE_IDLE = 0,
    KEY_STATE_PRESS,
    KEY_STATE_HOLD,
    KEY_STATE_RELEASE
} KeyState_t;
#endif

static CaptureContext_t s_capture_ctx = {0};
static volatile uint32_t s_rise_dma[BSP_TIM2_DMA_DEPTH] = {0};
static volatile uint32_t s_fall_dma[BSP_TIM2_DMA_DEPTH] = {0};
static uint32_t s_rise_rd = 0U;
static uint32_t s_fall_rd = 0U;
static CaptureExtendState_t s_rise_extend = {0};
static CaptureExtendState_t s_fall_extend = {0};
static uint8_t s_oled_ready = 0U;
static OledPage_t s_oled_page = OLED_PAGE_FREQ;
static OledPage_t s_last_oled_page = OLED_PAGE_MAX;
static BSP_FreqData_t s_last_oled_data = {0};
static uint8_t s_oled_force_refresh = 1U;
static volatile uint8_t s_page_change_pending = 0U;
static char s_oled_field_cache[OLED_FIELD_MAX][22] = {0};
#if (BSP_HW_HAS_KEY != 0U)
static volatile uint8_t s_key_event_pending = 0U;
static volatile KeyState_t s_key_state = KEY_STATE_IDLE;
static volatile uint32_t s_key_state_enter_ms = 0UL;
#endif

static const uint8_t kFontDigits[10][6] =
{
    {0x3E, 0x51, 0x49, 0x45, 0x3E, 0x00},
    {0x00, 0x42, 0x7F, 0x40, 0x00, 0x00},
    {0x42, 0x61, 0x51, 0x49, 0x46, 0x00},
    {0x21, 0x41, 0x45, 0x4B, 0x31, 0x00},
    {0x18, 0x14, 0x12, 0x7F, 0x10, 0x00},
    {0x27, 0x45, 0x45, 0x45, 0x39, 0x00},
    {0x3C, 0x4A, 0x49, 0x49, 0x30, 0x00},
    {0x01, 0x71, 0x09, 0x05, 0x03, 0x00},
    {0x36, 0x49, 0x49, 0x49, 0x36, 0x00},
    {0x06, 0x49, 0x49, 0x29, 0x1E, 0x00}
};

static const uint8_t kFontUpper[26][6] =
{
    {0x7E, 0x11, 0x11, 0x11, 0x7E, 0x00},
    {0x7F, 0x49, 0x49, 0x49, 0x36, 0x00},
    {0x3E, 0x41, 0x41, 0x41, 0x22, 0x00},
    {0x7F, 0x41, 0x41, 0x22, 0x1C, 0x00},
    {0x7F, 0x49, 0x49, 0x49, 0x41, 0x00},
    {0x7F, 0x09, 0x09, 0x09, 0x01, 0x00},
    {0x3E, 0x41, 0x49, 0x49, 0x7A, 0x00},
    {0x7F, 0x08, 0x08, 0x08, 0x7F, 0x00},
    {0x00, 0x41, 0x7F, 0x41, 0x00, 0x00},
    {0x20, 0x40, 0x41, 0x3F, 0x01, 0x00},
    {0x7F, 0x08, 0x14, 0x22, 0x41, 0x00},
    {0x7F, 0x40, 0x40, 0x40, 0x40, 0x00},
    {0x7F, 0x02, 0x0C, 0x02, 0x7F, 0x00},
    {0x7F, 0x04, 0x08, 0x10, 0x7F, 0x00},
    {0x3E, 0x41, 0x41, 0x41, 0x3E, 0x00},
    {0x7F, 0x09, 0x09, 0x09, 0x06, 0x00},
    {0x3E, 0x41, 0x51, 0x21, 0x5E, 0x00},
    {0x7F, 0x09, 0x19, 0x29, 0x46, 0x00},
    {0x46, 0x49, 0x49, 0x49, 0x31, 0x00},
    {0x01, 0x01, 0x7F, 0x01, 0x01, 0x00},
    {0x3F, 0x40, 0x40, 0x40, 0x3F, 0x00},
    {0x1F, 0x20, 0x40, 0x20, 0x1F, 0x00},
    {0x3F, 0x40, 0x38, 0x40, 0x3F, 0x00},
    {0x63, 0x14, 0x08, 0x14, 0x63, 0x00},
    {0x07, 0x08, 0x70, 0x08, 0x07, 0x00},
    {0x61, 0x51, 0x49, 0x45, 0x43, 0x00}
};

static const uint8_t kFontSpace[6]   = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
static const uint8_t kFontColon[6]   = {0x00, 0x36, 0x36, 0x00, 0x00, 0x00};
static const uint8_t kFontDot[6]     = {0x00, 0x60, 0x60, 0x00, 0x00, 0x00};
static const uint8_t kFontPercent[6] = {0x63, 0x13, 0x08, 0x64, 0x63, 0x00};
static const uint8_t kFontMinus[6]   = {0x08, 0x08, 0x08, 0x08, 0x08, 0x00};
static const uint8_t kFontSlash[6]   = {0x20, 0x10, 0x08, 0x04, 0x02, 0x00};
static const uint8_t kFontQuestion[6]= {0x02, 0x01, 0x51, 0x09, 0x06, 0x00};

static const uint8_t kFontChinese16[][32] =
{
    {0x00, 0x48, 0x6A, 0x38, 0xFF, 0x7F, 0x2C, 0x4E, 0xC8, 0xFC, 0x0F, 0x08, 0xC8, 0x78, 0x08, 0x00,
     0x00, 0x41, 0x25, 0x27, 0x19, 0x19, 0x0D, 0x13, 0x20, 0x30, 0x17, 0x0C, 0x17, 0x20, 0x20, 0x00},
    {0x00, 0x00, 0x1C, 0x04, 0x24, 0x24, 0x24, 0x27, 0xA6, 0xE4, 0x64, 0x24, 0x04, 0x1C, 0x1C, 0x00,
     0x00, 0x02, 0x02, 0x02, 0x02, 0x02, 0x62, 0x22, 0x3F, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x00},
    {0x00, 0x20, 0xBE, 0x20, 0xFF, 0x24, 0x24, 0x24, 0x02, 0xF2, 0x1A, 0xD6, 0x12, 0xF2, 0xF2, 0x00,
     0x00, 0x22, 0x23, 0x10, 0x1F, 0x0C, 0x07, 0x21, 0x20, 0x37, 0x18, 0x07, 0x10, 0x37, 0x27, 0x00},
    {0x00, 0x00, 0x1C, 0xB4, 0x84, 0x24, 0xBC, 0x6F, 0x26, 0x94, 0x94, 0x04, 0x94, 0x9C, 0x04, 0x00,
     0x00, 0x05, 0x05, 0x04, 0x04, 0x05, 0x05, 0x7F, 0x7F, 0x05, 0x05, 0x05, 0x04, 0x05, 0x04, 0x00},
    {0x00, 0x20, 0x22, 0xE6, 0x0C, 0x20, 0x20, 0x20, 0x20, 0x20, 0xFF, 0x20, 0x20, 0x20, 0x20, 0x00,
     0x00, 0x00, 0x00, 0x3F, 0x18, 0x0C, 0x04, 0x00, 0x00, 0x00, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00},
    {0x00, 0x40, 0x30, 0xFC, 0x07, 0x01, 0x06, 0x7E, 0xC6, 0x06, 0x06, 0xC6, 0x7E, 0x06, 0x00, 0x00,
     0x00, 0x00, 0x00, 0x7F, 0x00, 0x20, 0x30, 0x18, 0x09, 0x07, 0x07, 0x09, 0x18, 0x30, 0x20, 0x00},
    {0x00, 0x00, 0x26, 0x24, 0x10, 0x7F, 0x7F, 0x44, 0xA4, 0x24, 0x3F, 0x24, 0x24, 0x24, 0x00, 0x00,
     0x00, 0x00, 0x11, 0x09, 0x09, 0x3D, 0x27, 0x13, 0x07, 0x0D, 0x19, 0x19, 0x25, 0x25, 0x21, 0x00},
    {0x00, 0x00, 0x10, 0x10, 0x10, 0x10, 0x12, 0xFC, 0xF8, 0x10, 0x10, 0x10, 0x10, 0x10, 0x00, 0x00,
     0x00, 0x40, 0x42, 0x42, 0x42, 0x42, 0x42, 0x7F, 0x7F, 0x42, 0x42, 0x42, 0x42, 0x40, 0x40, 0x00},
    {0x00, 0x10, 0x10, 0xFF, 0x90, 0x00, 0x5C, 0x64, 0x34, 0x15, 0x07, 0x14, 0x34, 0x64, 0x5C, 0x00,
     0x00, 0x21, 0x21, 0x3F, 0x00, 0x00, 0x21, 0x21, 0x21, 0x21, 0x3F, 0x21, 0x21, 0x21, 0x20, 0x00},
    {0x00, 0x00, 0xFF, 0xFF, 0xC9, 0xC9, 0xE9, 0xE9, 0xC9, 0xC9, 0xC9, 0xF9, 0xC9, 0xCF, 0x00, 0x00,
     0x00, 0x18, 0x1F, 0x00, 0x02, 0x62, 0x32, 0x0F, 0x02, 0x02, 0x02, 0x3F, 0x02, 0x02, 0x02, 0x00},
    {0x00, 0x32, 0x62, 0x06, 0x00, 0xFE, 0x02, 0xF2, 0x02, 0xFE, 0x00, 0xFC, 0x00, 0xFF, 0xFF, 0x00,
     0x00, 0x30, 0x0C, 0x03, 0x20, 0x33, 0x1C, 0x07, 0x0C, 0x33, 0x00, 0x07, 0x20, 0x3F, 0x3F, 0x00},
    {0x00, 0x10, 0x10, 0xDF, 0xDB, 0xDB, 0xDB, 0xDB, 0xDB, 0xDB, 0xDB, 0xDB, 0xDF, 0x10, 0x10, 0x00,
     0x00, 0x10, 0x14, 0x17, 0x16, 0x16, 0x16, 0x1F, 0x1F, 0x16, 0x16, 0x16, 0x17, 0x10, 0x10, 0x00},
    {0x00, 0x08, 0x08, 0xFF, 0x88, 0xC8, 0x44, 0x44, 0x5C, 0xC4, 0x47, 0x64, 0x5C, 0x44, 0x44, 0x00,
     0x00, 0x21, 0x21, 0x3F, 0x00, 0x00, 0x61, 0x25, 0x2F, 0x39, 0x19, 0x1D, 0x17, 0x21, 0x21, 0x00},
    {0x00, 0x00, 0x00, 0xFE, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0xFE, 0xFE, 0x00, 0x00,
     0x00, 0x00, 0x00, 0x1F, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x08, 0x1F, 0x1F, 0x00, 0x00},
    {0x00, 0x21, 0x25, 0xE9, 0x25, 0x23, 0xE0, 0x01, 0xF9, 0x09, 0xEF, 0x69, 0x09, 0xF9, 0x01, 0x00,
     0x00, 0x00, 0x10, 0x1F, 0x00, 0x00, 0x00, 0x30, 0x13, 0x0C, 0x07, 0x00, 0x08, 0x1B, 0x10, 0x00},
    {0x00, 0x00, 0xFE, 0xA2, 0xA2, 0x9B, 0xB9, 0x80, 0xE2, 0xB2, 0x9E, 0x82, 0xA2, 0xBE, 0x0E, 0x00,
     0x00, 0x00, 0x7F, 0x7F, 0x14, 0x14, 0x14, 0x14, 0x1F, 0x14, 0x14, 0x14, 0x14, 0x7F, 0x00, 0x00},
    {0x80, 0x8C, 0x86, 0x93, 0x92, 0x9E, 0x92, 0xFA, 0xFC, 0x96, 0x93, 0x92, 0x9E, 0x8A, 0x82, 0x00,
     0x00, 0x00, 0x04, 0x04, 0x0C, 0x14, 0x04, 0x04, 0x04, 0x24, 0x3F, 0x3F, 0x04, 0x04, 0x00, 0x00},
    {0x00, 0x10, 0x88, 0xC6, 0x33, 0x10, 0x24, 0x24, 0x24, 0x3F, 0x3F, 0x24, 0xE4, 0x24, 0x20, 0x00,
     0x00, 0x03, 0x01, 0x7F, 0x00, 0x01, 0x01, 0x05, 0x0D, 0x01, 0x21, 0x31, 0x3F, 0x01, 0x01, 0x00},
    {0x00, 0x10, 0x10, 0x90, 0xF7, 0x30, 0x80, 0x40, 0x00, 0xFF, 0xFF, 0x00, 0x70, 0xC0, 0x80, 0x00,
     0x00, 0x02, 0x01, 0x00, 0x7F, 0x01, 0x03, 0x02, 0x00, 0x7F, 0x7F, 0x00, 0x00, 0x00, 0x01, 0x00},
    {0x00, 0x20, 0x2F, 0x29, 0x29, 0xA9, 0xEF, 0x70, 0x7F, 0xAF, 0xA9, 0x39, 0x29, 0x2F, 0x20, 0x00,
     0x00, 0x01, 0x3F, 0x13, 0x13, 0x12, 0x3E, 0x00, 0x00, 0x3E, 0x12, 0x13, 0x13, 0x3F, 0x01, 0x00},
    {0x00, 0x60, 0x38, 0xFC, 0x03, 0x60, 0x3C, 0x14, 0x10, 0x10, 0xFF, 0x10, 0x10, 0x10, 0x00, 0x00,
     0x00, 0x00, 0x00, 0x3F, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x3F, 0x01, 0x01, 0x01, 0x01, 0x00},
    {0x00, 0xFC, 0xFC, 0x44, 0x44, 0xFC, 0x00, 0x18, 0xD8, 0x98, 0x18, 0x18, 0xFF, 0x18, 0x18, 0x00,
     0x00, 0x1F, 0x1F, 0x04, 0x04, 0x0F, 0x00, 0x00, 0x00, 0x01, 0x20, 0x20, 0x3F, 0x00, 0x00, 0x00},
    {0x00, 0xF8, 0xF8, 0x03, 0x06, 0xF0, 0x90, 0x92, 0x92, 0x92, 0xF2, 0x02, 0x02, 0xFE, 0x00, 0x00,
     0x00, 0x3F, 0x3F, 0x00, 0x00, 0x07, 0x04, 0x04, 0x04, 0x04, 0x07, 0x00, 0x20, 0x3F, 0x00, 0x00},
    {0x00, 0xFF, 0x01, 0x19, 0x7F, 0xC0, 0xC1, 0x5D, 0x55, 0xD5, 0x55, 0xD5, 0xD5, 0x5D, 0xC1, 0x00,
     0x00, 0x1F, 0x00, 0x02, 0x03, 0x01, 0x1F, 0x00, 0x02, 0x03, 0x0E, 0x03, 0x02, 0x10, 0x1F, 0x00},
    {0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0xFF, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x08, 0x00,
     0x00, 0x00, 0x3F, 0x3F, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x3F, 0x3F, 0x00, 0x00},
    {0x00, 0x00, 0xDC, 0x44, 0x24, 0x34, 0x04, 0x07, 0x07, 0x04, 0x34, 0x24, 0x64, 0xDC, 0x5C, 0x00,
     0x00, 0x20, 0x20, 0x21, 0x21, 0x21, 0x21, 0x3F, 0x3F, 0x21, 0x21, 0x21, 0x21, 0x20, 0x20, 0x00},
    {0x00, 0x00, 0xFC, 0x40, 0x40, 0x40, 0x40, 0x00, 0xFE, 0xC0, 0x40, 0x60, 0x20, 0x30, 0x00, 0x00,
     0x00, 0x20, 0x7F, 0x20, 0x30, 0x10, 0x18, 0x00, 0x3F, 0x60, 0x40, 0x40, 0x40, 0x70, 0x30, 0x00},
    {0x00, 0x00, 0x40, 0x46, 0x5C, 0x40, 0x40, 0x7F, 0x7F, 0x40, 0x40, 0x58, 0x4C, 0xC6, 0x00, 0x00,
     0x00, 0x00, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x12, 0x7F, 0x00, 0x00},
    {0x00, 0x04, 0xE4, 0xA4, 0xA5, 0xA7, 0xA6, 0xE4, 0x04, 0xE4, 0xE6, 0x05, 0x04, 0xF4, 0x04, 0x00,
     0x00, 0x00, 0x7F, 0x04, 0x04, 0x24, 0x24, 0x3F, 0x00, 0x0F, 0x0F, 0x60, 0x20, 0x3F, 0x00, 0x00},
    {0x00, 0x0C, 0x18, 0x80, 0xFF, 0xFF, 0x20, 0x20, 0x20, 0xE1, 0xFF, 0x20, 0x26, 0x2C, 0x20, 0x00,
     0x00, 0x06, 0x03, 0x01, 0x7F, 0x7F, 0x20, 0x30, 0x1C, 0x07, 0x01, 0x07, 0x18, 0x30, 0x20, 0x00},
    {0x00, 0x04, 0x84, 0xC4, 0x44, 0x34, 0x5C, 0xC7, 0x04, 0x1C, 0x34, 0x44, 0xC4, 0x84, 0x84, 0x00,
     0x00, 0x31, 0x1D, 0x00, 0x00, 0x3C, 0x20, 0x20, 0x26, 0x20, 0x20, 0x30, 0x04, 0x0C, 0x18, 0x00}
};

static const uint8_t kCnLineCounter[]    = {OLED_CN_SHU, OLED_CN_ZI, OLED_CN_PIN, OLED_CN_LV, OLED_CN_JI};
#if (BSP_HW_HAS_MEASURE_FRONTEND == 0U)
static const uint8_t kCnLineOnlyBoard[]  = {OLED_CN_JIN, OLED_CN_ZHUANG, OLED_CN_ZHU, OLED_CN_KONG_CTRL, OLED_CN_PING};
static const uint8_t kCnLineReserved[]   = {OLED_CN_CE, OLED_CN_LIANG, OLED_CN_JIE, OLED_CN_KOU, OLED_CN_YU, OLED_CN_LIU};
static const uint8_t kCnLineWaitParts[]  = {OLED_CN_DENG, OLED_CN_DAI, OLED_CN_BU, OLED_CN_QI, OLED_CN_JIAN_PART};
#endif
static const uint8_t kCnLineFreq[]       = {OLED_CN_PIN, OLED_CN_LV, OLED_CN_CE, OLED_CN_LIANG};
static const uint8_t kCnLineInterval[]   = {OLED_CN_SHI, OLED_CN_JIAN_TIME, OLED_CN_JIAN_TIME, OLED_CN_GE};
static const uint8_t kCnLineDuty[]       = {OLED_CN_ZHAN, OLED_CN_KONG_EMPTY, OLED_CN_BI, OLED_CN_CE, OLED_CN_LIANG};
static const uint8_t kCnLineStatus[]     = {OLED_CN_DANG, OLED_CN_QIAN, OLED_CN_ZHUANG_STATE, OLED_CN_TAI};
static const uint8_t kCnLineFreqShort[]  = {OLED_CN_PIN, OLED_CN_LV};
static const uint8_t kCnLineTimeShort[]  = {OLED_CN_SHI, OLED_CN_JIAN_TIME};
static const uint8_t kCnLineDutyShort[]  = {OLED_CN_ZHAN, OLED_CN_KONG_EMPTY, OLED_CN_BI};
static const uint8_t kCnLinePortShort[]  = {OLED_CN_JIE, OLED_CN_KOU};
static const uint8_t kCnLineWait[]       = {OLED_CN_DENG, OLED_CN_DAI};

static uint32_t s_last_led_tick_ms = 0UL;
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
static uint32_t s_last_oled_tick_ms = 0UL;
#endif
static uint32_t s_last_uart_tick_ms = 0UL;
#if (BSP_HW_HAS_KEY == 0U)
static uint32_t s_last_page_tick_ms = 0UL;
#endif

static void OLED_WriteCommand(uint8_t cmd);
static void OLED_WriteDataBlock(const uint8_t *data, uint8_t len);
static void OLED_SetPos(uint8_t x, uint8_t page);
static void OLED_ClearArea(uint8_t x, uint8_t page, uint8_t width, uint8_t page_count);
static void OLED_ClearLine16(uint8_t page);
static void OLED_ShowGlyph16(uint8_t x, uint8_t page, const uint8_t *glyph);
static void OLED_ShowCnLine(uint8_t x, uint8_t page, const uint8_t *glyphs, uint8_t len);
static const uint8_t *OLED_GetFont(char ch);
static void OLED_ShowBootScreen(void);
static void OLED_ShowCurrentPage(const BSP_FreqData_t *freq_data);
static uint8_t OLED_IsPageRedrawRequired(void);
static uint32_t ABS_DiffU32(uint32_t left, uint32_t right);
static uint8_t OLED_ShouldRefresh(const BSP_FreqData_t *freq_data);
static void OLED_ShowFreqPage(const BSP_FreqData_t *freq_data);
static void OLED_ShowPeriodPage(const BSP_FreqData_t *freq_data);
static void OLED_ShowDutyPage(const BSP_FreqData_t *freq_data);
static void OLED_ShowStatusPage(const BSP_FreqData_t *freq_data);
static void OLED_FormatFreqValue(uint32_t freq_hz, char *buf, size_t buf_size);
static void OLED_FormatTimeValue(uint32_t time_ticks, char *buf, size_t buf_size);
static void OLED_ResetFieldCache(void);
static void OLED_ShowStringField(uint8_t x, uint8_t page, uint8_t width_chars, const char *str);
static void OLED_ShowStringFieldCached(OledFieldId_t field_id,
                                       uint8_t x,
                                       uint8_t page,
                                       uint8_t width_chars,
                                       const char *str,
                                       uint8_t force_refresh);
#if (BSP_HW_HAS_MEASURE_FRONTEND == 0U)
static void MeasureReservedGPIO_Config(void);
#endif
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
static void TIM2_ResetExtendState(void);
static uint32_t TIM2_DMA_RiseWritePos(void);
static uint32_t TIM2_DMA_FallWritePos(void);
static uint32_t TIM2_ReadExtendedNow(void);
static uint32_t TIM2_CaptureTickFromNow(uint16_t raw_capture);
static uint32_t TIM2_ExtendCapturedTick(CaptureExtendState_t *state, uint32_t raw_capture);
static void TIM2_DMA_Process(void);
static void Capture_ResetPeriodFilter(void);
static void Capture_ResetHighFilter(void);
static uint32_t Capture_TicksToNsRounded(uint32_t ticks);
static uint32_t Capture_TicksToMsCeil(uint32_t ticks);
static uint32_t Capture_NsToTicksCeil(uint32_t time_ns);
static uint8_t Capture_ShouldResetWindow(uint32_t average_ticks, uint32_t sample_ticks);
static void Capture_PushPeriodSample(uint32_t period_ticks);
static void Capture_PushHighSample(uint32_t high_ticks, uint32_t period_ticks);
static uint32_t Capture_GetTimeoutMs(void);
static void TIM2_DataTimeoutCheck(void);
#endif
#if (BSP_HW_HAS_KEY != 0U)
static void KEY_GPIO_Config(void);
static void KEY_StateMachineUpdate(uint32_t now_ms);
static uint8_t KEY_FetchPressedEvent(void);
#endif
static void OLED_RequestNextPage(void);
static void OLED_CommitPageChange(void);

void FUN_LED_On(void)
{
    HAL_GPIO_WritePin(BSP_LED_GPIO_Port, BSP_LED_Pin, BSP_LED_ON_LEVEL);
}

void FUN_LED_Off(void)
{
    HAL_GPIO_WritePin(BSP_LED_GPIO_Port, BSP_LED_Pin, BSP_LED_OFF_LEVEL);
}

void FUN_LED_Toggle(void)
{
    HAL_GPIO_TogglePin(BSP_LED_GPIO_Port, BSP_LED_Pin);
}

void FUN_UART_Printf(const char *fmt, ...)
{
    char tx_buf[128];
    va_list args;
    int len;

    va_start(args, fmt);
    len = vsnprintf(tx_buf, sizeof(tx_buf), fmt, args);
    va_end(args);

    if (len <= 0)
    {
        return;
    }

    if ((uint32_t)len >= sizeof(tx_buf))
    {
        len = (int)(sizeof(tx_buf) - 1U);
    }

    HAL_UART_Transmit(&huart1, (uint8_t *)tx_buf, (uint16_t)len, BSP_UART_TIMEOUT_MS);
}

static void OLED_WriteCommand(uint8_t cmd)
{
    uint8_t tx_buf[2];

    tx_buf[0] = 0x00;
    tx_buf[1] = cmd;
    HAL_I2C_Master_Transmit(&hi2c1, BSP_OLED_I2C_ADDR, tx_buf, 2, HAL_MAX_DELAY);
}

static void OLED_WriteDataBlock(const uint8_t *data, uint8_t len)
{
    uint8_t tx_buf[17];

    if ((data == NULL) || (len == 0U))
    {
        return;
    }

    if (len > 16U)
    {
        len = 16U;
    }

    tx_buf[0] = 0x40;
    memcpy(&tx_buf[1], data, len);
    HAL_I2C_Master_Transmit(&hi2c1, BSP_OLED_I2C_ADDR, tx_buf, (uint16_t)(len + 1U), HAL_MAX_DELAY);
}

static void OLED_SetPos(uint8_t x, uint8_t page)
{
    uint8_t real_x;

    real_x = (uint8_t)(x + BSP_OLED_COLUMN_OFFSET);
    OLED_WriteCommand((uint8_t)(0xB0U + page));
    OLED_WriteCommand((uint8_t)(((real_x & 0xF0U) >> 4) | 0x10U));
    OLED_WriteCommand((uint8_t)(real_x & 0x0FU));
}

static void OLED_ClearArea(uint8_t x, uint8_t page, uint8_t width, uint8_t page_count)
{
    uint8_t blank[16] = {0};
    uint8_t chunk_len;
    uint8_t end_x;
    uint8_t page_offset;

    if (s_oled_ready == 0U)
    {
        return;
    }

    if ((x >= BSP_OLED_WIDTH) || (page >= BSP_OLED_PAGES) || (width == 0U) || (page_count == 0U))
    {
        return;
    }

    end_x = (uint8_t)(x + width);
    if (end_x > BSP_OLED_WIDTH)
    {
        end_x = BSP_OLED_WIDTH;
    }

    while (x < end_x)
    {
        chunk_len = (uint8_t)(end_x - x);
        if (chunk_len > 16U)
        {
            chunk_len = 16U;
        }

        for (page_offset = 0U; page_offset < page_count; page_offset++)
        {
            if ((page + page_offset) >= BSP_OLED_PAGES)
            {
                break;
            }

            OLED_SetPos(x, (uint8_t)(page + page_offset));
            OLED_WriteDataBlock(blank, chunk_len);
        }

        x = (uint8_t)(x + chunk_len);
    }
}

static void OLED_ClearLine16(uint8_t page)
{
    uint8_t x;
    uint8_t blank[16] = {0};

    if (s_oled_ready == 0U)
    {
        return;
    }

    if (page >= (BSP_OLED_PAGES - 1U))
    {
        return;
    }

    for (x = 0U; x < BSP_OLED_WIDTH; x = (uint8_t)(x + 16U))
    {
        OLED_SetPos(x, page);
        OLED_WriteDataBlock(blank, 16U);
        OLED_SetPos(x, (uint8_t)(page + 1U));
        OLED_WriteDataBlock(blank, 16U);
    }
}

static void OLED_ShowGlyph16(uint8_t x, uint8_t page, const uint8_t *glyph)
{
    if (s_oled_ready == 0U)
    {
        return;
    }

    if ((x > (BSP_OLED_WIDTH - 16U)) || (page >= (BSP_OLED_PAGES - 1U)))
    {
        return;
    }

    OLED_SetPos(x, page);
    OLED_WriteDataBlock(glyph, 16U);

    OLED_SetPos(x, (uint8_t)(page + 1U));
    OLED_WriteDataBlock(&glyph[16U], 16U);
}

static void OLED_ShowCnLine(uint8_t x, uint8_t page, const uint8_t *glyphs, uint8_t len)
{
    uint8_t i;

    for (i = 0U; i < len; i++)
    {
        if (x > (BSP_OLED_WIDTH - 16U))
        {
            break;
        }

        OLED_ShowGlyph16(x, page, kFontChinese16[glyphs[i]]);
        x = (uint8_t)(x + 16U);
    }
}

static void OLED_FormatFreqValue(uint32_t freq_hz, char *buf, size_t buf_size)
{
    if ((buf == NULL) || (buf_size == 0U))
    {
        return;
    }

    if (freq_hz >= 1000000UL)
    {
        snprintf(buf, buf_size, "%lu.%03luMHZ",
                 (unsigned long)(freq_hz / 1000000UL),
                 (unsigned long)((freq_hz % 1000000UL) / 1000UL));
    }
    else if (freq_hz >= 1000UL)
    {
        snprintf(buf, buf_size, "%lu.%03luKHZ",
                 (unsigned long)(freq_hz / 1000UL),
                 (unsigned long)(freq_hz % 1000UL));
    }
    else
    {
        snprintf(buf, buf_size, "%luHZ", (unsigned long)freq_hz);
    }
}

static void OLED_FormatTimeValue(uint32_t time_ticks, char *buf, size_t buf_size)
{
    uint32_t time_ns;

    if ((buf == NULL) || (buf_size == 0U))
    {
        return;
    }

    time_ns = Capture_TicksToNsRounded(time_ticks);

    if (time_ns >= 1000000000UL)
    {
        snprintf(buf, buf_size, "%lu.%03luS",
                 (unsigned long)(time_ns / 1000000000UL),
                 (unsigned long)((time_ns % 1000000000UL) / 1000000UL));
    }
    else if (time_ns >= 1000000UL)
    {
        snprintf(buf, buf_size, "%lu.%03luMS",
                 (unsigned long)(time_ns / 1000000UL),
                 (unsigned long)((time_ns % 1000000UL) / 1000UL));
    }
    else if (time_ns >= 1000UL)
    {
        snprintf(buf, buf_size, "%lu.%03luUS",
                 (unsigned long)(time_ns / 1000UL),
                 (unsigned long)(time_ns % 1000UL));
    }
    else
    {
        snprintf(buf, buf_size, "%luNS", (unsigned long)time_ns);
    }
}

static void OLED_ResetFieldCache(void)
{
    memset(s_oled_field_cache, 0, sizeof(s_oled_field_cache));
}

static void OLED_ShowStringField(uint8_t x, uint8_t page, uint8_t width_chars, const char *str)
{
    char field_buf[22];
    uint8_t i;

    if (width_chars >= sizeof(field_buf))
    {
        width_chars = (uint8_t)(sizeof(field_buf) - 1U);
    }

    memset(field_buf, ' ', width_chars);
    field_buf[width_chars] = '\0';

    if (str != NULL)
    {
        for (i = 0U; (i < width_chars) && (str[i] != '\0'); i++)
        {
            field_buf[i] = str[i];
        }
    }

    FUN_OLED_ShowString(x, page, field_buf);
}

static void OLED_ShowStringFieldCached(OledFieldId_t field_id,
                                       uint8_t x,
                                       uint8_t page,
                                       uint8_t width_chars,
                                       const char *str,
                                       uint8_t force_refresh)
{
    char field_buf[22];
    uint8_t i;

    if ((uint32_t)field_id >= (uint32_t)OLED_FIELD_MAX)
    {
        OLED_ShowStringField(x, page, width_chars, str);
        return;
    }

    if (width_chars >= sizeof(field_buf))
    {
        width_chars = (uint8_t)(sizeof(field_buf) - 1U);
    }

    memset(field_buf, ' ', width_chars);
    field_buf[width_chars] = '\0';

    if (str != NULL)
    {
        for (i = 0U; (i < width_chars) && (str[i] != '\0'); i++)
        {
            field_buf[i] = str[i];
        }
    }

    if ((force_refresh == 0U) &&
        (strncmp(s_oled_field_cache[field_id], field_buf, sizeof(field_buf)) == 0))
    {
        return;
    }

    memcpy(s_oled_field_cache[field_id], field_buf, sizeof(field_buf));
    FUN_OLED_ShowString(x, page, field_buf);
}

static const uint8_t *OLED_GetFont(char ch)
{
    if ((ch >= 'a') && (ch <= 'z'))
    {
        ch = (char)(ch - 32);
    }

    if ((ch >= '0') && (ch <= '9'))
    {
        return kFontDigits[ch - '0'];
    }

    if ((ch >= 'A') && (ch <= 'Z'))
    {
        return kFontUpper[ch - 'A'];
    }

    switch (ch)
    {
    case ' ':
        return kFontSpace;
    case ':':
        return kFontColon;
    case '.':
        return kFontDot;
    case '%':
        return kFontPercent;
    case '-':
        return kFontMinus;
    case '/':
        return kFontSlash;
    default:
        return kFontQuestion;
    }
}

void FUN_OLED_Init(void)
{
    uint8_t i;
    const uint8_t init_cmds[] =
    {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40,
        0x8D, 0x14, 0x20, 0x02, 0xA1, 0xC8, 0xDA, 0x12,
        0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6,
        0xAF
    };

    HAL_Delay(50);

    if (HAL_I2C_IsDeviceReady(&hi2c1, BSP_OLED_I2C_ADDR, 3, 100) != HAL_OK)
    {
        s_oled_ready = 0U;
        return;
    }

    s_oled_ready = 1U;

    for (i = 0; i < sizeof(init_cmds); i++)
    {
        OLED_WriteCommand(init_cmds[i]);
    }

    FUN_OLED_Clear();
}

void FUN_OLED_Clear(void)
{
    uint8_t page;
    uint8_t tx_buf[129];

    if (s_oled_ready == 0U)
    {
        return;
    }

    OLED_ResetFieldCache();

    memset(tx_buf, 0, sizeof(tx_buf));
    tx_buf[0] = 0x40;

    for (page = 0; page < BSP_OLED_PAGES; page++)
    {
        OLED_SetPos(0, page);
        HAL_I2C_Master_Transmit(&hi2c1, BSP_OLED_I2C_ADDR, tx_buf, sizeof(tx_buf), HAL_MAX_DELAY);
    }
}

void FUN_OLED_ShowChar(uint8_t x, uint8_t page, char ch)
{
    const uint8_t *font;

    if (s_oled_ready == 0U)
    {
        return;
    }

    if ((x > (BSP_OLED_WIDTH - 6U)) || (page >= BSP_OLED_PAGES))
    {
        return;
    }

    font = OLED_GetFont(ch);
    OLED_SetPos(x, page);
    OLED_WriteDataBlock(font, 6U);
}

void FUN_OLED_ShowString(uint8_t x, uint8_t page, const char *str)
{
    while ((*str != '\0') && (x <= (BSP_OLED_WIDTH - 6U)))
    {
        FUN_OLED_ShowChar(x, page, *str);
        x = (uint8_t)(x + 6U);
        str++;
    }
}

void FUN_OLED_ShowNum(uint8_t x, uint8_t page, uint32_t num, uint8_t len)
{
    char num_buf[16];

    if (len > 10U)
    {
        len = 10U;
    }

    snprintf(num_buf, sizeof(num_buf), "%*lu", (int)len, (unsigned long)num);
    FUN_OLED_ShowString(x, page, num_buf);
}

static uint32_t ABS_DiffU32(uint32_t left, uint32_t right)
{
    if (left >= right)
    {
        return left - right;
    }

    return right - left;
}

static uint8_t OLED_IsPageRedrawRequired(void)
{
    if ((s_oled_force_refresh != 0U) || (s_last_oled_page != s_oled_page))
    {
        return 1U;
    }

    return 0U;
}

#if (BSP_HW_HAS_KEY != 0U)
static void KEY_GPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_AFIO_CLK_ENABLE();

    memset(&GPIO_InitStruct, 0, sizeof(GPIO_InitStruct));
    GPIO_InitStruct.Pin = BSP_KEY_Pin;
    GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
    GPIO_InitStruct.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(BSP_KEY_GPIO_Port, &GPIO_InitStruct);

    s_key_event_pending = 0U;
    s_key_state = KEY_STATE_IDLE;
    s_key_state_enter_ms = HAL_GetTick();
}

static uint8_t KEY_FetchPressedEvent(void)
{
    uint8_t pressed_event;

    __disable_irq();
    pressed_event = s_key_event_pending;
    s_key_event_pending = 0U;
    __enable_irq();

    return pressed_event;
}

static void KEY_StateMachineUpdate(uint32_t now_ms)
{
    GPIO_PinState level;
    uint32_t elapsed;

    level = HAL_GPIO_ReadPin(BSP_KEY_GPIO_Port, BSP_KEY_Pin);
    elapsed = now_ms - s_key_state_enter_ms;

    switch (s_key_state)
    {
    case KEY_STATE_IDLE:
        if (level == BSP_KEY_ACTIVE_LEVEL)
        {
            s_key_state = KEY_STATE_PRESS;
            s_key_state_enter_ms = now_ms;
        }
        break;

    case KEY_STATE_PRESS:
        if (level != BSP_KEY_ACTIVE_LEVEL)
        {
            s_key_state = KEY_STATE_IDLE;
            s_key_state_enter_ms = now_ms;
        }
        else if (elapsed >= BSP_KEY_DEBOUNCE_MS)
        {
            s_key_state = KEY_STATE_HOLD;
            s_key_state_enter_ms = now_ms;
            __disable_irq();
            s_key_event_pending = 1U;
            __enable_irq();
        }
        break;

    case KEY_STATE_HOLD:
        if (level != BSP_KEY_ACTIVE_LEVEL)
        {
            s_key_state = KEY_STATE_RELEASE;
            s_key_state_enter_ms = now_ms;
        }
        break;

    case KEY_STATE_RELEASE:
        if (level == BSP_KEY_ACTIVE_LEVEL)
        {
            s_key_state = KEY_STATE_HOLD;
            s_key_state_enter_ms = now_ms;
        }
        else if (elapsed >= BSP_KEY_DEBOUNCE_MS)
        {
            s_key_state = KEY_STATE_IDLE;
            s_key_state_enter_ms = now_ms;
        }
        break;

    default:
        s_key_state = KEY_STATE_IDLE;
        s_key_state_enter_ms = now_ms;
        break;
    }
}
#endif

void FUN_TIM2_CaptureStart(void)
{
    memset((void *)&s_capture_ctx, 0, sizeof(s_capture_ctx));
    memset((void *)s_rise_dma, 0, sizeof(s_rise_dma));
    memset((void *)s_fall_dma, 0, sizeof(s_fall_dma));
    s_rise_rd = 0U;
    s_fall_rd = 0U;
    TIM2_ResetExtendState();
    Capture_ResetPeriodFilter();
    Capture_ResetHighFilter();
    s_capture_ctx.last_rise_tick_ms = HAL_GetTick();
    s_capture_ctx.last_fall_tick_ms = HAL_GetTick();

    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_TIM2_CLK_ENABLE();

    TIM2->CR1  = 0U;
    TIM2->CR2  = 0U;
    TIM2->SMCR = 0U;
    TIM2->DIER = 0U;
    TIM2->CCER = 0U;
    TIM2->SR   = 0U;
    TIM2->PSC  = (uint32_t)((BSP_TIM2_INPUT_CLK_HZ / BSP_TIM2_COUNTER_CLK_HZ) - 1UL);
    TIM2->ARR  = (BSP_TIM2_COUNTER_MAX_TICKS - 1UL);
    TIM2->CNT  = 0U;
    TIM2->EGR  = TIM_EGR_UG;
    TIM2->SR   = 0U;

    TIM2->CCMR1 = (0x3UL << 12) | (0x2UL << 8) | (0x3UL << 4) | (0x1UL << 0);
    TIM2->CCER  = TIM_CCER_CC1E | TIM_CCER_CC2E | TIM_CCER_CC2P;

    DMA1_Channel5->CCR = 0U;
    DMA1_Channel7->CCR = 0U;
    DMA1->IFCR = DMA_IFCR_CGIF5 | DMA_IFCR_CTCIF5 | DMA_IFCR_CHTIF5 | DMA_IFCR_CTEIF5 |
                 DMA_IFCR_CGIF7 | DMA_IFCR_CTCIF7 | DMA_IFCR_CHTIF7 | DMA_IFCR_CTEIF7;

    DMA1_Channel5->CPAR  = (uint32_t)&TIM2->CCR1;
    DMA1_Channel5->CMAR  = (uint32_t)s_rise_dma;
    DMA1_Channel5->CNDTR = BSP_TIM2_DMA_DEPTH;
    DMA1_Channel5->CCR   = DMA_CCR_PL_1 | DMA_CCR_MSIZE_1 | DMA_CCR_PSIZE_1 |
                           DMA_CCR_MINC | DMA_CCR_CIRC | DMA_CCR_HTIE | DMA_CCR_TCIE;

    DMA1_Channel7->CPAR  = (uint32_t)&TIM2->CCR2;
    DMA1_Channel7->CMAR  = (uint32_t)s_fall_dma;
    DMA1_Channel7->CNDTR = BSP_TIM2_DMA_DEPTH;
    DMA1_Channel7->CCR   = DMA_CCR_PL_1 | DMA_CCR_MSIZE_1 | DMA_CCR_PSIZE_1 |
                           DMA_CCR_MINC | DMA_CCR_CIRC | DMA_CCR_HTIE | DMA_CCR_TCIE;

    HAL_NVIC_SetPriority(DMA1_Channel5_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel5_IRQn);
    HAL_NVIC_SetPriority(DMA1_Channel7_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel7_IRQn);

    DMA1_Channel5->CCR |= DMA_CCR_EN;
    DMA1_Channel7->CCR |= DMA_CCR_EN;

    TIM2->DIER = TIM_DIER_CC1DE | TIM_DIER_CC2DE | TIM_DIER_UIE;
    TIM2->CR1  = TIM_CR1_CEN;
}

static void TIM2_ResetExtendState(void)
{
    memset((void *)&s_rise_extend, 0, sizeof(s_rise_extend));
    memset((void *)&s_fall_extend, 0, sizeof(s_fall_extend));
}

static uint32_t TIM2_DMA_RiseWritePos(void)
{
    return (uint32_t)((BSP_TIM2_DMA_DEPTH - DMA1_Channel5->CNDTR) & BSP_TIM2_DMA_MASK);
}

static uint32_t TIM2_DMA_FallWritePos(void)
{
    return (uint32_t)((BSP_TIM2_DMA_DEPTH - DMA1_Channel7->CNDTR) & BSP_TIM2_DMA_MASK);
}

static uint32_t TIM2_ReadExtendedNow(void)
{
    uint32_t overflow_count;
    uint32_t counter;
    uint32_t status;

    __disable_irq();
    overflow_count = s_capture_ctx.overflow_count;
    counter = TIM2->CNT;
    status = TIM2->SR;
    __enable_irq();

    if (((status & TIM_SR_UIF) != 0U) && (counter < (BSP_TIM2_COUNTER_MAX_TICKS / 2UL)))
    {
        overflow_count++;
    }

    return (overflow_count * BSP_TIM2_COUNTER_MAX_TICKS) + (uint32_t)(uint16_t)counter;
}

static uint32_t TIM2_CaptureTickFromNow(uint16_t raw_capture)
{
    uint32_t now_tick;
    uint16_t now_raw;
    uint32_t capture_tick;

    now_tick = TIM2_ReadExtendedNow();
    now_raw = (uint16_t)now_tick;
    capture_tick = now_tick - (uint32_t)now_raw + (uint32_t)raw_capture;

    if (((uint32_t)raw_capture > (uint32_t)now_raw) && (capture_tick >= BSP_TIM2_COUNTER_MAX_TICKS))
    {
        capture_tick -= BSP_TIM2_COUNTER_MAX_TICKS;
    }

    return capture_tick;
}

static uint32_t TIM2_ExtendCapturedTick(CaptureExtendState_t *state, uint32_t raw_capture)
{
    uint16_t raw16;
    uint32_t approx_tick;
    uint32_t extended_tick;

    raw16 = (uint16_t)raw_capture;
    approx_tick = TIM2_CaptureTickFromNow(raw16);
    extended_tick = approx_tick;

    if (state->valid != 0U)
    {
        uint32_t sequential_tick;

        sequential_tick = state->last_tick + (uint32_t)(uint16_t)(raw16 - state->last_raw);
        if (ABS_DiffU32(approx_tick, sequential_tick) <= (BSP_TIM2_COUNTER_MAX_TICKS / 2UL))
        {
            extended_tick = sequential_tick;
        }
        else
        {
            while (extended_tick < state->last_tick)
            {
                extended_tick += BSP_TIM2_COUNTER_MAX_TICKS;
            }
        }
    }

    state->last_tick = extended_tick;
    state->last_raw = raw16;
    state->valid = 1U;
    return extended_tick;
}

static void TIM2_DMA_Process(void)
{
    uint32_t rise_wr = TIM2_DMA_RiseWritePos();
    uint32_t fall_wr = TIM2_DMA_FallWritePos();

    __DMB();

    while (s_rise_rd != rise_wr)
    {
        uint32_t cur_rise = TIM2_ExtendCapturedTick(&s_rise_extend,
                                                    s_rise_dma[s_rise_rd & BSP_TIM2_DMA_MASK]);
        s_rise_rd++;

        if (s_capture_ctx.rise_ready == 0U)
        {
            s_capture_ctx.last_rise_capture = cur_rise;
            s_capture_ctx.rise_ready = 1U;
            s_capture_ctx.pending_high_valid = 0U;
            s_capture_ctx.last_rise_tick_ms = HAL_GetTick();
            continue;
        }

        {
            uint32_t period_ticks = cur_rise - s_capture_ctx.last_rise_capture;
            uint8_t high_valid = 0U;
            uint32_t high_ticks = 0U;
            uint32_t fall_scan = s_fall_rd;
            CaptureExtendState_t fall_scan_state = s_fall_extend;

            if (period_ticks == 0U)
            {
                s_capture_ctx.last_rise_capture = cur_rise;
                continue;
            }

            while (fall_scan != fall_wr)
            {
                CaptureExtendState_t fall_next_state = fall_scan_state;
                uint32_t fall_tick = TIM2_ExtendCapturedTick(&fall_next_state,
                                                             s_fall_dma[fall_scan & BSP_TIM2_DMA_MASK]);
                int32_t dist_from_last = (int32_t)(fall_tick - s_capture_ctx.last_rise_capture);

                if (dist_from_last <= 0)
                {
                    fall_scan_state = fall_next_state;
                    fall_scan++;
                    continue;
                }
                if ((uint32_t)dist_from_last >= period_ticks)
                {
                    break;
                }

                high_ticks = (uint32_t)dist_from_last;
                high_valid = 1U;
                fall_scan_state = fall_next_state;
                fall_scan++;
            }

            s_fall_extend = fall_scan_state;
            s_fall_rd = fall_scan;
            s_capture_ctx.last_rise_tick_ms = HAL_GetTick();
            if (high_valid != 0U)
            {
                s_capture_ctx.last_fall_tick_ms = s_capture_ctx.last_rise_tick_ms;
            }

            Capture_PushPeriodSample(period_ticks);
            if (high_valid != 0U)
            {
                Capture_PushHighSample(high_ticks, period_ticks);
            }

            s_capture_ctx.last_rise_capture = cur_rise;
        }
    }
}

#if 0
static void ADC_EnableCycleCounter(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0UL;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static uint32_t ADC_ReadCycleCounter(void)
{
    return DWT->CYCCNT;
}

static uint8_t ADC_DMA_Init(void)
{
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_DMA1_CLK_ENABLE();
    __HAL_RCC_ADC1_CLK_ENABLE();

    MODIFY_REG(RCC->CFGR, RCC_CFGR_ADCPRE, RCC_CFGR_ADCPRE_DIV6);

    GPIOA->CRL &= ~(GPIO_CRL_MODE0 | GPIO_CRL_CNF0);

    DMA1_Channel1->CCR &= ~DMA_CCR_EN;
    DMA1->IFCR = DMA_IFCR_CGIF1 | DMA_IFCR_CTCIF1 | DMA_IFCR_CHTIF1 | DMA_IFCR_CTEIF1;
    DMA1_Channel1->CPAR = (uint32_t)&ADC1->DR;
    DMA1_Channel1->CMAR = (uint32_t)s_adc_dma_buffer;
    DMA1_Channel1->CNDTR = BSP_ADC_DMA_BUFFER_LENGTH;
    DMA1_Channel1->CCR = DMA_CCR_PL |
                         DMA_CCR_MSIZE_0 |
                         DMA_CCR_PSIZE_0 |
                         DMA_CCR_MINC |
                         DMA_CCR_CIRC |
                         DMA_CCR_HTIE |
                         DMA_CCR_TCIE;

    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, 3, 0);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);

    ADC1->CR1 = 0UL;
    ADC1->CR2 = ADC_CR2_DMA | ADC_CR2_CONT | ADC_CR2_EXTTRIG | ADC_CR2_EXTSEL;
    ADC1->SMPR1 = 0UL;
    ADC1->SMPR2 = ADC_SMPR2_SMP0_1;
    ADC1->SQR1 = 0UL;
    ADC1->SQR2 = 0UL;
    ADC1->SQR3 = 0UL;

    ADC1->CR2 |= ADC_CR2_ADON;
    for (volatile uint32_t delay = 0UL; delay < 256UL; delay++)
    {
        __NOP();
    }

    ADC1->CR2 |= ADC_CR2_RSTCAL;
    if (ADC_WaitBitClear(&ADC1->CR2, ADC_CR2_RSTCAL, 200000UL) == 0U)
    {
        HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
        return 0U;
    }

    ADC1->CR2 |= ADC_CR2_CAL;
    if (ADC_WaitBitClear(&ADC1->CR2, ADC_CR2_CAL, 400000UL) == 0U)
    {
        HAL_NVIC_DisableIRQ(DMA1_Channel1_IRQn);
        return 0U;
    }

    return 1U;
}

static void ADC_DMA_Start(void)
{
    memset((void *)s_adc_dma_buffer, 0, sizeof(s_adc_dma_buffer));
    Capture_ResetPeriodFilter();
    Capture_ResetHighFilter();

    DMA1_Channel1->CCR &= ~DMA_CCR_EN;
    DMA1->IFCR = DMA_IFCR_CGIF1 | DMA_IFCR_CTCIF1 | DMA_IFCR_CHTIF1 | DMA_IFCR_CTEIF1;
    DMA1_Channel1->CNDTR = BSP_ADC_DMA_BUFFER_LENGTH;
    DMA1_Channel1->CCR |= DMA_CCR_EN;

    ADC1->SR = 0UL;
    ADC1->CR2 |= ADC_CR2_ADON;
    ADC1->CR2 |= ADC_CR2_SWSTART;
}

static uint8_t ADC_WaitBitClear(volatile uint32_t *reg, uint32_t mask, uint32_t timeout_loops)
{
    while (((*reg & mask) != 0UL) && (timeout_loops != 0UL))
    {
        timeout_loops--;
    }

    return (uint8_t)((*reg & mask) == 0UL);
}
#endif

static void Capture_ResetPeriodFilter(void)
{
    s_capture_ctx.period_sum = 0UL;
    s_capture_ctx.period_index = 0U;
    s_capture_ctx.period_count = 0U;
    s_capture_ctx.data.freq_hz = 0UL;
    s_capture_ctx.data.period_ticks = 0UL;
    s_capture_ctx.data.freq_valid = 0U;
}

static void Capture_ResetHighFilter(void)
{
    s_capture_ctx.high_sum = 0UL;
    s_capture_ctx.high_index = 0U;
    s_capture_ctx.high_count = 0U;
    s_capture_ctx.pending_high_ticks = 0UL;
    s_capture_ctx.pending_high_valid = 0U;
    s_capture_ctx.data.high_ticks = 0UL;
    s_capture_ctx.data.duty_x10 = 0U;
    s_capture_ctx.data.duty_valid = 0U;
}

static uint32_t Capture_TicksToNsRounded(uint32_t ticks)
{
    return (uint32_t)((((uint64_t)ticks * 1000000000ULL) + (BSP_TIM2_COUNTER_CLK_HZ / 2ULL)) /
                      BSP_TIM2_COUNTER_CLK_HZ);
}

static uint32_t Capture_TicksToMsCeil(uint32_t ticks)
{
    return (uint32_t)((((uint64_t)ticks * 1000ULL) + (BSP_TIM2_COUNTER_CLK_HZ - 1ULL)) /
                      BSP_TIM2_COUNTER_CLK_HZ);
}

static uint32_t Capture_NsToTicksCeil(uint32_t time_ns)
{
    return (uint32_t)((((uint64_t)time_ns * BSP_TIM2_COUNTER_CLK_HZ) + 999999999ULL) / 1000000000ULL);
}

#if 0
void FUN_ADC_DMA_IRQHandler(void)
{
    uint32_t dma_status;
    uint32_t block_end_cycle;

    if (s_measure_start_ok == 0U)
    {
        return;
    }

    dma_status = DMA1->ISR;
    block_end_cycle = ADC_ReadCycleCounter();

    if ((dma_status & DMA_ISR_HTIF1) != 0U)
    {
        DMA1->IFCR = DMA_IFCR_CHTIF1;
        ADC_ProcessDmaBlock(0U, BSP_ADC_DMA_BLOCK_SAMPLES, block_end_cycle);
    }

    if ((dma_status & DMA_ISR_TCIF1) != 0U)
    {
        DMA1->IFCR = DMA_IFCR_CTCIF1;
        ADC_ProcessDmaBlock(BSP_ADC_DMA_BLOCK_SAMPLES, BSP_ADC_DMA_BLOCK_SAMPLES, block_end_cycle);
    }

    if ((dma_status & DMA_ISR_TEIF1) != 0U)
    {
        DMA1->IFCR = DMA_IFCR_CTEIF1;
    }
}

static void ADC_ProcessDmaBlock(uint32_t offset, uint32_t count, uint32_t block_end_cycle)
{
    uint32_t block_start_cycle;
    uint32_t block_delta_cycles;
    uint32_t index;

    if (s_adc_measure_ctx.dma_timing_valid == 0U)
    {
        s_adc_measure_ctx.last_dma_cycle = block_end_cycle;
        s_adc_measure_ctx.dma_timing_valid = 1U;
        return;
    }

    block_start_cycle = s_adc_measure_ctx.last_dma_cycle;
    block_delta_cycles = block_end_cycle - block_start_cycle;
    s_adc_measure_ctx.last_dma_cycle = block_end_cycle;

    if (block_delta_cycles == 0UL)
    {
        return;
    }

    for (index = 0U; index < count; index++)
    {
        uint32_t sample_cycle;

        sample_cycle = block_start_cycle +
                       (uint32_t)((((uint64_t)(index + 1UL)) * block_delta_cycles) / count);
        ADC_ProcessSample(s_adc_dma_buffer[offset + index], sample_cycle);
    }
}

static void ADC_ProcessSample(uint16_t sample, uint32_t sample_cycle)
{
    uint16_t threshold;
    uint16_t hysteresis;
    int32_t dc_error;
    int32_t env_error;
    int32_t delta;
    int8_t zone_state;

    if (s_adc_measure_ctx.sample_valid == 0U)
    {
        s_adc_measure_ctx.prev_sample = sample;
        s_adc_measure_ctx.prev_sample_cycle = sample_cycle;
        s_adc_measure_ctx.dc_level = sample;
        s_adc_measure_ctx.env_level = 0U;
        s_adc_measure_ctx.schmitt_state = 0;
        s_adc_measure_ctx.sample_valid = 1U;
        return;
    }

    dc_error = (int32_t)sample - (int32_t)s_adc_measure_ctx.dc_level;
    s_adc_measure_ctx.dc_level = (uint16_t)((int32_t)s_adc_measure_ctx.dc_level +
                                            (dc_error >> BSP_ADC_DC_FILTER_SHIFT));

    delta = (int32_t)sample - (int32_t)s_adc_measure_ctx.dc_level;
    if (delta < 0)
    {
        delta = -delta;
    }

    env_error = delta - (int32_t)s_adc_measure_ctx.env_level;
    s_adc_measure_ctx.env_level = (uint16_t)((int32_t)s_adc_measure_ctx.env_level +
                                             (env_error >> BSP_ADC_ENV_FILTER_SHIFT));

    hysteresis = (uint16_t)(s_adc_measure_ctx.env_level / 4U);
    if (hysteresis < BSP_ADC_MIN_HYST_COUNTS)
    {
        hysteresis = BSP_ADC_MIN_HYST_COUNTS;
    }

    zone_state = 0;
    if ((uint32_t)sample > ((uint32_t)s_adc_measure_ctx.dc_level + hysteresis))
    {
        zone_state = 1;
    }
    else if ((uint32_t)sample + hysteresis < (uint32_t)s_adc_measure_ctx.dc_level)
    {
        zone_state = -1;
    }

    if ((s_adc_measure_ctx.sample_valid != 0U) &&
        (s_adc_measure_ctx.env_level >= BSP_ADC_MIN_AMPLITUDE_COUNTS))
    {
        threshold = s_adc_measure_ctx.dc_level;

        if ((s_adc_measure_ctx.schmitt_state <= 0) &&
            (zone_state > 0) &&
            (sample > s_adc_measure_ctx.prev_sample))
        {
            ADC_HandleRisingCross(ADC_InterpolateCrossCycle(s_adc_measure_ctx.prev_sample,
                                                            sample,
                                                            threshold,
                                                            s_adc_measure_ctx.prev_sample_cycle,
                                                            sample_cycle));
        }
        else if ((s_adc_measure_ctx.schmitt_state >= 0) &&
                 (zone_state < 0) &&
                 (sample < s_adc_measure_ctx.prev_sample))
        {
            ADC_HandleFallingCross(ADC_InterpolateCrossCycle(s_adc_measure_ctx.prev_sample,
                                                             sample,
                                                             threshold,
                                                             s_adc_measure_ctx.prev_sample_cycle,
                                                             sample_cycle));
        }
    }

    if (zone_state != 0)
    {
        s_adc_measure_ctx.schmitt_state = zone_state;
    }

    s_adc_measure_ctx.prev_sample = sample;
    s_adc_measure_ctx.prev_sample_cycle = sample_cycle;
}

static uint32_t ADC_InterpolateCrossCycle(uint16_t left_sample,
                                          uint16_t right_sample,
                                          uint16_t threshold,
                                          uint32_t left_cycle,
                                          uint32_t right_cycle)
{
    int32_t sample_delta;
    int32_t threshold_delta;
    uint32_t cycle_delta;
    uint32_t interpolated_delta;

    sample_delta = (int32_t)right_sample - (int32_t)left_sample;
    if (sample_delta == 0)
    {
        return right_cycle;
    }

    threshold_delta = (int32_t)threshold - (int32_t)left_sample;
    cycle_delta = right_cycle - left_cycle;
    interpolated_delta = (uint32_t)((((int64_t)cycle_delta) * threshold_delta) / sample_delta);

    return left_cycle + interpolated_delta;
}

static void ADC_HandleRisingCross(uint32_t cross_cycle)
{
    uint32_t diff_ticks;

    s_adc_measure_ctx.rising_cross_count++;

    if (s_capture_ctx.rise_ready != 0U)
    {
        diff_ticks = cross_cycle - s_capture_ctx.last_rise_capture;
        if (diff_ticks != 0UL)
        {
            Capture_PushPeriodSample(diff_ticks);

            if (s_capture_ctx.pending_high_valid != 0U)
            {
                if (s_capture_ctx.pending_high_ticks <= diff_ticks)
                {
                    Capture_PushHighSample(s_capture_ctx.pending_high_ticks, diff_ticks);
                }
                else
                {
                    Capture_ResetHighFilter();
                }
            }
        }
    }

    s_capture_ctx.pending_high_valid = 0U;
    s_capture_ctx.last_rise_capture = cross_cycle;
    s_capture_ctx.last_rise_tick_ms = HAL_GetTick();
    s_capture_ctx.rise_ready = 1U;
}

static void ADC_HandleFallingCross(uint32_t cross_cycle)
{
    uint32_t diff_ticks;

    s_adc_measure_ctx.falling_cross_count++;

    if (s_capture_ctx.rise_ready == 0U)
    {
        return;
    }

    diff_ticks = cross_cycle - s_capture_ctx.last_rise_capture;
    if ((diff_ticks != 0UL) && (s_capture_ctx.pending_high_valid == 0U))
    {
        s_capture_ctx.pending_high_ticks = diff_ticks;
        s_capture_ctx.pending_high_valid = 1U;
        s_capture_ctx.last_fall_tick_ms = HAL_GetTick();
    }
}
#endif

static uint8_t Capture_ShouldResetWindow(uint32_t average_ticks, uint32_t sample_ticks)
{
    uint32_t diff_ticks;

    if (average_ticks == 0UL)
    {
        return 0U;
    }

    diff_ticks = ABS_DiffU32(average_ticks, sample_ticks);
    if (((uint64_t)diff_ticks * 100ULL) > ((uint64_t)average_ticks * BSP_CAPTURE_RESET_PERCENT))
    {
        return 1U;
    }

    return 0U;
}

static void Capture_PushPeriodSample(uint32_t period_ticks)
{
    uint32_t average_ticks;

    average_ticks = (s_capture_ctx.period_count != 0U) ? (s_capture_ctx.period_sum / s_capture_ctx.period_count) : 0UL;
    if (Capture_ShouldResetWindow(average_ticks, period_ticks) != 0U)
    {
        Capture_ResetPeriodFilter();
        Capture_ResetHighFilter();
    }

    if (s_capture_ctx.period_count >= BSP_CAPTURE_FILTER_DEPTH)
    {
        s_capture_ctx.period_sum -= s_capture_ctx.period_window[s_capture_ctx.period_index];
    }
    else
    {
        s_capture_ctx.period_count++;
    }

    s_capture_ctx.period_window[s_capture_ctx.period_index] = period_ticks;
    s_capture_ctx.period_sum += period_ticks;
    s_capture_ctx.period_index = (uint8_t)((s_capture_ctx.period_index + 1U) % BSP_CAPTURE_FILTER_DEPTH);

    average_ticks = s_capture_ctx.period_sum / s_capture_ctx.period_count;
    if (s_capture_ctx.period_count >= BSP_CAPTURE_VALID_MIN_SAMPLES)
    {
        s_capture_ctx.data.period_ticks = average_ticks;
        s_capture_ctx.data.freq_hz = (uint32_t)((((uint64_t)BSP_TIM2_COUNTER_CLK_HZ) + (average_ticks / 2ULL)) /
                                                average_ticks);
        s_capture_ctx.data.freq_valid = 1U;
    }
    else
    {
        s_capture_ctx.data.period_ticks = 0UL;
        s_capture_ctx.data.freq_hz = 0UL;
        s_capture_ctx.data.freq_valid = 0U;
    }
}

static void Capture_PushHighSample(uint32_t high_ticks, uint32_t period_ticks)
{
    uint32_t average_ticks;
    uint32_t average_period_ticks;

    if (period_ticks == 0UL)
    {
        return;
    }

    average_ticks = (s_capture_ctx.high_count != 0U) ? (s_capture_ctx.high_sum / s_capture_ctx.high_count) : 0UL;
    if (Capture_ShouldResetWindow(average_ticks, high_ticks) != 0U)
    {
        Capture_ResetHighFilter();
    }

    if (s_capture_ctx.high_count >= BSP_CAPTURE_FILTER_DEPTH)
    {
        s_capture_ctx.high_sum -= s_capture_ctx.high_window[s_capture_ctx.high_index];
    }
    else
    {
        s_capture_ctx.high_count++;
    }

    s_capture_ctx.high_window[s_capture_ctx.high_index] = high_ticks;
    s_capture_ctx.high_sum += high_ticks;
    s_capture_ctx.high_index = (uint8_t)((s_capture_ctx.high_index + 1U) % BSP_CAPTURE_FILTER_DEPTH);

    average_ticks = s_capture_ctx.high_sum / s_capture_ctx.high_count;
    if (average_ticks > period_ticks)
    {
        average_ticks = period_ticks;
    }

    if (s_capture_ctx.high_count >= BSP_CAPTURE_VALID_MIN_SAMPLES)
    {
        average_period_ticks = s_capture_ctx.data.period_ticks;
        if (average_period_ticks == 0UL)
        {
            average_period_ticks = period_ticks;
        }
        if (average_ticks > average_period_ticks)
        {
            average_ticks = average_period_ticks;
        }

        s_capture_ctx.data.high_ticks = average_ticks;
        s_capture_ctx.data.duty_x10 = (uint16_t)((((uint64_t)average_ticks * 1000ULL) +
                                                  (average_period_ticks / 2ULL)) /
                                                 average_period_ticks);
        s_capture_ctx.data.duty_valid = 1U;
    }
    else
    {
        s_capture_ctx.data.high_ticks = 0UL;
        s_capture_ctx.data.duty_x10 = 0U;
        s_capture_ctx.data.duty_valid = 0U;
    }
}

static uint32_t Capture_GetTimeoutMs(void)
{
    uint32_t timeout_ms;
    uint32_t period_ms;
    uint32_t period_ticks;
    uint32_t scaled_timeout;

    timeout_ms = BSP_CAPTURE_TIMEOUT_MIN_MS;
    period_ticks = s_capture_ctx.data.period_ticks;

    if (period_ticks != 0UL)
    {
        period_ms = Capture_TicksToMsCeil(period_ticks);
        if (period_ms != 0UL)
        {
            scaled_timeout = period_ms * BSP_CAPTURE_TIMEOUT_PERIODS;
            if (scaled_timeout > timeout_ms)
            {
                timeout_ms = scaled_timeout;
            }
        }
    }

    if (timeout_ms > BSP_CAPTURE_TIMEOUT_MAX_MS)
    {
        timeout_ms = BSP_CAPTURE_TIMEOUT_MAX_MS;
    }

    return timeout_ms;
}
BSP_FreqData_t FUN_TIM2_GetFreqData(void)
{
    BSP_FreqData_t data_copy;

    __disable_irq();
    data_copy = s_capture_ctx.data;
    __enable_irq();

    return data_copy;
}

static void OLED_ShowBootScreen(void)
{
    if (s_oled_ready == 0U)
    {
        return;
    }

    FUN_OLED_Clear();
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    OLED_ShowCnLine(0, 0, kCnLineCounter, (uint8_t)(sizeof(kCnLineCounter) / sizeof(kCnLineCounter[0])));
    OLED_ShowCnLine(0, 2, kCnLineFreq, (uint8_t)(sizeof(kCnLineFreq) / sizeof(kCnLineFreq[0])));
    OLED_ShowCnLine(0, 4, kCnLineDuty, (uint8_t)(sizeof(kCnLineDuty) / sizeof(kCnLineDuty[0])));
    OLED_ShowCnLine(0, 6, kCnLineStatus, (uint8_t)(sizeof(kCnLineStatus) / sizeof(kCnLineStatus[0])));
#else
    OLED_ShowCnLine(0, 0, kCnLineCounter, (uint8_t)(sizeof(kCnLineCounter) / sizeof(kCnLineCounter[0])));
    OLED_ShowCnLine(0, 2, kCnLineOnlyBoard, (uint8_t)(sizeof(kCnLineOnlyBoard) / sizeof(kCnLineOnlyBoard[0])));
    OLED_ShowCnLine(0, 4, kCnLineReserved, (uint8_t)(sizeof(kCnLineReserved) / sizeof(kCnLineReserved[0])));
    OLED_ShowCnLine(0, 6, kCnLineWaitParts, (uint8_t)(sizeof(kCnLineWaitParts) / sizeof(kCnLineWaitParts[0])));
#endif
}

#if (BSP_HW_HAS_MEASURE_FRONTEND == 0U)
static void MeasureReservedGPIO_Config(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;

    __HAL_RCC_GPIOA_CLK_ENABLE();

    memset(&GPIO_InitStruct, 0, sizeof(GPIO_InitStruct));
    GPIO_InitStruct.Pin = GPIO_PIN_0 | GPIO_PIN_1;
    GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
    GPIO_InitStruct.Pull = GPIO_PULLDOWN;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
}
#endif

#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
static void TIM2_DataTimeoutCheck(void)
{
    uint32_t now_ms;
    uint32_t timeout_ms;

    now_ms = HAL_GetTick();
    timeout_ms = Capture_GetTimeoutMs();

    if ((now_ms - s_capture_ctx.last_rise_tick_ms) > timeout_ms)
    {
        __disable_irq();
        Capture_ResetPeriodFilter();
        Capture_ResetHighFilter();
        s_capture_ctx.rise_ready = 0U;
        s_rise_rd = TIM2_DMA_RiseWritePos();
        s_fall_rd = TIM2_DMA_FallWritePos();
        TIM2_ResetExtendState();
        __enable_irq();
    }

    if ((now_ms - s_capture_ctx.last_fall_tick_ms) > timeout_ms)
    {
        __disable_irq();
        Capture_ResetHighFilter();
        s_capture_ctx.pending_high_valid = 0U;
        memset((void *)&s_fall_extend, 0, sizeof(s_fall_extend));
        __enable_irq();
    }
}
#endif

#if (BSP_HW_HAS_KEY != 0U)
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    (void)GPIO_Pin;
}
#endif

static void OLED_ShowFreqPage(const BSP_FreqData_t *freq_data)
{
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    char line_buf[22];
    uint8_t page_redraw;

    page_redraw = OLED_IsPageRedrawRequired();
    if (page_redraw != 0U)
    {
        OLED_ClearLine16(0);
        OLED_ClearLine16(2);
        OLED_ClearLine16(4);
        OLED_ClearLine16(6);
        OLED_ShowCnLine(0, 0, kCnLineCounter, (uint8_t)(sizeof(kCnLineCounter) / sizeof(kCnLineCounter[0])));
        OLED_ShowCnLine(0, 2, kCnLineFreqShort, (uint8_t)(sizeof(kCnLineFreqShort) / sizeof(kCnLineFreqShort[0])));
        OLED_ShowCnLine(0, 4, kCnLineTimeShort, (uint8_t)(sizeof(kCnLineTimeShort) / sizeof(kCnLineTimeShort[0])));
        OLED_ShowCnLine(0, 6, kCnLineDutyShort, (uint8_t)(sizeof(kCnLineDutyShort) / sizeof(kCnLineDutyShort[0])));
    }

    if (freq_data->freq_valid != 0U)
    {
        if ((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U))
        {
            OLED_ClearArea(40, 2, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        }
        OLED_FormatFreqValue(freq_data->freq_hz, line_buf, sizeof(line_buf));
        OLED_ShowStringFieldCached(OLED_FIELD_FREQ_PAGE_FREQ,
                                   40, 2, 14U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.freq_valid != 0U))
    {
        OLED_ClearArea(40, 2, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        OLED_ShowCnLine(40, 2, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }

    if (freq_data->freq_valid != 0U)
    {
        if ((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U))
        {
            OLED_ClearArea(40, 4, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        }
        OLED_FormatTimeValue(freq_data->period_ticks, line_buf, sizeof(line_buf));
        OLED_ShowStringFieldCached(OLED_FIELD_FREQ_PAGE_TIME,
                                   40, 4, 14U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.freq_valid != 0U))
    {
        OLED_ClearArea(40, 4, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        OLED_ShowCnLine(40, 4, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }

    if (freq_data->duty_valid != 0U)
    {
        char time_buf[12];

        if ((page_redraw != 0U) || (s_last_oled_data.duty_valid == 0U))
        {
            OLED_ClearArea(56, 6, (uint8_t)(BSP_OLED_WIDTH - 56U), 2U);
        }
        OLED_FormatTimeValue(freq_data->high_ticks, time_buf, sizeof(time_buf));
        snprintf(line_buf, sizeof(line_buf), "%3u.%1u%%%s",
                 (unsigned int)(freq_data->duty_x10 / 10U),
                 (unsigned int)(freq_data->duty_x10 % 10U),
                 time_buf);
        OLED_ShowStringFieldCached(OLED_FIELD_FREQ_PAGE_DUTY,
                                   56, 6, 12U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.duty_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.duty_valid != 0U))
    {
        OLED_ClearArea(56, 6, (uint8_t)(BSP_OLED_WIDTH - 56U), 2U);
        OLED_ShowCnLine(56, 6, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }
#else
    (void)freq_data;
    OLED_ShowCnLine(0, 0, kCnLineFreq, (uint8_t)(sizeof(kCnLineFreq) / sizeof(kCnLineFreq[0])));
    OLED_ShowCnLine(0, 2, kCnLineReserved, (uint8_t)(sizeof(kCnLineReserved) / sizeof(kCnLineReserved[0])));
    OLED_ShowCnLine(0, 4, kCnLineOnlyBoard, (uint8_t)(sizeof(kCnLineOnlyBoard) / sizeof(kCnLineOnlyBoard[0])));
    OLED_ShowCnLine(0, 6, kCnLineWaitParts, (uint8_t)(sizeof(kCnLineWaitParts) / sizeof(kCnLineWaitParts[0])));
#endif
}

static void OLED_ShowPeriodPage(const BSP_FreqData_t *freq_data)
{
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    char line_buf[22];
    uint8_t page_redraw;

    page_redraw = OLED_IsPageRedrawRequired();
    if (page_redraw != 0U)
    {
        OLED_ClearLine16(0);
        OLED_ClearLine16(2);
        OLED_ClearLine16(4);
        OLED_ClearLine16(6);
        OLED_ShowCnLine(0, 0, kCnLineInterval, (uint8_t)(sizeof(kCnLineInterval) / sizeof(kCnLineInterval[0])));
        OLED_ShowCnLine(0, 2, kCnLineFreqShort, (uint8_t)(sizeof(kCnLineFreqShort) / sizeof(kCnLineFreqShort[0])));
        OLED_ShowCnLine(0, 4, kCnLineTimeShort, (uint8_t)(sizeof(kCnLineTimeShort) / sizeof(kCnLineTimeShort[0])));
        OLED_ShowCnLine(0, 6, kCnLinePortShort, (uint8_t)(sizeof(kCnLinePortShort) / sizeof(kCnLinePortShort[0])));
        FUN_OLED_ShowString(40, 6, "PA0");
    }

    if (freq_data->freq_valid != 0U)
    {
        if ((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U))
        {
            OLED_ClearArea(40, 2, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        }
        OLED_FormatFreqValue(freq_data->freq_hz, line_buf, sizeof(line_buf));
        OLED_ShowStringFieldCached(OLED_FIELD_PERIOD_PAGE_FREQ,
                                   40, 2, 14U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.freq_valid != 0U))
    {
        OLED_ClearArea(40, 2, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        OLED_ShowCnLine(40, 2, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }

    if (freq_data->freq_valid != 0U)
    {
        if ((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U))
        {
            OLED_ClearArea(40, 4, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        }
        OLED_FormatTimeValue(freq_data->period_ticks, line_buf, sizeof(line_buf));
        OLED_ShowStringFieldCached(OLED_FIELD_PERIOD_PAGE_TIME,
                                   40, 4, 14U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.freq_valid != 0U))
    {
        OLED_ClearArea(40, 4, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        OLED_ShowCnLine(40, 4, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }
#else
    (void)freq_data;
    OLED_ShowCnLine(0, 0, kCnLineInterval, (uint8_t)(sizeof(kCnLineInterval) / sizeof(kCnLineInterval[0])));
    OLED_ShowCnLine(0, 2, kCnLineReserved, (uint8_t)(sizeof(kCnLineReserved) / sizeof(kCnLineReserved[0])));
    OLED_ShowCnLine(0, 4, kCnLineOnlyBoard, (uint8_t)(sizeof(kCnLineOnlyBoard) / sizeof(kCnLineOnlyBoard[0])));
    OLED_ShowCnLine(0, 6, kCnLineWaitParts, (uint8_t)(sizeof(kCnLineWaitParts) / sizeof(kCnLineWaitParts[0])));
#endif
}

static void OLED_ShowDutyPage(const BSP_FreqData_t *freq_data)
{
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    char line_buf[22];
    uint8_t page_redraw;

    page_redraw = OLED_IsPageRedrawRequired();
    if (page_redraw != 0U)
    {
        OLED_ClearLine16(0);
        OLED_ClearLine16(2);
        OLED_ClearLine16(4);
        OLED_ClearLine16(6);
        OLED_ShowCnLine(0, 0, kCnLineDuty, (uint8_t)(sizeof(kCnLineDuty) / sizeof(kCnLineDuty[0])));
        OLED_ShowCnLine(0, 2, kCnLineDutyShort, (uint8_t)(sizeof(kCnLineDutyShort) / sizeof(kCnLineDutyShort[0])));
        OLED_ShowCnLine(0, 4, kCnLineTimeShort, (uint8_t)(sizeof(kCnLineTimeShort) / sizeof(kCnLineTimeShort[0])));
        OLED_ShowCnLine(0, 6, kCnLinePortShort, (uint8_t)(sizeof(kCnLinePortShort) / sizeof(kCnLinePortShort[0])));
        FUN_OLED_ShowString(40, 6, "PA0");
    }

    if (freq_data->duty_valid != 0U)
    {
        if ((page_redraw != 0U) || (s_last_oled_data.duty_valid == 0U))
        {
            OLED_ClearArea(56, 2, (uint8_t)(BSP_OLED_WIDTH - 56U), 2U);
        }
        snprintf(line_buf, sizeof(line_buf), "%3u.%1u%%",
                 (unsigned int)(freq_data->duty_x10 / 10U),
                 (unsigned int)(freq_data->duty_x10 % 10U));
        OLED_ShowStringFieldCached(OLED_FIELD_DUTY_PAGE_DUTY,
                                   56, 2, 12U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.duty_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.duty_valid != 0U))
    {
        OLED_ClearArea(56, 2, (uint8_t)(BSP_OLED_WIDTH - 56U), 2U);
        OLED_ShowCnLine(56, 2, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }

    if (freq_data->duty_valid != 0U)
    {
        if ((page_redraw != 0U) || (s_last_oled_data.duty_valid == 0U))
        {
            OLED_ClearArea(40, 4, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        }
        OLED_FormatTimeValue(freq_data->high_ticks, line_buf, sizeof(line_buf));
        OLED_ShowStringFieldCached(OLED_FIELD_DUTY_PAGE_HIGH,
                                   40, 4, 14U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.duty_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.duty_valid != 0U))
    {
        OLED_ClearArea(40, 4, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        OLED_ShowCnLine(40, 4, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }
#else
    (void)freq_data;
    OLED_ShowCnLine(0, 0, kCnLineDuty, (uint8_t)(sizeof(kCnLineDuty) / sizeof(kCnLineDuty[0])));
    OLED_ShowCnLine(0, 2, kCnLineReserved, (uint8_t)(sizeof(kCnLineReserved) / sizeof(kCnLineReserved[0])));
    OLED_ShowCnLine(0, 4, kCnLineOnlyBoard, (uint8_t)(sizeof(kCnLineOnlyBoard) / sizeof(kCnLineOnlyBoard[0])));
    OLED_ShowCnLine(0, 6, kCnLineWaitParts, (uint8_t)(sizeof(kCnLineWaitParts) / sizeof(kCnLineWaitParts[0])));
#endif
}

static void OLED_ShowStatusPage(const BSP_FreqData_t *freq_data)
{
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    char line_buf[22];
    uint8_t page_redraw;

    page_redraw = OLED_IsPageRedrawRequired();
    if (page_redraw != 0U)
    {
        OLED_ClearLine16(0);
        OLED_ClearLine16(2);
        OLED_ClearLine16(4);
        OLED_ClearLine16(6);
        OLED_ShowCnLine(0, 0, kCnLineStatus, (uint8_t)(sizeof(kCnLineStatus) / sizeof(kCnLineStatus[0])));
        OLED_ShowCnLine(0, 2, kCnLineFreqShort, (uint8_t)(sizeof(kCnLineFreqShort) / sizeof(kCnLineFreqShort[0])));
        OLED_ShowCnLine(0, 4, kCnLineTimeShort, (uint8_t)(sizeof(kCnLineTimeShort) / sizeof(kCnLineTimeShort[0])));
        OLED_ShowCnLine(0, 6, kCnLineDutyShort, (uint8_t)(sizeof(kCnLineDutyShort) / sizeof(kCnLineDutyShort[0])));
    }

    if (freq_data->freq_valid != 0U)
    {
        if ((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U))
        {
            OLED_ClearArea(40, 2, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        }
        OLED_FormatFreqValue(freq_data->freq_hz, line_buf, sizeof(line_buf));
        OLED_ShowStringFieldCached(OLED_FIELD_STATUS_PAGE_FREQ,
                                   40, 2, 14U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.freq_valid != 0U))
    {
        OLED_ClearArea(40, 2, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        OLED_ShowCnLine(40, 2, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }

    if (freq_data->freq_valid != 0U)
    {
        if ((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U))
        {
            OLED_ClearArea(40, 4, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        }
        OLED_FormatTimeValue(freq_data->period_ticks, line_buf, sizeof(line_buf));
        OLED_ShowStringFieldCached(OLED_FIELD_STATUS_PAGE_TIME,
                                   40, 4, 14U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.freq_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.freq_valid != 0U))
    {
        OLED_ClearArea(40, 4, (uint8_t)(BSP_OLED_WIDTH - 40U), 2U);
        OLED_ShowCnLine(40, 4, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }

    if (freq_data->duty_valid != 0U)
    {
        if ((page_redraw != 0U) || (s_last_oled_data.duty_valid == 0U))
        {
            OLED_ClearArea(56, 6, (uint8_t)(BSP_OLED_WIDTH - 56U), 2U);
        }
        snprintf(line_buf, sizeof(line_buf), "%3u.%1u%%",
                 (unsigned int)(freq_data->duty_x10 / 10U),
                 (unsigned int)(freq_data->duty_x10 % 10U));
        OLED_ShowStringFieldCached(OLED_FIELD_STATUS_PAGE_DUTY,
                                   56, 6, 12U, line_buf,
                                   (uint8_t)((page_redraw != 0U) || (s_last_oled_data.duty_valid == 0U)));
    }
    else if ((page_redraw != 0U) || (s_last_oled_data.duty_valid != 0U))
    {
        OLED_ClearArea(56, 6, (uint8_t)(BSP_OLED_WIDTH - 56U), 2U);
        OLED_ShowCnLine(56, 6, kCnLineWait, (uint8_t)(sizeof(kCnLineWait) / sizeof(kCnLineWait[0])));
    }
#else
    (void)freq_data;
    OLED_ShowCnLine(0, 0, kCnLineStatus, (uint8_t)(sizeof(kCnLineStatus) / sizeof(kCnLineStatus[0])));
    OLED_ShowCnLine(0, 2, kCnLineOnlyBoard, (uint8_t)(sizeof(kCnLineOnlyBoard) / sizeof(kCnLineOnlyBoard[0])));
    OLED_ShowCnLine(0, 4, kCnLineReserved, (uint8_t)(sizeof(kCnLineReserved) / sizeof(kCnLineReserved[0])));
    OLED_ShowCnLine(0, 6, kCnLineWaitParts, (uint8_t)(sizeof(kCnLineWaitParts) / sizeof(kCnLineWaitParts[0])));
#endif
}

static uint8_t OLED_ShouldRefresh(const BSP_FreqData_t *freq_data)
{
    uint32_t time_delta_ticks;

    if ((s_oled_force_refresh != 0U) || (s_last_oled_page != s_oled_page))
    {
        return 1U;
    }

    time_delta_ticks = Capture_NsToTicksCeil(BSP_CAPTURE_OLED_DELTA_NS);
    if (time_delta_ticks == 0UL)
    {
        time_delta_ticks = 1UL;
    }

    if ((freq_data->freq_valid != s_last_oled_data.freq_valid) ||
        (freq_data->duty_valid != s_last_oled_data.duty_valid))
    {
        return 1U;
    }

    if ((freq_data->freq_valid != 0U) &&
        ((ABS_DiffU32(freq_data->freq_hz, s_last_oled_data.freq_hz) >= 2UL) ||
         (ABS_DiffU32(freq_data->period_ticks, s_last_oled_data.period_ticks) >= time_delta_ticks)))
    {
        return 1U;
    }

    if ((freq_data->duty_valid != 0U) &&
        ((ABS_DiffU32(freq_data->high_ticks, s_last_oled_data.high_ticks) >= time_delta_ticks) ||
         (ABS_DiffU32((uint32_t)freq_data->duty_x10, (uint32_t)s_last_oled_data.duty_x10) >= 1UL)))
    {
        return 1U;
    }

    return 0U;
}

static void OLED_ShowCurrentPage(const BSP_FreqData_t *freq_data)
{
    BSP_FreqData_t data_snapshot;
    const BSP_FreqData_t *page_data;

    if (s_oled_ready == 0U)
    {
        return;
    }

    page_data = freq_data;
    if (page_data == NULL)
    {
        data_snapshot = FUN_TIM2_GetFreqData();
        page_data = &data_snapshot;
    }

    switch (s_oled_page)
    {
    case OLED_PAGE_FREQ:
        OLED_ShowFreqPage(page_data);
        break;

    case OLED_PAGE_PERIOD:
        OLED_ShowPeriodPage(page_data);
        break;

    case OLED_PAGE_DUTY:
        OLED_ShowDutyPage(page_data);
        break;

    case OLED_PAGE_STATUS:
    default:
        OLED_ShowStatusPage(page_data);
        break;
    }

    s_last_oled_data = *page_data;
    s_last_oled_page = s_oled_page;
    s_oled_force_refresh = 0U;
}

static void OLED_RequestNextPage(void)
{
    s_oled_page = (OledPage_t)((s_oled_page + 1U) % OLED_PAGE_MAX);
    s_oled_force_refresh = 1U;

    __disable_irq();
    s_page_change_pending = 1U;
    __enable_irq();

    FUN_UART_Printf("OLED PAGE:%u\r\n", (unsigned int)(s_oled_page + 1U));
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    s_last_oled_tick_ms = HAL_GetTick();
#endif
}

static void OLED_CommitPageChange(void)
{
    uint8_t pending;

    __disable_irq();
    pending = s_page_change_pending;
    s_page_change_pending = 0U;
    __enable_irq();

    if (pending == 0U)
    {
        return;
    }

    OLED_ShowCurrentPage(NULL);
}

void FUN_MinimalSystemInit(void)
{
    huart1.Init.BaudRate = BSP_UART_BAUDRATE;
    if (HAL_UART_Init(&huart1) != HAL_OK)
    {
        Error_Handler();
    }

    FUN_LED_Off();
#if (BSP_HW_HAS_KEY != 0U)
    KEY_GPIO_Config();
#endif

    FUN_UART_Printf("\r\n=== DIGITAL FREQUENCY COUNTER ===\r\n");
    FUN_UART_Printf("Clock: 72MHz, HAL, HSE=8MHz\r\n");
    FUN_UART_Printf("Current HW: MCU + OLED + PA0 single input\r\n");
    FUN_UART_Printf("OLED: PB6/PB7, UART: PA9/PA10, LED: PC13\r\n");
    FUN_UART_Printf("Other IO: PA1 PB12\r\n");

    FUN_OLED_Init();
    if (s_oled_ready != 0U)
    {
        FUN_UART_Printf("OLED: OK (0x3C)\r\n");
        OLED_ShowBootScreen();
        HAL_Delay(1200);
        FUN_OLED_Clear();
    }
    else
    {
        FUN_UART_Printf("OLED: FAIL, check VCC/GND/SCL/SDA/address\r\n");
    }

#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    FUN_TIM2_CaptureStart();
#else
    MeasureReservedGPIO_Config();
    FUN_UART_Printf("Measure HW: not fitted, PA0/PA1 held for future use\r\n");
#endif

    s_last_led_tick_ms = HAL_GetTick();
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    s_last_oled_tick_ms = HAL_GetTick();
#endif
    s_last_uart_tick_ms = HAL_GetTick();
#if (BSP_HW_HAS_KEY == 0U)
    s_last_page_tick_ms = HAL_GetTick();
#endif
    s_oled_page = OLED_PAGE_FREQ;
    s_last_oled_page = OLED_PAGE_MAX;
    s_page_change_pending = 0U;
    memset(&s_last_oled_data, 0, sizeof(s_last_oled_data));
    s_oled_force_refresh = 1U;

#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    FUN_UART_Printf("TIM2 DMA capture: PA0 single input freq+duty started (%luHz counter)\r\n",
                    (unsigned long)BSP_TIM2_COUNTER_CLK_HZ);
#endif

#if (BSP_HW_HAS_KEY != 0U)
    FUN_UART_Printf("OLED page switch: PB12 key (state-machine debounce)\r\n");
#else
    FUN_UART_Printf("OLED page switch: auto every %lu ms\r\n",
                    (unsigned long)BSP_OLED_PAGE_INTERVAL_MS);
#endif
    OLED_ShowCurrentPage(NULL);
}

void FUN_MinimalSystemLoop(void)
{
    uint32_t now_ms;
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    BSP_FreqData_t freq_data;
#endif

    now_ms = HAL_GetTick();
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    TIM2_DMA_Process();
    TIM2_DataTimeoutCheck();
#endif

#if (BSP_HW_HAS_KEY != 0U)
    KEY_StateMachineUpdate(now_ms);

    if (KEY_FetchPressedEvent() != 0U)
    {
        OLED_RequestNextPage();
    }
#else
    if ((now_ms - s_last_page_tick_ms) >= BSP_OLED_PAGE_INTERVAL_MS)
    {
        s_last_page_tick_ms = now_ms;
        OLED_RequestNextPage();
    }
#endif

    if ((now_ms - s_last_led_tick_ms) >= 500UL)
    {
        s_last_led_tick_ms = now_ms;
        FUN_LED_Toggle();
    }

#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
    if (s_page_change_pending != 0U)
    {
        s_last_oled_tick_ms = now_ms;
        OLED_CommitPageChange();
    }
    else if ((now_ms - s_last_oled_tick_ms) >= BSP_OLED_REFRESH_MS)
    {
        s_last_oled_tick_ms = now_ms;
        freq_data = FUN_TIM2_GetFreqData();
        if (OLED_ShouldRefresh(&freq_data) != 0U)
        {
            OLED_ShowCurrentPage(&freq_data);
        }
    }
#endif

    if ((now_ms - s_last_uart_tick_ms) >= 1000UL)
    {
        s_last_uart_tick_ms = now_ms;
#if (BSP_HW_HAS_MEASURE_FRONTEND != 0U)
        freq_data = FUN_TIM2_GetFreqData();
        if (freq_data.freq_valid != 0U)
        {
            FUN_UART_Printf("FREQ=%luHz",
                            (unsigned long)freq_data.freq_hz);
        }
        else
        {
            FUN_UART_Printf("FREQ=NO_SIGNAL");
        }

        if (freq_data.duty_valid != 0U)
        {
            FUN_UART_Printf(", DUTY=%u.%u%%\r\n",
                            (unsigned int)(freq_data.duty_x10 / 10U),
                            (unsigned int)(freq_data.duty_x10 % 10U));
        }
        else
        {
            FUN_UART_Printf(", DUTY=WAIT_PA0\r\n");
        }
#else
        FUN_UART_Printf("OLED standby: measurement hardware not fitted yet\r\n");
#endif
    }
}

void FUN_DMA1_Channel5_IRQHandler(void)
{
    uint32_t isr = DMA1->ISR;

    if ((isr & DMA_ISR_TEIF5) != 0U)
    {
        DMA1->IFCR = DMA_IFCR_CTEIF5;
        DMA1_Channel5->CCR &= ~DMA_CCR_EN;
        DMA1_Channel5->CNDTR = BSP_TIM2_DMA_DEPTH;
        DMA1_Channel5->CCR |= DMA_CCR_EN;
    }

    DMA1->IFCR = DMA_IFCR_CHTIF5 | DMA_IFCR_CTCIF5;
}

void FUN_DMA1_Channel7_IRQHandler(void)
{
    uint32_t isr = DMA1->ISR;

    if ((isr & DMA_ISR_TEIF7) != 0U)
    {
        DMA1->IFCR = DMA_IFCR_CTEIF7;
        DMA1_Channel7->CCR &= ~DMA_CCR_EN;
        DMA1_Channel7->CNDTR = BSP_TIM2_DMA_DEPTH;
        DMA1_Channel7->CCR |= DMA_CCR_EN;
    }

    DMA1->IFCR = DMA_IFCR_CHTIF7 | DMA_IFCR_CTCIF7;
}

void HAL_TIM_IC_CaptureCallback(TIM_HandleTypeDef *htim)
{
    (void)htim;
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
    if ((htim != NULL) && (htim->Instance == TIM2))
    {
        s_capture_ctx.overflow_count++;
    }
}
