#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Calibration raw ADC — chỉnh lại sau khi đo thực tế */
#define TOUCH_CAL_X_MIN   300
#define TOUCH_CAL_X_MAX   3666
#define TOUCH_CAL_Y_MIN   359
#define TOUCH_CAL_Y_MAX   3558


void xpt2046_init(spi_host_device_t spi_host,
                  int cs_pin,
                  uint16_t lcd_w, uint16_t lcd_h,
                  esp_lcd_touch_handle_t *out);
                  
bool xpt2046_read_pixel(esp_lcd_touch_handle_t handle,
                        uint16_t *out_x, uint16_t *out_y);

#ifdef __cplusplus
}
#endif