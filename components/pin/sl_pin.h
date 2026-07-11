#pragma once
#include "sl_types.h"
#include "mpr121.h"             
#include "driver/i2c_master.h"
#include "driver/gpio.h"
#include "mbedtls/private/sha256.h"

/* ================================================================
 * CẤU HÌNH PIN — chỉnh theo mạch
 * ================================================================ */
#define SL_PIN_I2C_PORT     SL_I2C_PORT       // dùng chung bus với PN532
#define SL_PIN_MPR121_ADDR  0x5A            // ADDR pin nối GND
#define SL_PIN_IRQ_GPIO     GPIO_NUM_5     // IRQ pin (input only trên ESP32)

/* ================================================================
 * CẤU HÌNH PIN CODE
 * ================================================================ */
#define PIN_MAX_FAIL        5     

// 3,6,9.#
// 2,5,8,0
// 1,4,7,*          

// static const char SL_KEYMAP[12] = {
//     '1', '2', '3',   
//     '4', '5', '6',   
//     '7', '8', '9',   
//     '*', '0', '#'  
// }; 
static const char SL_KEYMAP[12] = {
    '3', '6', '9',   
    '#', '2', '5',   
    '8', '0', '1',   
    '4', '7', '*'  
};



/* ================================================================
 * TRẠNG THÁI NHẬP PIN
 * ================================================================ */
typedef enum {
    PIN_STATE_IDLE      = 0,    // chưa bắt đầu nhập
    PIN_STATE_ENTERING,         // đang nhập (0 < len < PIN_LENGTH)
    PIN_STATE_READY,            // đủ PIN_LENGTH số → sẵn sàng xác thực
    PIN_STATE_LOCKED_OUT,       // sai quá nhiều lần → khoá tạm
} pin_input_state_t;

/* ================================================================
 * KẾT QUẢ XÁC THỰC
 * ================================================================ */
typedef enum {
    PIN_AUTH_OK         = 0,    // đúng → trả về user
    PIN_AUTH_WRONG,             // sai PIN
    PIN_AUTH_LOCKED_OUT,        // đang bị khoá
    PIN_AUTH_INCOMPLETE,        // chưa nhập đủ số
} pin_auth_result_t;

/* ================================================================
 * MÃ LỖI MODULE
 * ================================================================ */
typedef enum {
    SL_PIN_OK           = 0,
    SL_PIN_ERR_INIT,            // init MPR121 thất bại
    SL_PIN_ERR_READ,            // đọc trạng thái thất bại
    SL_PIN_ERR_NOT_INIT,
} sl_pin_err_t;


sl_pin_err_t sl_pin_init(i2c_master_bus_handle_t bus_handle);
void sl_pin_deinit(void);

sl_pin_err_t sl_pin_poll(void);
pin_input_state_t sl_pin_get_state(void);
void sl_pin_get_display_str(char *out_str);
uint8_t sl_pin_get_length(void);
void sl_pin_reset(void);
bool sl_pin_consume_key_event(void);
pin_auth_result_t sl_pin_auth(sl_user_t *out_user);
sl_err_t sl_pin_enroll(uint8_t user_id, uint32_t timeout_ms);
sl_err_t sl_pin_remove(uint8_t user_id);
void sl_pin_hash(const char *pin_str, uint8_t *out_hash);
void sl_pin_dump_touch_status(void);