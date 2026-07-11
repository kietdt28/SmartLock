#include "sl_xpt2046.h"
#include "esp_lcd_touch_xpt2046.h"
#include "esp_log.h"


static const char *TAG = "XPT2046";
static uint16_t s_lcd_w, s_lcd_h;

 
static int32_t map_clamp(int32_t v,
                          int32_t in_min, int32_t in_max,
                          int32_t out_max)
{
    if (v <= in_min) return 0;
    if (v >= in_max) return out_max;
    return (v - in_min) * out_max / (in_max - in_min);
}

void xpt2046_init(spi_host_device_t spi_host,
                  int cs_pin,
                  uint16_t lcd_w, uint16_t lcd_h,
                  esp_lcd_touch_handle_t *out)
{
    s_lcd_w = lcd_w;
    s_lcd_h = lcd_h;

 
    esp_lcd_panel_io_handle_t touch_io;
    esp_lcd_panel_io_spi_config_t io_cfg =
        ESP_LCD_TOUCH_IO_SPI_XPT2046_CONFIG(cs_pin);
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(spi_host, &io_cfg, &touch_io));

    /* Touch config:
     * x_max=4095, y_max=4095 → CONVERT=n → driver trả raw ADC*/
    esp_lcd_touch_config_t touch_cfg = {
        .x_max        = 4095,
        .y_max        = 4095,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = GPIO_NUM_NC,
        .flags = {
            .swap_xy  = 0,
            .mirror_x = 1,
            .mirror_y = 0,
        },
    };

    ESP_ERROR_CHECK(esp_lcd_touch_new_spi_xpt2046(touch_io, &touch_cfg, out));
    ESP_LOGI(TAG, "init OK (swap_xy=1, CAL X:%d~%d Y:%d~%d)",
             TOUCH_CAL_X_MIN, TOUCH_CAL_X_MAX,
             TOUCH_CAL_Y_MIN, TOUCH_CAL_Y_MAX);
}

bool xpt2046_read_pixel(esp_lcd_touch_handle_t handle,
                        uint16_t *out_x, uint16_t *out_y)
{
    /* Bước 1: đọc SPI, lưu raw vào internal buffer của driver */
    esp_lcd_touch_read_data(handle);
    esp_lcd_touch_read_data(handle); 
    
    /* Bước 2: lấy raw từ buffer */
    uint16_t raw_x[1], raw_y[1], raw_z[1],x[1],y[1];
    uint8_t  cnt = 0;
    bool touched = esp_lcd_touch_get_coordinates(
                       handle, raw_x, raw_y, raw_z, &cnt, 1);
    if (!touched || cnt == 0 ) return false;
    

    /* Bước 3: map raw → pixel bằng calibration thực tế */
    *x = (uint16_t)map_clamp(raw_x[0],
                                  TOUCH_CAL_X_MIN, TOUCH_CAL_X_MAX,
                                  s_lcd_w - 1);
    *y = (uint16_t)map_clamp(raw_y[0],
                                  TOUCH_CAL_Y_MIN, TOUCH_CAL_Y_MAX,
                                  s_lcd_h - 1);

    *out_x=240-*x;
    *out_y=320-*y;
    ESP_LOGI(TAG, "z=%u  raw=%u,%u", raw_z[0], raw_x[0], raw_y[0]);
    return true;
}