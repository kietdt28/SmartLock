#include "sl_db_modules.h"
#include "sl_nvs.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "sl_db";
static sl_settings_t s_settings;
static bool s_settings_inited = false;

static void _settings_set_default(void) {
    memset(&s_settings, 0, sizeof(s_settings));
    s_settings.auto_lock_timeout_sec  = 30;
    s_settings.max_fail_attempts      = 5;
    s_settings.lockout_duration_sec   = 300;
    s_settings.alarm_on_fail          = true;
    s_settings.tamper_alarm_enabled   = true;
    s_settings.door_open_alarm_enabled = true;
    s_settings.door_open_timeout_sec  = 60;
    s_settings.alarm_volume           = 80;
    s_settings.screen_brightness      = 80;
    s_settings.screen_timeout_sec     = 30;
    s_settings.timezone_offset_hour   = 7;   // GMT+7
    strncpy(s_settings.lock_name, "Smart Lock", sizeof(s_settings.lock_name));
}

//Đọc từ vùng nhớ nvs ở namespace settings biến magic.
// Nếu magic không có giá trị, tức là chưa được ghi lần nào
//thì hàm này sẽ ghi vào biến magic vào NVS phân vung settings; 
// Sau đó ghi vào phần vùng này một biến blob chính là kiểu dữ liêu 
// sl_settings và load các giá trị mặc định vào biến s_settings
// chứa các biến hệ thống và lần sau cứ vậy đọc lên
// Còn nếu có rồi thì load các giá trị hệ thông vào biến toàn cục là s_settings
sl_err_t sl_settings_init(void) {
    uint8_t magic = 0;
    sl_err_t err = sl_nvs_read_u8("settings", "magic", &magic);

    if (err == SL_ERR_NOT_FOUND || magic != SL_MAGIC_SETTINGS) {
        /* Lần đầu boot: dùng mặc định rồi lưu xuống NVS */
        ESP_LOGI(TAG, "Settings: first boot, using defaults");
        _settings_set_default();

        sl_nvs_write_u8("settings", "magic", SL_MAGIC_SETTINGS);
        sl_nvs_write_blob("settings", "settings",
                            &s_settings, sizeof(sl_settings_t));
    } else {
        /* Nạp settings đã lưu */
        err = sl_nvs_read_blob("settings", "settings",
                            &s_settings, sizeof(sl_settings_t));
        if (err != SL_OK) {
            ESP_LOGW(TAG, "Settings load failed, using defaults");
            _settings_set_default();
        } else {
            ESP_LOGI(TAG, "Settings loaded OK");
        }
    }
    s_settings_inited = true;
    return SL_OK;
}

// Hàm này để trả về con trỏ tro đến biến toàn cục;
// nhưng là hằng số và các hàm gọi hàm này từ file khác không thể sửa
const sl_settings_t* sl_settings_get(void) {
    return &s_settings;
}

//Cập nhật giá trị s_setting trong namspace setting của nvs
sl_err_t sl_settings_save(const sl_settings_t *s) {
    if (!s) return SL_ERR_INVALID_ARG;
    memcpy(&s_settings, s, sizeof(sl_settings_t));
    return sl_nvs_write_blob("settings", "settings",
                             &s_settings, sizeof(sl_settings_t));
}

//Reset lại các giá trị trong sl_setting vè giá trị mặc định và lưu vào namespace
sl_err_t sl_settings_reset_default(void) {
    _settings_set_default();
    return sl_nvs_write_blob("settings", "settings",
                             &s_settings, sizeof(sl_settings_t));
}


/*
Các hàm dưới đây là namespace auditlog; lưu lịch sử ra vào
*/
static sl_audit_entry_t s_log[SL_AUDIT_LOG_SIZE];
static uint8_t s_log_head  = 0;    // entry cũ nhất
static uint8_t s_log_tail  = 0;    // vị trí ghi tiếp theo
static bool    s_log_full  = false; // đã wrap around chưa
static bool    s_log_inited = false;

// Tạo key để truy cập các biến lưu log trong namspace auditlog
static void make_log_key(uint8_t idx, char *out) {
    snprintf(out, 16, "e_%02d", idx);
}

//Nếu đã từng được lưu thì load
// Còn nếu chưa từng được lưu thì gán biến magic
// Tạo namespace là auditlog lưu giá trị đầu; giá trị cuối; trạng thái của namespace (đầy hay chưa)
// Nếu namespace này đã được tạo thì nó sẽ đọc các biến log với kiểu dữ liệu là "sl_audit_entry_t"
// Và lưu vào s_log (đọc 50 biến có key là e_id ví dụ e_01; _20)
sl_err_t sl_auditlog_init(void) {
    uint8_t magic = 0;
    sl_nvs_read_u8("auditlog", "magic", &magic);

    if (magic != SL_MAGIC_AUDITLOG) {
        /* Lần đầu boot */
        ESP_LOGI(TAG, "AuditLog: first boot, empty log");
        memset(s_log, 0, sizeof(s_log));
        s_log_head = 0;
        s_log_tail = 0;
        s_log_full = false;

        sl_nvs_write_u8("auditlog", "magic", SL_MAGIC_AUDITLOG);
        sl_nvs_write_u8("auditlog", "head",  0);
        sl_nvs_write_u8("auditlog", "tail",  0);
        sl_nvs_write_u8("auditlog", "full",  0);
    } else {
        /* Nạp lại con trỏ và dữ liệu từ NVS */
        sl_nvs_read_u8("auditlog", "head", &s_log_head);
        sl_nvs_read_u8("auditlog", "tail", &s_log_tail);
        uint8_t full_flag = 0;
        sl_nvs_read_u8("auditlog", "full", &full_flag);
        s_log_full = (full_flag == 1);

        /* Nạp toàn bộ entry vào RAM */
        memset(s_log, 0, sizeof(s_log));
        for (int i = 0; i < SL_AUDIT_LOG_SIZE; i++) {
            char key[16];
            make_log_key(i, key);
            sl_nvs_read_blob("auditlog", key, &s_log[i],
                             sizeof(sl_audit_entry_t));

        }
        ESP_LOGI(TAG, "AuditLog loaded, head=%d tail=%d full=%d",
                 s_log_head, s_log_tail, s_log_full);
    }

    s_log_inited = true;
    return SL_OK;
}

// Lưu log; cơ chế circular buffer khi đầy thì quay lại đầu; gán lại head và tail
sl_err_t sl_auditlog_append(sl_audit_event_t event, uint8_t user_id,
                              uint8_t extra, uint32_t timestamp) {
    if (!s_log_inited) return SL_ERR_NOT_INIT;

    /* Dựng entry mới cho vị trí tail */
    sl_audit_entry_t entry = {
        .timestamp = timestamp,
        .event     = event,
        .user_id   = user_id,
        .extra     = extra,
        ._pad      = 0,
    };

    uint8_t write_pos = s_log_tail;
    memcpy(&s_log[write_pos], &entry, sizeof(sl_audit_entry_t));

    /* Tiến tail */
    s_log_tail = (s_log_tail + 1) % SL_AUDIT_LOG_SIZE;

    /* Tail đuổi kịp head nghĩa là buffer đầy, đẩy head lên một bậc */
    if (s_log_full || s_log_tail == s_log_head) {
        s_log_full = true;
        s_log_head = (s_log_head + 1) % SL_AUDIT_LOG_SIZE;
    }

    /* Ghi entry vừa tạo xuống NVS */
    char key[16];
    make_log_key(write_pos, key);
    sl_nvs_write_blob("auditlog", key, &entry, sizeof(sl_audit_entry_t));

    /* Cập nhật con trỏ head, tail, full xuống NVS */
    sl_nvs_write_u8("auditlog", "head", s_log_head);
    sl_nvs_write_u8("auditlog", "tail", s_log_tail);
    sl_nvs_write_u8("auditlog", "full", s_log_full ? 1 : 0);

    ESP_LOGD(TAG, "Log appended: event=0x%02X user=%d", event, user_id);
    return SL_OK;
}


//Đếm số log đang có
uint8_t sl_auditlog_count(void) {
    if (!s_log_inited) return 0;
    if (s_log_full)    return SL_AUDIT_LOG_SIZE;
    if (s_log_tail >= s_log_head)
        return s_log_tail - s_log_head;
    return SL_AUDIT_LOG_SIZE - s_log_head + s_log_tail;
}

// Đọc lại tất cả các log đã được lưu vào s_log
sl_err_t sl_auditlog_read_all(sl_audit_entry_t *out_arr, uint8_t *out_count) {
    if (!s_log_inited || !out_arr || !out_count) return SL_ERR_INVALID_ARG;

    uint8_t n = sl_auditlog_count();
    *out_count = n;
    if (n == 0) return SL_OK;

    /* Duyệt từ head tới tail, tức cũ nhất tới mới nhất */
    for (uint8_t i = 0; i < n; i++) {
        uint8_t idx = (s_log_head + i) % SL_AUDIT_LOG_SIZE;
        memcpy(&out_arr[i], &s_log[idx], sizeof(sl_audit_entry_t));
    }
    return SL_OK;
}

//Đọc các log gần đây để hiển thị lên màn hình trong (ở đây đang dùng hiển thị 20)
sl_err_t sl_auditlog_read_recent(sl_audit_entry_t *out_arr,
                                   uint8_t n, uint8_t *out_count) {
    if (!s_log_inited || !out_arr || !out_count) return SL_ERR_INVALID_ARG;

    uint8_t total = sl_auditlog_count();
    uint8_t read_n = (n < total) ? n : total;
    *out_count = read_n;
    if (read_n == 0) return SL_OK;

    /* tail-1 là mới nhất, tail-2 là kế tiếp, và cứ thế lùi dần */
    for (uint8_t i = 0; i < read_n; i++) {
        int8_t offset = (int8_t)s_log_tail - 1 - i;
        uint8_t idx = (uint8_t)((offset + SL_AUDIT_LOG_SIZE) % SL_AUDIT_LOG_SIZE);
        memcpy(&out_arr[i], &s_log[idx], sizeof(sl_audit_entry_t));
    }
    return SL_OK;
}


// Các phân vùng trạng thái hệ thống
static sl_sysstate_t s_state;
static bool s_state_inited = false;


// Đọc dữ liệu từ namspace syssate nếu chưa có thì ghi biến magic (phục vụ cho lần khởi tạo sau)
// và lưu biến có tên truy cập là "state" và có kiểu dữ liệu là "sl_sysstate_t" với trạng thái mặc định
// Nếu có rồi thì đọc và lấy trạng thái hệ thống lưu vào s_sate
// Nếu đang ở unlock: lưu thời gian unlock đề tự khóa
// Nếu đang ở lockout (khóa tạm): lưu mốc thời gian mở khóa
// Nếu đang alarm: lưu lý do alarm
// Và HSM sau khi đọc biến này sẽ vào trạng thái tương ứng
sl_err_t sl_sysstate_init(void) {
    uint8_t magic = 0;
    sl_nvs_read_u8("sysstate", "magic", &magic);

    if (magic != SL_MAGIC_SYSSTATE) {
        /* Lần đầu boot */
        ESP_LOGI(TAG, "SysState: first boot");
        memset(&s_state, 0, sizeof(sl_sysstate_t));
        s_state.is_locked   = true;    // mặc định: khoá
        s_state.boot_count  = 1;

        sl_nvs_write_u8("sysstate", "magic", SL_MAGIC_SYSSTATE);
        sl_nvs_write_blob("sysstate", "state",
                          &s_state, sizeof(sl_sysstate_t));
    } else {
        sl_err_t err = sl_nvs_read_blob("sysstate", "state",
                                         &s_state, sizeof(sl_sysstate_t));
        if (err != SL_OK) {
            memset(&s_state, 0, sizeof(sl_sysstate_t));
            s_state.is_locked = true;
        }
        s_state.boot_count++;
        ESP_LOGI(TAG, "SysState loaded, boot#%lu locked=%d",
                 (unsigned long)s_state.boot_count, s_state.is_locked);
    }

    s_state_inited = true;
    return SL_OK;
}

// Đọc s_sate
sl_err_t sl_sysstate_load(sl_sysstate_t *out) {
    if (!s_state_inited || !out) return SL_ERR_INVALID_ARG;
    memcpy(out, &s_state, sizeof(sl_sysstate_t));
    return SL_OK;
}

//Lưu
sl_err_t sl_sysstate_save(const sl_sysstate_t *s) {
    if (!s) return SL_ERR_INVALID_ARG;
    memcpy(&s_state, s, sizeof(sl_sysstate_t));
    return sl_nvs_write_blob("sysstate", "state",
                             &s_state, sizeof(sl_sysstate_t));
}