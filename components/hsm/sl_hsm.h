#pragma once

#include "sl_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ================================================================
 * TRẠNG THÁI HSM
 * ================================================================ */
typedef enum {
    ST_LOCKED = 0,   // đang khoá, chờ xác thực
    ST_UNLOCKED,     // đã mở khoá
    ST_LOCKOUT,      // khoá tạm do sai quá nhiều
    ST_ADMIN,        // đang quản trị / enroll
    ST_ALARM,        // báo động (tamper / cửa mở quá lâu)
} sl_hsm_state_t;

/* ================================================================
 * CHẾ ĐỘ CỬA — quyết định có tự khoá lại hay không
 * ================================================================ */
typedef enum {
    DOOR_MODE_AUTO = 0,   // bình thường: tự khoá sau auto_lock_timeout_sec
    DOOR_MODE_HOLD = 1,   // khách: giữ mở, không tự khoá
} sl_door_mode_t;


esp_err_t sl_hsm_init(QueueHandle_t evt_queue);
void      sl_hsm_start_task(void);


sl_hsm_state_t sl_hsm_get_state(void);
sl_door_mode_t sl_hsm_get_door_mode(void);
void sl_hsm_set_door_mode(sl_door_mode_t mode);
void sl_hsm_request_unlock(void);
void sl_hsm_request_lock(void);
void sl_hsm_enter_admin(void);
void sl_hsm_exit_admin(void);

void sl_display_show_locked(bool locked);
void sl_display_show_granted(const char *name);
void sl_display_show_fail(auth_method_t method);
void sl_display_show_lockout(uint32_t until_ts);
void sl_display_show_admin(bool on);
void sl_display_show_alarm(bool on);
void sl_display_show_pin(const char *masked);   // PIN đang nhập, vd "**__"
void sl_display_set_power(bool on);             // bật/tắt màn hình (ngủ/thức)
void sl_display_show_countdown(uint16_t secs_left);   // đếm ngược tới lúc tự khóa
void sl_display_show_wait_close(void);          // hết giờ nhưng cửa còn mở: chờ đóng để khóa
void     sl_hsm_set_autolock_secs(uint16_t secs);
uint16_t sl_hsm_get_autolock_secs(void);
bool sl_hsm_get_screen_state(void);

#ifdef __cplusplus
}
#endif