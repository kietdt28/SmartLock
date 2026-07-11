#pragma once

#include "sl_types.h"
#include "as608.h"              // LibDriver AS608
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

/* ================================================================
 * CẤU HÌNH UART
 * ================================================================ */
#define AS608_UART_PORT         UART_NUM_1
#define AS608_UART_TX_PIN       48
#define AS608_UART_RX_PIN       53
#define AS608_UART_BAUD         57600       // mặc định AS608
#define AS608_BUF_SIZE          1024        // UART ring buffer

/* Địa chỉ chip mặc định của AS608 */
#define AS608_CHIP_ADDR         0xFFFFFFFF

/* ================================================================
 * CẤU HÌNH ENROLL
 * ================================================================ */
#define AS608_ENROLL_RETRY_MAX  5           // thử tối đa 5 lần/lần chụp
#define AS608_ENROLL_DELAY_MS   1500         // đợi giữa 2 lần chụp
#define AS608_START_PAGE        0           // slot bắt đầu tìm slot trống
#define AS608_MAX_PAGE          127         // tổng số slot trong chip

/* ----------------------------------------------------------------
 * MỐC THỜI GIAN CHỜ NGƯỜI DÙNG TRONG LÚC ENROLL
 * ---------------------------------------------------------------- */
#define AS608_WAIT_PRESENT_MS   5000       // chờ người dùng đặt ngón tay
#define AS608_WAIT_REMOVE_MS    5000       // chờ người dùng nhấc ngón tay
#define AS608_SETTLE_MS           400       // chờ ngón áp đều trước khi chụp
#define AS608_LIFT_GRACE_MS       600       // cho kịp đọc lệnh "nhấc tay"
#define AS608_REPLACE_GUARD_MS    400       // tránh bắt lại ảnh dư ngay sau nhấc

/* ================================================================
 * MÃ LỖI WRAPPER
 * ================================================================ */
typedef enum {
    SL_FP_OK            = 0,
    SL_FP_ERR_INIT,             // init UART/chip thất bại
    SL_FP_ERR_NO_FINGER,        // không có ngón tay
    SL_FP_ERR_IMAGE,            // ảnh kém (khô/ướt/bẩn/ít đặc trưng)
    SL_FP_ERR_NO_MATCH,         // không khớp ai trong DB chip
    SL_FP_ERR_NOT_FOUND,        // user không tồn tại trong userDB
    SL_FP_ERR_DUPLICATE,        // slot vân tay đã đăng ký cho người khác
    SL_FP_ERR_CHIP,             // lỗi từ chip AS608
    SL_FP_ERR_DB,               // lỗi userDB NVS
    SL_FP_ERR_NOT_INIT,         // chưa gọi sl_fp_init()
    SL_FP_ERR_LIB_FULL,         // bộ nhớ chip đầy
    SL_FP_ERR_TIMEOUT,
    SL_FP_ERR_FP_FULL,
} sl_fp_err_t;

/* ================================================================
 * BÁO TIẾN TRÌNH ENROLL LÊN GIAO DIỆN
 * ================================================================ */
typedef enum {
    SL_FP_EV_PLACE_1 = 0,   // yêu cầu đặt ngón tay lần 1
    SL_FP_EV_OK_1,          // đã lấy mẫu lần 1
    SL_FP_EV_LIFT,          // yêu cầu nhấc ngón tay ra
    SL_FP_EV_PLACE_2,       // yêu cầu đặt lại ngón tay lần 2
    SL_FP_EV_OK_2,          // đã lấy mẫu lần 2
} sl_fp_event_t;

typedef void (*sl_fp_progress_cb_t)(sl_fp_event_t ev, void *ctx);

void sl_fp_set_progress_cb(sl_fp_progress_cb_t cb, void *ctx);


sl_fp_err_t sl_fp_init(void);
void sl_fp_deinit(void);


sl_fp_err_t sl_fp_auth(sl_user_t *out_user);
sl_fp_err_t sl_fp_enroll(uint8_t user_id, uint16_t *out_slot);
sl_fp_err_t sl_fp_delete(uint8_t user_id);
sl_fp_err_t sl_fp_delete_all(void);
sl_fp_err_t sl_fp_delete_one(uint8_t user_id, uint8_t slot);
sl_fp_err_t sl_fp_get_count(uint16_t *out_count);
sl_fp_err_t sl_fp_find_free_slot(uint16_t *out_slot);