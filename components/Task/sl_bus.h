/**
 * @file    sl_bus.h
 * @brief   Khai báo bus I2C dùng chung và cơ chế khoá truy cập cho các ngoại vi I2C.
 *
 * Trong hệ thống có nhiều ngoại vi cùng nằm trên một bus I2C, cụ thể là PN532
 * (đọc RFID/NFC) và MPR121 (bàn phím cảm ứng nhập PIN). Vì các ngoại vi này
 * được nhiều task truy cập, file này công bố một handle bus và một mutex dùng
 * chung, kèm hai macro tiện lợi để khoá và mở khoá bus một cách thống nhất.
 */
#pragma once

#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "esp_err.h"

/* ================================================================
 * CẤU HÌNH BUS — chỉnh theo sơ đồ nối dây thực tế của mạch
 * ================================================================ */
#define SL_I2C_PORT              I2C_NUM_1
#define SL_I2C_SDA               GPIO_NUM_7
#define SL_I2C_SCL               GPIO_NUM_8
#define SL_I2C_FREQ_HZ           100000     // 100kHz, cả PN532 lẫn MPR121 đều chạy ổn
#define SL_I2C_MUTEX_TIMEOUT_MS  100        // thời gian chờ tối đa khi giành mutex
#define CONFIG_PN532DEBUG

/* ================================================================
 * BIẾN TOÀN CỤC — khai báo extern ở đây, định nghĩa trong sl_bus.c
 * ================================================================ */
extern SemaphoreHandle_t        g_i2c_mutex;   // bảo vệ mọi giao dịch trên bus
extern i2c_master_bus_handle_t  g_i2c_bus;     // handle bus I2C master dùng chung

/* ================================================================
 * MACRO LOCK / UNLOCK
 *
 * SL_I2C_LOCK trả về true nếu giành được mutex trong thời gian cho phép, nhờ đó
 * caller có thể kiểm tra kết quả trước khi truy cập bus. SL_I2C_UNLOCK luôn trả
 * mutex về sau khi dùng xong.
 * ================================================================ */
#define SL_I2C_LOCK() \
    (xSemaphoreTake(g_i2c_mutex, pdMS_TO_TICKS(SL_I2C_MUTEX_TIMEOUT_MS)) == pdTRUE)

#define SL_I2C_UNLOCK() \
    xSemaphoreGive(g_i2c_mutex)

/* ================================================================
 * API
 * ================================================================ */

/**
 * @brief  Khởi tạo mutex và tạo I2C master bus dùng chung.
 * @param  bus  Con trỏ nhận handle bus vừa tạo, để caller dùng cho các ngoại vi.
 * @return ESP_OK nếu thành công, hoặc mã lỗi ESP nếu cấp phát thất bại.
 */
esp_err_t sl_bus_init(i2c_master_bus_handle_t *bus);

/**
 * @brief  Giải phóng bus và mutex khi không còn dùng.
 */
void sl_bus_deinit(void);

esp_err_t sl_bus_probe(uint8_t addr);