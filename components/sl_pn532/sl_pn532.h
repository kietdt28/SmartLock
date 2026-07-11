#pragma once

#include "sl_types.h"
#include "driver/i2c_master.h"
#include "pn532.h"
#include "pn532_driver.h"
#include "pn532_driver_i2c.h"
#include "sl_bus.h"

/* ===== CẤU HÌNH PIN===== */
#define SL_PN532_RST        GPIO_NUM_21
#define SL_PN532_IRQ        GPIO_NUM_20 //dung chung buss nen SDA va SCL duoc cau hinh o buss
#define SL_PN532_I2C_PORT   SL_I2C_PORT       // PHẢI trùng SL_I2C_PORT trong sl_bus.h

/* ===== TIMEOUT (ms) ===== */
#define SL_PN532_TIMEOUT_CARD_MS    3000
#define SL_PN532_TIMEOUT_ENROLL_MS  10000

/* ===== STRUCT KẾT QUẢ ĐỌC THẺ ===== */
typedef struct {
    uint8_t uid[7];
    uint8_t uid_len;
} sl_card_t;

/* ===== MÃ LỖI ===== */
typedef enum {
    SL_PN532_OK             = 0,
    SL_PN532_ERR_INIT,
    SL_PN532_ERR_NO_CARD,
    SL_PN532_ERR_READ,
    SL_PN532_ERR_DUPLICATE,
    SL_PN532_ERR_NOT_INIT,
} sl_pn532_err_t;


sl_pn532_err_t sl_pn532_init(void);
sl_pn532_err_t sl_pn532_init_with_bus(i2c_master_bus_handle_t bus);
void sl_pn532_deinit(void);


sl_pn532_err_t sl_pn532_read_card(sl_card_t *out, uint32_t timeout_ms);
sl_pn532_err_t sl_pn532_auth_card(sl_user_t *out_user, uint32_t timeout_ms);
sl_pn532_err_t sl_pn532_enroll_card(uint8_t user_id, uint32_t timeout_ms);
sl_err_t sl_pn532_remove_card(uint8_t user_id);
void sl_pn532_uid_to_str(const uint8_t *uid, uint8_t uid_len, char *out_str);
