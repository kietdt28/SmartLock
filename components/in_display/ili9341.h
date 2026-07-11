#pragma once
#include "driver/spi_master.h"
#include "driver/gpio.h"

 
void ili9341_set_spi(spi_device_handle_t handle, gpio_num_t dc_pin);

 
void ili9341_init(gpio_num_t rst_pin, gpio_num_t bl_pin);

 
void ili9341_flush(uint16_t x1, uint16_t y1,
                   uint16_t x2, uint16_t y2,
                   const void *color_data, uint32_t pixel_count);