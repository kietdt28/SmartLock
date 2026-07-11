#pragma once

#include "sl_types.h"          // sl_event_t, sl_event_id_t
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/timers.h"
#include "freertos/queue.h"
#include "esp_err.h"


/* ================================================================
 * CẤU HÌNH GPIO
 * ================================================================ */
#define SL_PIR_GPIO     GPIO_NUM_2    // HC-SR501 OUT (input-only pin ESP32)
#define SL_DOOR_GPIO    GPIO_NUM_45     // Reed switch door sensor (input-only)
#define SL_BUZZER_GPIO  GPIO_NUM_6     // Buzzer active
#define SL_LED_GPIO     GPIO_NUM_NC    // LED trạng thái đơn
#define SL_RELAY_GPIO   GPIO_NUM_54     // Relay khoá cơ

/*
 *   NO (Normally Open): UNLOCK_LEVEL=1, LOCK_LEVEL=0
 *   NC (Normally Closed):         UNLOCK_LEVEL=0, LOCK_LEVEL=1
 */
#define SL_RELAY_UNLOCK_LEVEL   1
#define SL_RELAY_LOCK_LEVEL     0

/* ================================================================
 * TIMEOUT SETTINGS
 * ================================================================ */
#define SL_PIR_ACTIVE_TIMEOUT_MS    30000   // 30s không tương tác → SLEEP
#define SL_DOOR_ALARM_TIMEOUT_MS      60000   
#define SL_BUZZER_BEEP_KEY_MS         80      // bíp phím: 80ms
#define SL_BUZZER_BEEP_ERR_MS         150     // bíp lỗi: 150ms
#define SL_BUZZER_BEEP_ALARM_MS       300    // bíp lỗi: 150ms
#define SL_LED_BLINK_SLOW_MS          500     // nhấp nháy chậm: 500ms
#define SL_LED_BLINK_FAST_MS          150     // nhấp nháy nhanh: 150ms

/* ================================================================
 * POWER STATE
 * ================================================================ */
typedef enum {
    POWER_SLEEP  = 0,   // không có người, sensor giảm hoạt động
    POWER_ACTIVE = 1,   // có người, sensor full hoạt động
} sl_power_state_t;

/* ================================================================
 * DOOR STATE
 * ================================================================ */
typedef enum {
    DOOR_CLOSED  = 0,
    DOOR_OPEN    = 1,
    DOOR_UNKNOWN = 2,   // chưa đọc hoặc không có cảm biến
} sl_door_state_t;

/* ================================================================
 * BUZZER COMMAND
 * ================================================================ */
typedef enum {
    BUZZ_KEY_PRESS,     // 1 bíp 80ms  — nhấn phím bất kỳ
    BUZZ_AUTH_OK,       // 1 bíp 400ms — mở khoá thành công
    BUZZ_AUTH_FAIL,     // 3 bíp 150ms — sai credential
    BUZZ_LOCKOUT,       // còi 2s       — bị khoá do sai quá nhiều
    BUZZ_ALARM_ON,      // còi vô hạn   — tamper/cảnh báo
    BUZZ_ALARM_OFF,     // tắt còi
} sl_buzz_cmd_t;

/* ================================================================
 * LED MODE
 * ================================================================ */
typedef enum {
    LED_OFF,
    LED_ON,
    LED_BLINK_SLOW,     // 500ms period — chờ nhập credential
    LED_BLINK_FAST,     // 150ms period — lỗi / lockout
} sl_led_mode_t;

/* ================================================================
 * API — KHỞI TẠO
 * ================================================================ */
esp_err_t sl_power_init(void *hsm_queue);
void sl_power_start_tasks(void);

/* ================================================================
 * API — POWER STATE
 * ================================================================ */
sl_power_state_t sl_power_get_state(void);
void sl_power_wake(void);
void sl_power_sleep(void);
void sl_power_feed_watchdog(void);

/* Cấm/cho phép vào SLEEP. HSM bật cấm khi ở ALARM/ADMIN để màn hình và
 * trạng thái nguồn luôn nhất quán, rồi bỏ cấm khi thoát các state đó. */
void sl_power_set_sleep_inhibit(bool inhibit);

/* ================================================================
 * API — RELAY
 * ================================================================ */
void sl_relay_unlock(void);     // mở khoá + bắt đầu door alarm timer
void sl_relay_lock(void);       // khoá lại + dừng door alarm timer
bool sl_relay_is_locked(void);

/* ================================================================
 * API — DOOR SENSOR
 * ================================================================ */
sl_door_state_t sl_door_get_state(void);

/* ================================================================
 * API — BUZZER (non-blocking)
 *
 * Gửi lệnh vào queue, buzzer_task tự xử lý.
 * Trả về ngay, không block dù buzzer đang bận.
 * ================================================================ */
void sl_buzzer_cmd(sl_buzz_cmd_t cmd);

#define sl_buzz_key()        sl_buzzer_cmd(BUZZ_KEY_PRESS)
#define sl_buzz_ok()         sl_buzzer_cmd(BUZZ_AUTH_OK)
#define sl_buzz_fail()       sl_buzzer_cmd(BUZZ_AUTH_FAIL)
#define sl_buzz_lockout()    sl_buzzer_cmd(BUZZ_LOCKOUT)
#define sl_buzz_alarm_on()   sl_buzzer_cmd(BUZZ_ALARM_ON)
#define sl_buzz_alarm_off()  sl_buzzer_cmd(BUZZ_ALARM_OFF)
