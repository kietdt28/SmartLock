#include "wrap_indoor_display.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "sl_hsm.h"
#include "ili9341.h"
#include "sl_xpt2046.h"
#include "lvgl.h"
#include "sl_power.h"

// #define LV_COLOR_16_SWAP 1
static const char *TAG = "WRAP_INDOOR_DISP";

/* ── Internal state ───────────────────────────── */
static esp_lcd_touch_handle_t  s_touch      = NULL;
// static lv_obj_t               *s_status_lbl = NULL;

void indoor_display_init(void)
{
    /* 1. GPIO output: DC, RST, BL */
    gpio_config_t gc = {
        .pin_bit_mask = (1ULL << INDOOR_PIN_DC)
                      | (1ULL << INDOOR_PIN_RST)
                      | (1ULL << INDOOR_PIN_BL),
        .mode         = GPIO_MODE_OUTPUT,
    };
    gpio_config(&gc);

    /* 2. SPI2 bus — MISO=GPIO13 cho touch đọc về  */
    spi_bus_config_t bc = {
        .mosi_io_num   = INDOOR_PIN_MOSI,
        .miso_io_num   = INDOOR_PIN_MISO,
        .sclk_io_num   = INDOOR_PIN_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = INDOOR_LCD_W * INDOOR_BUF_LINES * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bc, SPI_DMA_CH_AUTO));

    /* 3. LCD device: 20 MHz, CS=GPIO7 */
    spi_device_handle_t spi_lcd;
    spi_device_interface_config_t lcd_cfg = {
        .clock_speed_hz = 20 * 1000 * 1000,
        .mode           = 0,
        .spics_io_num   = INDOOR_PIN_LCD_CS,
        .queue_size     = 7,
    };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &lcd_cfg, &spi_lcd));

    /* 4. ILI9341 init — MADCTL=0x80: landscape, RGB */
    ili9341_set_spi(spi_lcd, INDOOR_PIN_DC);
    ili9341_init(INDOOR_PIN_RST, INDOOR_PIN_BL);

    /* 5. XPT2046 init */
    xpt2046_init(SPI2_HOST, INDOOR_PIN_T_CS,
                 INDOOR_LCD_W, INDOOR_LCD_H, &s_touch);

    ESP_LOGI(TAG, "HW init OK — LCD %dx%d, T_IRQ=GPIO%d",
             INDOOR_LCD_W, INDOOR_LCD_H, INDOOR_PIN_T_IRQ);
}


static void _flush_cb(lv_disp_drv_t *drv,
                      const lv_area_t *area,
                      lv_color_t *color_map)
{
    uint32_t px = (uint32_t)(area->x2 - area->x1 + 1)
                * (uint32_t)(area->y2 - area->y1 + 1);
    ili9341_flush(area->x1, area->y1,
                  area->x2, area->y2,
                  color_map, px);
    lv_disp_flush_ready(drv);
}

static void _touch_cb(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    /* T_IRQ vẫn LOW → đang chạm, đọc tọa độ */
    uint16_t x, y;
    if (xpt2046_read_pixel(s_touch, &x, &y)) {
        data->point.x = (lv_coord_t)x;
        data->point.y = (lv_coord_t)y;
        data->state   = LV_INDEV_STATE_PR;
        ESP_LOGI(TAG, "DA doc diem %dx%d",
             x, y);
        
        if(!sl_hsm_get_screen_state()){
            sl_power_wake();
        }
    } else {
        /* Đọc SPI nhưng không có điểm hợp lệ
         * (nhiễu hoặc pressure dưới ngưỡng)   */
        data->state = LV_INDEV_STATE_REL;
    }
}

void indoor_display_lvgl_setup(void)
{
    static lv_disp_draw_buf_t draw_buf;
    size_t buf_sz = INDOOR_LCD_W * INDOOR_BUF_LINES * sizeof(lv_color_t);

    lv_color_t *buf1 = heap_caps_malloc(buf_sz, MALLOC_CAP_DMA);
    lv_color_t *buf2 = heap_caps_malloc(buf_sz, MALLOC_CAP_DMA);
    configASSERT(buf1 != NULL && buf2 != NULL);
    lv_disp_draw_buf_init(&draw_buf, buf1, buf2,
                          INDOOR_LCD_W * INDOOR_BUF_LINES);

    static lv_disp_drv_t disp_drv;
    lv_disp_drv_init(&disp_drv);
    disp_drv.hor_res  = INDOOR_LCD_W;
    disp_drv.ver_res  = INDOOR_LCD_H;
    disp_drv.flush_cb = _flush_cb;
    disp_drv.draw_buf = &draw_buf;
    lv_disp_drv_register(&disp_drv);

    static lv_indev_drv_t indev_drv;
    lv_indev_drv_init(&indev_drv);
    indev_drv.type    = LV_INDEV_TYPE_POINTER;
    indev_drv.read_cb = _touch_cb;
    lv_indev_drv_register(&indev_drv);

    ESP_LOGI(TAG, "LVGL setup OK (buf=%d B × 2)", (int)buf_sz);
}


void indoor_display_set_backlight(bool on)
{
    gpio_set_level(INDOOR_PIN_BL, on ? 1 : 0);
    
}
