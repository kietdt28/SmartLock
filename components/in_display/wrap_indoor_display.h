#pragma once

#include "lvgl.h"
#include "esp_lcd_touch.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ── Config màn hình ──────────────────────────── */
#define INDOOR_LCD_W        240
#define INDOOR_LCD_H        320
#define INDOOR_BUF_LINES    40

/* ── Pinout LCD ───────────────────────────────── */
#define INDOOR_PIN_CLK      GPIO_NUM_33
#define INDOOR_PIN_MOSI     GPIO_NUM_32
#define INDOOR_PIN_MISO     GPIO_NUM_46
#define INDOOR_PIN_LCD_CS   GPIO_NUM_23
#define INDOOR_PIN_DC       GPIO_NUM_22
#define INDOOR_PIN_RST      GPIO_NUM_4
#define INDOOR_PIN_BL       GPIO_NUM_3
#define INDOOR_PIN_T_IRQ    GPIO_NUM_NC

#define INDOOR_PIN_T_CS     GPIO_NUM_47


#define INDOOR_TOUCH_X_MIN  300
#define INDOOR_TOUCH_X_MAX  3666
#define INDOOR_TOUCH_Y_MIN  359
#define INDOOR_TOUCH_Y_MAX  3558


void indoor_display_init(void);
void indoor_display_lvgl_setup(void);
void indoor_display_ui_create(void);
void indoor_display_set_lock_state(bool locked);
void lvgl_demo_create(void);
void indoor_display_set_backlight(bool on);

#ifdef __cplusplus
}
#endif