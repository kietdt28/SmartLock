#include "sl_ui.h"

#include "sl_types.h"
#include "sl_userdb.h"
#include "sl_db_modules.h"
#include "sl_pn532.h"
#include "sl_as608.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "lvgl.h"
#include "sl_hsm.h"
#include "sl_irisdb.h"

#include <string.h>
#include <stdio.h>
#include <time.h>

static const char *TAG = "ui_hooks";

void sl_pin_hash(const char *pin_str, uint8_t *out_hash);

/* ════════════════════════════════════════════════════════════
 *  LINK STATE  
 * ════════════════════════════════════════════════════════════ */
static volatile bool s_ble  = false;
static volatile bool s_wifi = false;

void ui_hooks_set_link_state(bool ble, bool wifi) { s_ble = ble; s_wifi = wifi; }
bool ui_hook_ble_connected(void)  { return s_ble;  }
bool ui_hook_wifi_connected(void) { return s_wifi; }

/* ════════════════════════════════════════════════════════════
 *  DATE / TIME   
 * ════════════════════════════════════════════════════════════ */
// Lấy múi giờ được lưu trong hệ thống
static int tz_offset_hours(void)
{
    const sl_settings_t *st = sl_settings_get();
    return st ? st->timezone_offset_hour : 7;    
}

//Trả về thời gian hiện tại; ta offset với múi giờ nữa; nhưng vì không có wifi nên trả về 7h
void ui_hook_get_datetime(char *tb, size_t tl, char *db, size_t dl)
{
    time_t now = time(NULL) + (time_t)tz_offset_hours() * 3600;
    struct tm tm;
    gmtime_r(&now, &tm);
    strftime(tb, tl, "%H:%M", &tm);
    strftime(db, dl, "%a %d/%m", &tm);
}

/* ════════════════════════════════════════════════════════════
 *  LOCK STATE
 * ════════════════════════════════════════════════════════════ */
// Trả về trạng thái của khóa
bool ui_hook_is_locked(void)
{
    sl_sysstate_t s;
    
    if (sl_sysstate_load(&s) != SL_OK) return true;   /* fail-safe: locked */
    return s.is_locked;
}

// Gửi event mở khóa đến hàm bên HSM
void ui_hook_unlock_now(void)
{
    sl_hsm_request_unlock();
}

//Gửi event đóng khóa đến hàm bên hsm
void ui_hook_lock_now(void)
{
    sl_hsm_request_lock();
}

/* ════════════════════════════════════════════════════════════
 *  ADMIN GATE   
 * ════════════════════════════════════════════════════════════ */
static int s_admin_id = -1;    

//Kiểm tra mã oin dúng không; băm trước sau đó so với mã băm được lưu trong nvs
bool ui_hook_check_admin_pin(const char *pin)
{
 
    if (!sl_userdb_has_admin()) { s_admin_id = -1; return true; }

    uint8_t hash[SL_PIN_HASH_LEN];
    sl_pin_hash(pin, hash);

    sl_user_t u;
    if (sl_userdb_find_by_pin(hash, &u) == SL_OK && u.role == ROLE_ADMIN) {
        s_admin_id = u.id;
        return true;
    }
    return false;
}

//Cài mã pin cho admin dùng ở setting system nhưng tạm thời bị bỏ
void ui_hook_set_admin_pin(const char *pin)
{
    if (s_admin_id < 0) return;                  
    sl_user_t u;
    if (sl_userdb_find_by_id((uint8_t)s_admin_id, &u) != SL_OK) return;
    sl_pin_hash(pin, u.pin_hash);
    u.has_pin = true;
    sl_userdb_update(&u);
}

/* ════════════════════════════════════════════════════════════
 *  MEMBERS  
 * ════════════════════════════════════════════════════════════ */
static sl_user_t s_mcache[SL_MAX_USERS];
static char      s_mline[SL_MAX_USERS][64];
static uint8_t   s_mn = 0;

// Kiểm tra vai trò của thành viên
static const char *role_str(sl_role_t r)
{ return r == ROLE_ADMIN ? "Admin" : r == ROLE_GUEST ? "Guest" : "Member"; }


// Truy cập vào bộ nhớ nvs đếm số thành viên
int ui_hook_member_count(void)
{
    if (sl_userdb_get_all(s_mcache, &s_mn) != SL_OK) s_mn = 0;

    for (uint8_t i = 0; i < s_mn; i++) {
        const sl_user_t *u = &s_mcache[i];
        char cred[20] = {0};
        int p = 0;
        if (u->has_fingerprint) p += snprintf(cred + p, sizeof cred - p, "FP ");
        if (u->has_rfid)        p += snprintf(cred + p, sizeof cred - p, "Card ");
        if (u->has_pin)         p += snprintf(cred + p, sizeof cred - p, "PIN");
        snprintf(s_mline[i], sizeof s_mline[i], "%s  -  %s  -  %s",
                 u->name, role_str(u->role), cred[0] ? cred : "no cred");
    }
    return s_mn;
}
//Lấy thông tin thành viên
const char *ui_hook_member_name(int i){ return (i >= 0 && i < s_mn) ? s_mcache[i].name : ""; }
const char *ui_hook_member_info(int i){ return (i >= 0 && i < s_mn) ? s_mline[i]       : ""; }
int         ui_hook_member_id(int i)  { return (i >= 0 && i < s_mn) ? s_mcache[i].id   : -1; }

//Hàm thêm thành viên (là hàm mạnh và được ghi đè lên bên ui.c bên ui.c chỉ là khai báo tạm)
int ui_hook_member_add(const char *name, ui_role_t role)
{
    sl_user_t u;
    memset(&u, 0, sizeof u);
    strncpy(u.name, (name && name[0]) ? name : "Member", SL_NAME_LEN - 1);
    u.role        = (role == UI_ROLE_ADMIN) ? ROLE_ADMIN : ROLE_MEMBER;
    u.fp_count  = 0;    
    if (sl_userdb_add(&u) != SL_OK) return -1;
    return u.id;                      
}

// Xóa thành viên
bool ui_hook_member_delete(int id)
{
    sl_user_t u;
    if (sl_userdb_find_by_id((uint8_t)id, &u) == SL_OK) {
        if (u.has_fingerprint) sl_fp_delete((uint8_t)id);           
        if (u.has_rfid)        sl_pn532_remove_card((uint8_t)id); 
    }
    return sl_userdb_delete((uint8_t)id) == SL_OK;
}

// Cai mã pin mới
void ui_hook_member_set_pin(int id, const char *pin)
{
    sl_user_t u;
    if (sl_userdb_find_by_id((uint8_t)id, &u) != SL_OK) return;
    sl_pin_hash(pin, u.pin_hash);
    u.has_pin = true;
    sl_userdb_update(&u);
}

//Gom các hàm bên trên lại để lấy thông tin thành viên
bool ui_hook_member_get(int id, ui_member_t *out)
{
    if (!out) return false;
    sl_user_t u;
    if (sl_userdb_find_by_id((uint8_t)id, &u) != SL_OK) return false;

    memset(out, 0, sizeof *out);
    strncpy(out->name, u.name, sizeof out->name - 1);
    out->role         = (u.role == ROLE_ADMIN) ? UI_ROLE_ADMIN : UI_ROLE_MEMBER;
    out->has_fp   = u.has_fingerprint;
    out->fp_count = u.fp_count;
    for (int i = 0; i < u.fp_count && i < UI_MAX_FP; i++)
        out->fp_slots[i] = (int)u.fp_slot_id[i];
    out->has_card     = u.has_rfid;
    if (u.has_rfid) sl_pn532_uid_to_str(u.rfid_uid, u.rfid_uid_len, out->card_uid);
    out->has_pin      = u.has_pin;
    out->access_count = u.access_count;
    out->last_access  = u.last_access_time;
    out->has_iris = u.has_iris;
    return true;
}

// Hàm xóa vân tay; chỉ là dạng viêt lại và được viết chính bên as608.h
void ui_hook_member_remove_fingerprint(int id)
{
    sl_fp_delete((uint8_t)id);          /* clears chip slot + updates userdb */
}

//Xóa một vây tay của một người
void ui_hook_member_remove_fingerprint_slot(int id, int slot)
{
    sl_fp_delete_one((uint8_t)id, (uint8_t)slot);
}

//Xóa card hàm chính bên sl_PN532.c
void ui_hook_member_remove_card(int id)
{
    sl_pn532_remove_card((uint8_t)id);  /* clears UID + updates userdb */
}

//Xóa mã pin hàm chính bên sl_pin.c
void ui_hook_member_remove_pin(int id)
{
    sl_user_t u;
    if (sl_userdb_find_by_id((uint8_t)id, &u) != SL_OK) return;
    memset(u.pin_hash, 0, SL_PIN_HASH_LEN);
    u.has_pin = false;
    sl_userdb_update(&u);
}


//Xóa mống mắt
void ui_hook_member_remove_iris(int id)
{
    sl_irisdb_delete((uint8_t)id);   /* xoá file template + hạ cờ has_iris */
}
#define UI_LOG_MAX 20
static char    s_logbuf[UI_LOG_MAX][56];
static uint8_t s_logn = 0;

// Giải mã các trạng thái; giúp biến lưu log chương trình trong nvs được nhẹ hơn
static const char *evt_label(sl_audit_event_t e)
{
    switch (e) {
        case EVT_UNLOCK_FP:     return "Unlock (FP)";
        case EVT_UNLOCK_RFID:   return "Unlock (Card)";
        case EVT_UNLOCK_PIN:    return "Unlock (PIN)";
        case EVT_LOCK_MANUAL:   return "Locked";
        case EVT_LOCK_AUTO:     return "Auto-lock";
        case EVT_FAIL_FP:       return "Fail (FP)";
        case EVT_FAIL_RFID:     return "Fail (Card)";
        case EVT_FAIL_PIN:      return "Fail (PIN)";
        case EVT_FAIL_UNKNOWN:  return "Fail";
        case EVT_LOCKOUT_START: return "Lockout";
        case EVT_LOCKOUT_END:   return "Lockout end";
        case EVT_TAMPER:        return "Tamper!";
        case EVT_DOOR_TIMEOUT:  return "Door open";
        case EVT_USER_ADDED:    return "User added";
        case EVT_USER_DELETED:  return "User deleted";
        case EVT_BOOT:          return "Boot";
        default:                return "Event";
    }
}

//Truy cập vùng nhớ log đếm ố thành viên; lưu vào buffer toàn cục phục vụ hiển thị sau này hàm bên UI.c sẽ gọi hàm này
int ui_hook_log_count(void)
{
    sl_audit_entry_t e[UI_LOG_MAX];
    uint8_t n = 0;
    if (sl_auditlog_read_recent(e, UI_LOG_MAX, &n) != SL_OK) n = 0;
    s_logn = n;

    for (uint8_t i = 0; i < n; i++) {
        char who[SL_NAME_LEN] = "-";
        if (e[i].user_id != 0xFF) {
            sl_user_t u;
            if (sl_userdb_find_by_id(e[i].user_id, &u) == SL_OK)
                strncpy(who, u.name, sizeof who - 1);
        }
        time_t t = (time_t)e[i].timestamp + (time_t)tz_offset_hours() * 3600;
        struct tm tm;
        gmtime_r(&t, &tm);
        char ts[16];
        strftime(ts, sizeof ts, "%d/%m %H:%M", &tm);
        snprintf(s_logbuf[i], sizeof s_logbuf[i], "%s  %s  %s",
                 ts, evt_label(e[i].event), who);
    }
    return n;
}

// HIneer thị log ra text lấy từ buffer toàn cục bên trên
const char *ui_hook_log_text(int i){ return (i >= 0 && i < s_logn) ? s_logbuf[i] : ""; }

// Lấy thời gian tự động khóa từ biến hệ thống
int ui_hook_get_autolock(void)
{
    const sl_settings_t *st = sl_settings_get();
    return st ? st->auto_lock_timeout_sec : 30;
}

// Cài đặt  thời gian tự động khóa rồi lưu vào hệ thống
void ui_hook_set_autolock(int seconds)
{
    const sl_settings_t *cur = sl_settings_get();
    if (!cur) return;
    sl_settings_t st = *cur;
    st.auto_lock_timeout_sec = (uint8_t)seconds;
    sl_settings_save(&st);
}

__attribute__((weak)) void ui_hook_wifi_scan(void)        { ESP_LOGI(TAG, "wifi scan (TODO)"); }
__attribute__((weak)) void ui_hook_ble_enable(bool en)    { ESP_LOGI(TAG, "ble enable=%d (TODO)", en); }



// Phục vụ hiển thị trạng thái đăng ký
typedef struct { uint8_t kind; int id; } enroll_req_t;   /* kind: 0=FP, 1=Card */

static QueueHandle_t s_eq   = NULL;
static lv_timer_t   *s_poll = NULL;

static volatile bool s_res_ready = false;
static volatile bool s_res_ok    = false;
static char          s_res_msg[40];


static volatile bool s_prog_ready = false;
static char          s_prog_msg[40];

// Hàm callback báo tiến trình đăng kí hiển thị lên trên màn hình ui, hàm này sẽ được gán
//bằng con trỏ hàm bên sl_as608.h. Mỗi khi đăng kí vân tay qua mỗi bước sẽ gọi hàm con trỏ
// mà hàm này được gán; bên đó sẽ gửi event đến và hàm này lưu vào các biến global
// và hàm callback "poll_cb" của timer sẽ hiển thị nó mỗi 200ms (đọc từ biến global để hiển thị)
static void fp_progress_cb(sl_fp_event_t ev, void *ctx)
{
    (void)ctx;
    const char *m;
    switch (ev) {
        case SL_FP_EV_PLACE_1: m = "Place finger (1/2)";      break;
        case SL_FP_EV_OK_1:    m = "Captured (1/2)";          break;
        case SL_FP_EV_LIFT:    m = "Lift finger";             break;
        case SL_FP_EV_PLACE_2: m = "Place same finger (2/2)"; break;
        case SL_FP_EV_OK_2:    m = "Captured (2/2)";          break;
        default:               m = "...";                     break;
    }
    strncpy(s_prog_msg, m, sizeof s_prog_msg - 1);
    s_prog_msg[sizeof s_prog_msg - 1] = '\0';
    s_prog_ready = true;     /* đặt cuối cùng -> đóng vai trò rào chắn cho poll_cb */
}

// Task đăng ký được khởi tạo sẵn
static void enroll_task(void *arg)
{
    (void)arg;
    enroll_req_t r;
    for (;;) {
        if (xQueueReceive(s_eq, &r, portMAX_DELAY) != pdTRUE) continue;

        bool ok = false;
        const char *msg = "Enroll failed";

        if (r.kind == 0) {                         /* fingerprint */
            uint16_t slot = 0;
            if (sl_fp_enroll((uint8_t)r.id, &slot) == SL_FP_OK) {
                ok = true; msg = "Fingerprint enrolled";
            } else {
                msg = "Fingerprint failed";
            }
        } else {                                   /* card */
            if (sl_pn532_enroll_card((uint8_t)r.id, SL_PN532_TIMEOUT_ENROLL_MS) == SL_PN532_OK) {
                ok = true; msg = "Card enrolled";
            } else {
                msg = "Card failed / duplicate";
            }
        }

        strncpy(s_res_msg, msg, sizeof s_res_msg - 1);
        s_res_msg[sizeof s_res_msg - 1] = '\0';
        s_res_ok    = ok;
        s_res_ready = true;
    }
}

// Hàm callback timer đọc biến global và hiển thị
static void poll_cb(lv_timer_t *t)
{
    (void)t;
    if (s_prog_ready) {
        s_prog_ready = false;
        ui_notify_enroll_progress(s_prog_msg);
    }
    if (s_res_ready) {
        s_res_ready = false;
        ui_notify_enroll_result(s_res_ok, s_res_msg);
    }
}

// Gửi sự kiện đăng ký vân tay để chạy "enroll_task"
void ui_hook_enroll_fingerprint(int id)
{
    enroll_req_t r = { 0, id };
    if (s_eq) xQueueSend(s_eq, &r, 0);
}

// Gửi sự kiện đăng ký thẻ từ để chạy "enroll_task"
void ui_hook_enroll_card(int id)
{
    enroll_req_t r = { 1, id };
    if (s_eq) xQueueSend(s_eq, &r, 0);
}

bool sl_sensor_reinit_peripherals(void);

bool ui_hook_reset_system(void)
{
    ESP_LOGW(TAG, "UI yeu cau reset he thong (re-init ngoai vi)");
    return sl_sensor_reinit_peripherals();
}

// Khởi tạo task enroll dùng trong UI; và khởi tạo timer hiển thị trạng thái đăng ký vân tay mỗi 200ms theo biến global
void ui_hooks_init(void)
{
    if (!s_eq) {
        s_eq = xQueueCreate(4, sizeof(enroll_req_t));
        xTaskCreate(enroll_task, "ui_enroll", 4096, NULL, 5, NULL);
    }
    if (!s_poll) {
        s_poll = lv_timer_create(poll_cb, 200, NULL);   /* drains enroll results */
    }
    sl_fp_set_progress_cb(fp_progress_cb, NULL);         /* nhận tiến trình enroll vân tay */
    ESP_LOGI(TAG, "ui_hooks ready");
}