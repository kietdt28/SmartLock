#include "ili9341.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "ILI9341";
static spi_device_handle_t s_spi;
static gpio_num_t           s_dc;

void ili9341_set_spi(spi_device_handle_t handle, gpio_num_t dc_pin)
{
    s_spi = handle;
    s_dc  = dc_pin;
}

static void cmd(uint8_t c)
{
    gpio_set_level(s_dc, 0);
    spi_transaction_t t = { .length = 8, .tx_buffer = &c };
    spi_device_polling_transmit(s_spi, &t);
}

static void data(const uint8_t *d, size_t len)
{
    if (!len) return;
    gpio_set_level(s_dc, 1);
    spi_transaction_t t = { .length = len * 8, .tx_buffer = d };
    spi_device_polling_transmit(s_spi, &t);
}

static void u8(uint8_t v) { data(&v, 1); }

void ili9341_init(gpio_num_t rst_pin, gpio_num_t bl_pin)
{
    gpio_set_level(rst_pin, 0); vTaskDelay(pdMS_TO_TICKS(100));
    gpio_set_level(rst_pin, 1); vTaskDelay(pdMS_TO_TICKS(120));
    gpio_set_level(bl_pin,  1);

    cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150));

    cmd(0xCB); { uint8_t d[]={0x39,0x2C,0x00,0x34,0x02}; data(d,5); }
    cmd(0xCF); { uint8_t d[]={0x00,0xC1,0x30}; data(d,3); }
    cmd(0xE8); { uint8_t d[]={0x85,0x00,0x78}; data(d,3); }
    cmd(0xEA); { uint8_t d[]={0x00,0x00}; data(d,2); }
    cmd(0xED); { uint8_t d[]={0x64,0x03,0x12,0x81}; data(d,4); }
    cmd(0xF7); u8(0x20);
    cmd(0xC0); u8(0x23);
    cmd(0xC1); u8(0x10);
    cmd(0xC5); { uint8_t d[]={0x3E,0x28}; data(d,2); }
    cmd(0xC7); u8(0x86);
    // cmd(0x36); u8(0x80);   /* MADCTL — landscape, MY=1, RGB */
    cmd(0x36); u8(0x20);   /* MADCTL — landscape, MY=1, RGB */

    cmd(0x3A); u8(0x55);   /* COLMOD: 16-bit RGB565 */
    cmd(0xB1); { uint8_t d[]={0x00,0x18}; data(d,2); }
    cmd(0xB6); { uint8_t d[]={0x08,0x82,0x27}; data(d,3); }
    cmd(0xF2); u8(0x00);
    cmd(0x26); u8(0x01);
    cmd(0xE0); { uint8_t d[]={0x0F,0x31,0x2B,0x0C,0x0E,0x08,0x4E,0xF1,
                              0x37,0x07,0x10,0x03,0x0E,0x09,0x00}; data(d,15); }
    cmd(0xE1); { uint8_t d[]={0x00,0x0E,0x14,0x03,0x11,0x07,0x31,0xC1,
                              0x48,0x08,0x0F,0x0C,0x31,0x36,0x0F}; data(d,15); }
    cmd(0x11); vTaskDelay(pdMS_TO_TICKS(120));
    cmd(0x29);
    ESP_LOGI(TAG, "init OK (MADCTL=0x80, 320x240 landscape)");
}

void ili9341_flush(uint16_t x1, uint16_t y1,
                   uint16_t x2, uint16_t y2,
                   const void *color_data, uint32_t pixel_count)
{
    uint8_t ca[] = { x1>>8, x1&0xFF, x2>>8, x2&0xFF };
    uint8_t pa[] = { y1>>8, y1&0xFF, y2>>8, y2&0xFF };
    cmd(0x2A); data(ca, 4);
    cmd(0x2B); data(pa, 4);
    cmd(0x2C);

    gpio_set_level(s_dc, 1);
    spi_transaction_t t = {
        .length    = pixel_count * 16,
        .tx_buffer = color_data,
    };
    spi_device_polling_transmit(s_spi, &t);
}