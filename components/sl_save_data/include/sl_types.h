#pragma once

#include <stdint.h>
#include <stdbool.h>

/* ================================================================
 * HẰNG SỐ KÍCH THƯỚC
 * ================================================================ */

#define SL_MAX_USERS            20      // tối đa 20 thành viên
#define SL_NAME_LEN             32      // độ dài tên: "Nguyen Van Ba\0"
#define SL_PIN_HASH_LEN         32      // SHA-256 = 32 bytes
#define SL_RFID_UID_MAX_LEN     7       // MIFARE UID 4 hoặc 7 bytes
#define SL_AUDIT_LOG_SIZE       50      // giữ 50 sự kiện gần nhất
#define PIN_LENGTH              6       // độ dài PIN (dùng chung cho sl_pin.h + sl_event_t)

/* ================================================================
 * MAGIC BYTES — nhận biết lần đầu boot hay reset bình thường
 * ================================================================ */

#define SL_MAGIC_USERDB         0xAB    // namespace "userdb"
#define SL_MAGIC_SETTINGS       0xCD    // namespace "settings"
#define SL_MAGIC_AUDITLOG       0xEF    // namespace "auditlog"
#define SL_MAGIC_SYSSTATE       0x12    // namespace "sysstate"
#define SL_DB_VERSION           1       // version schema, dùng để migrate sau

#define SL_MAX_FP_PER_USER  3
/* ================================================================
 * ENUM: ROLE người dùng
 * ================================================================ */

typedef enum {
    ROLE_ADMIN  = 0,    // Chủ nhà: thêm/xoá user, đổi cấu hình
    ROLE_MEMBER = 1,    // Thành viên: chỉ mở khoá
    ROLE_GUEST  = 2,    // Khách: có giới hạn thời gian
} sl_role_t;

/* ================================================================
 * STRUCT: 1 người dùng — sl_user_t
 * ================================================================ */

typedef struct {
    /* --- Định danh --- */
    uint8_t     id;                         // index 0..SL_MAX_USERS-1
    char        name[SL_NAME_LEN];          // tên hiển thị, UTF-8, null-terminated
    sl_role_t   role;                       // ADMIN / MEMBER / GUEST
    bool        is_active;                  // false = slot này đang trống

    /* --- Credential: Vân tay ---
     * fp_slot_id = 0xFFFF nghĩa là chưa đăng ký vân tay. */
    uint8_t     fp_slot_id[SL_MAX_FP_PER_USER];
    uint8_t     fp_count; 
    bool        has_fingerprint;

    /* --- Credential: Thẻ RFID ---
     * rfid_uid_len = 0 nghĩa là chưa đăng ký thẻ. */
    uint8_t     rfid_uid[SL_RFID_UID_MAX_LEN];
    uint8_t     rfid_uid_len;
    bool        has_rfid;

    /* --- Credential: PIN ---
     * Chỉ lưu SHA-256(PIN) = 32 bytes, không lưu PIN thô. */
    uint8_t     pin_hash[SL_PIN_HASH_LEN];
    bool        has_pin;

    /* --- Giới hạn thời gian (GUEST) — Unix timestamp giây --- */
    uint32_t    valid_from;
    uint32_t    valid_until;

    /* --- Thống kê --- */
    uint32_t    last_access_time;
    uint16_t    access_count;
    uint8_t     fail_count;

    bool        has_iris;

    uint8_t     _reserved[5];
} sl_user_t;


/* ================================================================
 * STRUCT: Cấu hình hệ thống — sl_settings_t
 * ================================================================ */

typedef struct {
    /* --- Khoá vật lý --- */
    uint8_t     auto_lock_timeout_sec;      // 0 = không tự khoá, mặc định 30
    bool        double_auth_enabled;

    /* --- Bảo mật --- */
    uint8_t     max_fail_attempts;          // mặc định 5
    uint16_t    lockout_duration_sec;       // mặc định 300 (5 phút)
    bool        alarm_on_fail;

    /* --- Cảnh báo --- */
    bool        tamper_alarm_enabled;
    bool        door_open_alarm_enabled;
    uint16_t    door_open_timeout_sec;      // mặc định 60
    uint8_t     alarm_volume;               // 0..100

    /* --- Màn hình --- */
    uint8_t     screen_brightness;          // 0..100
    uint8_t     screen_timeout_sec;

    /* --- Thời gian --- */
    int8_t      timezone_offset_hour;       // GMT+7 → 7

    /* --- Tên thiết bị --- */
    char        lock_name[32];

    /* --- Wifi --- */
    char        wifi_ssid[32];
    char        wifi_pass[64];
    bool        wifi_enabled;

    uint8_t     _reserved[16];
} sl_settings_t;

/* ================================================================
 * AUDIT LOG — mã sự kiện LƯU FLASH (format cố định). Prefix EVT_*.
 * ================================================================ */

typedef enum {
    /* Mở khoá thành công */
    EVT_UNLOCK_FP       = 0x01,
    EVT_UNLOCK_RFID     = 0x02,
    EVT_UNLOCK_PIN      = 0x03,

    /* Khoá lại */
    EVT_LOCK_MANUAL     = 0x10,
    EVT_LOCK_AUTO       = 0x11,

    /* Xác thực thất bại */
    EVT_FAIL_FP         = 0x21,
    EVT_FAIL_RFID       = 0x22,
    EVT_FAIL_PIN        = 0x23,
    EVT_FAIL_UNKNOWN    = 0x24,

    /* Bảo mật */
    EVT_LOCKOUT_START   = 0x30,
    EVT_LOCKOUT_END     = 0x31,

    /* Cảnh báo */
    EVT_TAMPER          = 0x40,
    EVT_DOOR_TIMEOUT    = 0x41,
    EVT_ALARM_ON        = 0x50,
    EVT_ALARM_OFF       = 0x51,

    /* Quản trị */
    EVT_USER_ADDED      = 0x60,
    EVT_USER_DELETED    = 0x61,
    EVT_USER_UPDATED    = 0x62,
    EVT_SETTINGS_CHG    = 0x70,

    /* Hệ thống */
    EVT_BOOT            = 0x80,
    EVT_POWER_FAIL      = 0x81,
} sl_audit_event_t;

typedef struct {
    uint32_t            timestamp;  // Unix timestamp
    sl_audit_event_t    event;
    uint8_t             user_id;    // 0xFF = không có user liên quan
    uint8_t             extra;      // fail_count, v.v.
    uint8_t             _pad;
} sl_audit_entry_t;
/* 8 bytes mỗi entry × 50 = 400 bytes */

/* ================================================================
 * STRUCT: Trạng thái hệ thống — sl_sysstate_t
 * ================================================================ */

typedef struct {
    bool        is_locked;
    uint32_t    unlocked_at;

    bool        is_locked_out;
    uint8_t     global_fail_count;
    uint32_t    lockout_until;

    bool        alarm_active;
    uint8_t     alarm_reason;           // EVT_TAMPER / EVT_DOOR_TIMEOUT...

    uint32_t    boot_count;
    uint32_t    total_unlock_count;
    uint32_t    last_boot_time;

    uint8_t     _reserved[8];
} sl_sysstate_t;

/* ================================================================
 * ENUM: Kết quả thao tác DB — dùng xuyên suốt tất cả module
 * ================================================================ */

typedef enum {
    SL_OK               = 0,
    SL_ERR_FULL,
    SL_ERR_NOT_FOUND,
    SL_ERR_DUPLICATE,
    SL_ERR_INVALID_ARG,
    SL_ERR_NOT_INIT,
    SL_ERR_NVS,
    SL_ERR_NO_ADMIN,
} sl_err_t;

/* ================================================================
EVENT RUNTIME 
 * ================================================================ */

/* Phương thức xác thực tạo ra event */
typedef enum {
    AUTH_METHOD_FP   = 0,
    AUTH_METHOD_RFID = 1,
    AUTH_METHOD_PIN  = 2,
} auth_method_t;

typedef enum {
    /* Sensor */
    SENSOR_EVT_AUTH_OK       = 0x01,
    SENSOR_EVT_AUTH_FAIL     = 0x02,
    SENSOR_EVT_LOCKOUT       = 0x03,
    SENSOR_EVT_PIN_UPDATED   = 0x10,
    SENSOR_EVT_ENROLL_DONE   = 0x20,
    SENSOR_EVT_ENROLL_FAIL   = 0x21,
    SENSOR_EVT_AUTH_IRIS_OK       = 0x022,


    /* Peripheral */
    PERIPH_EVT_PIR_DETECTED  = 0x40,
    PERIPH_EVT_SLEEP_TIMEOUT = 0x41,
    PERIPH_EVT_DOOR_OPENED   = 0x42,
    PERIPH_EVT_DOOR_CLOSED   = 0x43,
    PERIPH_EVT_DOOR_TIMEOUT  = 0x44,
    PERIPH_EVT_TAMPER        = 0x45,

    
    HSM_EVT_AUTO_LOCK        = 0x50,   // timer tự khoá hết hạn
    HSM_EVT_LOCKOUT_EXPIRE   = 0x51,   // timer lockout hết hạn
    NAV_UNLOCK_REQ           = 0x52,   // UI yêu cầu mở khoá thủ công
    NAV_LOCK_REQ             = 0x53,   // UI yêu cầu khoá ngay
    NAV_SET_DOOR_MODE        = 0x54,   // UI đổi chế độ cửa (mode nằm ở field user_id)
    NAV_ENTER_ADMIN          = 0x55,   // UI vào chế độ quản trị
    NAV_EXIT_ADMIN           = 0x56,   // UI thoát quản trị
} sl_event_id_t;

/* Struct đi qua queue — kích thước cố định để gửi từ ISR an toàn. */
typedef struct {
    sl_event_id_t   id;
    auth_method_t   method;                     // AUTH_METHOD_*
    uint8_t         user_id;                    // 0xFF = không xác định
    uint8_t         fail_count;
    char            pin_display[PIN_LENGTH + 2]; // "***___\0"
} sl_event_t;