#include "sl_hsm.h"
#include "sl_power.h"
#include "sl_userdb.h"
#include "sl_db_modules.h"
#include "sl_sensor_task.h"   // DB_LOCK / DB_UNLOCK / g_db_mutex

#include "freertos/task.h"
#include "freertos/timers.h"
#include "esp_log.h"
#include <string.h>
#include <time.h>

static const char *TAG = "sl_hsm";

/* ================================================================
 * STATE NỘI BỘ
 * ================================================================ */
static QueueHandle_t   s_q            = NULL;
static sl_hsm_state_t  s_state        = ST_LOCKED;
static sl_door_mode_t  s_door_mode    = DOOR_MODE_AUTO;
static uint8_t         s_fail_count   = 0;
static uint16_t        s_lockout_secs = 30;   // thời lượng dùng khi vào ST_LOCKOUT
static volatile uint16_t s_autolock_secs = 30;   // cấu hình, UI set qua sl_hsm_set_autolock_secs
static uint16_t          s_autolock_left = 0;     // đếm ngược còn lại
static bool              s_screen_on     = true;

static TimerHandle_t   s_autolock_tmr = NULL;  // tự khoá lại (chế độ AUTO)
static TimerHandle_t   s_lockout_tmr  = NULL;  // hết hạn lockout
static TimerHandle_t   s_door_tmr     = NULL;  // cửa mở quá lâu -> báo động

static sl_door_state_t s_door_state   = DOOR_UNKNOWN; //Trạng thái cửa thật (reed switch), HSM cập nhật từ event cửa
static bool            s_pending_lock  = false; //Hết giờ tự khoá nhưng cửa còn mở: hoãn khoá, khoá ngay khi cửa đóng
static uint8_t         s_alarm_reason  = 0; //Lý do đang báo động: EVT_TAMPER hoặc EVT_DOOR_TIMEOUT (0 = không) 

/* Khai báo trước cho các helper dùng chéo nhau */
static void door_alarm_arm(void);
static void door_alarm_disarm(void);
static void resolve_after_alarm(void);
static bool is_admin_user(uint8_t uid);

/* ================================================================
 * TIỆN ÍCH
 * ================================================================ */
//đọc giờ nếu có wifi
static uint32_t _now(void) { return (uint32_t)time(NULL); }

//Đổi từ max sate sang char để hiể thị lên màn hình
static const char *st_name(sl_hsm_state_t s) {
    switch (s) {
        case ST_LOCKED:   return "LOCKED";
        case ST_UNLOCKED: return "UNLOCKED";
        case ST_LOCKOUT:  return "LOCKOUT";
        case ST_ADMIN:    return "ADMIN";
        case ST_ALARM:    return "ALARM";
        default:          return "?";
    }
}

// Các hàm đổi xác định loại event và lưu và log; mục đích giúp phân cụm sự kiện và tái sử dụng dễ hơn
static sl_audit_event_t unlock_evt(auth_method_t m) {
    switch (m) {
        case AUTH_METHOD_FP:   return EVT_UNLOCK_FP;
        case AUTH_METHOD_RFID: return EVT_UNLOCK_RFID;
        case AUTH_METHOD_PIN:  return EVT_UNLOCK_PIN;
        default:               return EVT_UNLOCK_PIN;
    }
}
static sl_audit_event_t fail_evt(auth_method_t m) {
    switch (m) {
        case AUTH_METHOD_FP:   return EVT_FAIL_FP;
        case AUTH_METHOD_RFID: return EVT_FAIL_RFID;
        case AUTH_METHOD_PIN:  return EVT_FAIL_PIN;
        default:               return EVT_FAIL_UNKNOWN;
    }
}


// Gửi các event vào queu để hàm "hsm_dispatch" xử lý
static void post(sl_event_id_t id, uint8_t user_id) {
    if (!s_q) return;
    sl_event_t e;
    memset(&e, 0, sizeof(e));
    e.id      = id;
    e.user_id = user_id;
    xQueueSend(s_q, &e, 0);
}

// Lưu log vào NVS
static void audit(sl_audit_event_t ev, uint8_t uid, uint8_t extra) {
    if (DB_LOCK() == pdTRUE) {
        sl_auditlog_append(ev, uid, extra, _now());
        DB_UNLOCK();
    }
}

/* ================================================================
 * TIMER TỰ KHOÁ
 * ================================================================ */
static void autolock_stop(void) {
    xTimerStop(s_autolock_tmr, 0);
    s_autolock_left = 0;
}

static void autolock_start(void) {
    /* Tắt auto-lock hoặc đang giữ mở: không đếm ngược, chỉ hiện trạng thái mở */
    if (s_autolock_secs == 0 || s_door_mode == DOOR_MODE_HOLD) {
        autolock_stop();
        sl_display_show_locked(false);
        return;
    }
    s_autolock_left = s_autolock_secs;
    if (s_screen_on) sl_display_show_countdown(s_autolock_left);
    xTimerStart(s_autolock_tmr, 0);   // tick mỗi giây
}


// Hàm call back của timer tự động khóa cửa; khóa tạm; chờ đóng cửa
// Các timer này sẽ được bật khi đến trạng thái tương ứng.
/*Cụ thể như sau:
cb_autolock: được bật khi cửa vừa mở và kiểm tra cờ xem nó có ở chế độ auto lock hay không
            nếu có thì bật timer này và mỗi 1s nó gửi một cờ đến hsm_dispatch; hsm_dispatch sẽ giảm biến thời gian
            tương ứng với thời gian autolock đi 1s. Khi biến đó về 0 thì sẽ tự khóa. 
            Mục đích là để liên tục hiển thị lên màn hình. Hàm "autolock_start" bật timer này
cb_lockout : timer quản lý hàm cb này được bật khi vào chế độ lockout
            và gọi hàm này khi đủ thời gian, hàm này gửi sự kiện đến hsm thoát khỏi lockout.
cb_door : timer này sẽ được bật khi khóa cửa đến thời gian auto lock rồi mà cảm biến từ vẫn báo là 
            cánh cửa mở. Sau 60s sẽ kêu cảnh báo. Hàm "door_alarm_arm" làm điều này
*/
static void cb_autolock(TimerHandle_t t) { (void)t; post(HSM_EVT_AUTO_LOCK, 0xFF); }
static void cb_lockout(TimerHandle_t t)  { (void)t; post(HSM_EVT_LOCKOUT_EXPIRE, 0xFF); }
static void cb_door(TimerHandle_t t)     { (void)t; post(PERIPH_EVT_DOOR_TIMEOUT, 0xFF); }

/* ================================================================
 * TIMER CỬA MỞ QUÁ LÂU 
 * ================================================================ */
static void door_alarm_arm(void) {
    const sl_settings_t *st = sl_settings_get();
    uint16_t to = st ? st->door_open_timeout_sec : 60;
    if (!st || !st->door_open_alarm_enabled || to == 0) return;
    /* xTimerChangePeriod cũng khởi động timer */
    xTimerChangePeriod(s_door_tmr, pdMS_TO_TICKS((uint32_t)to * 1000), 0);
}

static void door_alarm_disarm(void) {
    xTimerStop(s_door_tmr, 0);
}

/* Tra cứu vai trò để biết user vừa xác thực có phải ADMIN không */
static bool is_admin_user(uint8_t uid) {
    if (uid == 0xFF) return false;
    bool admin = false;
    if (DB_LOCK() == pdTRUE) {
        sl_user_t u;
        if (sl_userdb_find_by_id(uid, &u) == SL_OK && u.role == ROLE_ADMIN)
            admin = true;
        DB_UNLOCK();
    }
    return admin;
}

/* ================================================================
 * HÀNH ĐỘNG PHẦN CỨNG + SYSSTATE
 * ================================================================ */
//Khóa đơn thuần không kiểm tra trạng thái cửa
static void do_lock(void) {
    sl_relay_lock();
    sl_sysstate_t ss;
    if (sl_sysstate_load(&ss) == SL_OK) {
        ss.is_locked = true;
        sl_sysstate_save(&ss);
    }
}

//  Mở khóa 
static void do_unlock(void) {
    sl_relay_unlock();
    sl_sysstate_t ss;
    if (sl_sysstate_load(&ss) == SL_OK) {
        ss.is_locked   = false;
        ss.unlocked_at = _now();
        ss.total_unlock_count++;
        sl_sysstate_save(&ss);
    }
}

/* ================================================================
 * ENTRY / EXIT của từng state
 * ================================================================ */
// Hàm vào trạng thái của từng sate (mục đích bật tắt một số cờ; điều khiển một
//số ngoại vi tương ứng với từng trạng thái)
static void state_enter(sl_hsm_state_t s) {
    switch (s) {
        case ST_LOCKED:
            s_pending_lock = false;
            door_alarm_disarm();
            xTimerStop(s_autolock_tmr, 0);
            do_lock();
            sl_display_show_locked(true);
            break;

        case ST_UNLOCKED:
            do_unlock();
            sl_display_show_locked(false);
            autolock_start();   // chỉ chạy nếu AUTO và timeout > 0
            break;

        case ST_LOCKOUT: {
            uint32_t now = _now();
            uint16_t dur = s_lockout_secs;
            sl_sysstate_t ss;
            if (sl_sysstate_load(&ss) == SL_OK) {
                ss.is_locked_out     = true;
                ss.lockout_until     = now + dur;
                ss.global_fail_count = s_fail_count;
                sl_sysstate_save(&ss);
            }
            audit(EVT_LOCKOUT_START, 0xFF, s_fail_count);
            sl_buzz_lockout();
            sl_display_show_lockout(now + dur);
            xTimerChangePeriod(s_lockout_tmr, pdMS_TO_TICKS((uint32_t)dur * 1000), 0);
            break;
        }

        case ST_ADMIN:
            sl_power_set_sleep_inhibit(true);
            sl_sensor_pause_auth(true);
            sl_display_show_admin(true);
            /* TODO: tạm dừng fp/rfid/pin task khi enroll (chờ chốt cách làm) */
            break;

        case ST_ALARM:
            sl_power_set_sleep_inhibit(true);
            {
                sl_sysstate_t ss;
                if (sl_sysstate_load(&ss) == SL_OK) {
                    ss.alarm_active = true;
                    ss.alarm_reason = s_alarm_reason;
                    sl_sysstate_save(&ss);
                }
            }
            sl_buzz_alarm_on();
            sl_display_show_alarm(true);
            break;
    }
}


// Hàm thoát trạng thái
static void state_exit(sl_hsm_state_t s) {
    switch (s) {
        case ST_LOCKOUT: {
            xTimerStop(s_lockout_tmr, 0);     // one-shot nhưng dừng cho chắc
            sl_sysstate_t ss;
            if (sl_sysstate_load(&ss) == SL_OK) {
                ss.is_locked_out     = false;
                ss.global_fail_count = 0;
                sl_sysstate_save(&ss);
            }
            audit(EVT_LOCKOUT_END, 0xFF, 0);
            s_fail_count = 0;
            break;
        }
        case ST_ADMIN:
            sl_power_set_sleep_inhibit(false);
            sl_sensor_pause_auth(false);
            sl_display_show_admin(false);
            /* TODO: resume fp/rfid/pin task */
            break;
        case ST_ALARM: {
            sl_power_set_sleep_inhibit(false);
            sl_buzz_alarm_off();
            sl_display_show_alarm(false);
            s_alarm_reason = 0;
            sl_sysstate_t ss;
            if (sl_sysstate_load(&ss) == SL_OK) {
                ss.alarm_active = false;
                ss.alarm_reason = 0;
                sl_sysstate_save(&ss);
            }
            break;
        }
        case ST_UNLOCKED:
            autolock_stop();
            break;
        default:
            break;
    }
}

// Hàm chuyển trạng thái gọi hai hàm exit và enter.
static void transition(sl_hsm_state_t next) {
    if (next == s_state) return;
    state_exit(s_state);
    ESP_LOGI(TAG, "STATE %s -> %s", st_name(s_state), st_name(next));
    s_state = next;
    state_enter(next);
}

/* Sau khi gỡ báo động: nếu cửa còn mở thì chưa khoá được an toàn nên về
 * UNLOCKED và chờ đóng cửa (pending_lock); nếu cửa đã đóng thì khoá luôn. */
static void resolve_after_alarm(void) {
    if (s_door_state == DOOR_OPEN) {
        s_pending_lock = true;
        transition(ST_UNLOCKED);
    } else {
        transition(ST_LOCKED);
    }
}

/* Khoá nếu cửa đã đóng; nếu cửa còn mở thì hoãn lại (pending_lock),
 * khoá ngay khi nhận được sự kiện đóng cửa. Tránh đẩy chốt vào cửa đang mở. */
static void lock_or_defer(void) {
    ESP_LOGI(TAG,"MA SO CUA CUA LA %d cua dang o muc logic %d",s_door_state,gpio_get_level(SL_DOOR_GPIO));

    if (s_door_state == DOOR_OPEN) {
        s_pending_lock = true;
        autolock_stop();                 // hết đếm, chuyển sang chờ đóng cửa
        if (s_screen_on) sl_display_show_wait_close();
        ESP_LOGI(TAG, "Hoan khoa: cua dang mo, cho dong cua");
    } else {
        if (s_state!=ST_ADMIN) 
        {
            transition(ST_LOCKED);
            return ;
        }
        do_lock();
        sl_display_show_admin(true);
    }
}

/* ================================================================
 * CẤP QUYỀN / TỪ CHỐI
 * ================================================================ */

// Xác thực thành công, ghi log, kêu còi
static void grant(uint8_t uid, auth_method_t m) {
    s_fail_count = 0;
    uint32_t ts = _now();
    if (DB_LOCK() == pdTRUE) {
        sl_userdb_record_access(uid, true, ts);
        sl_auditlog_append(unlock_evt(m), uid, 0, ts);
        DB_UNLOCK();
    }
    sl_buzz_ok();
    sl_user_t u;
    if (sl_userdb_find_by_id(uid, &u) == SL_OK) sl_display_show_granted(u.name);
}

// Xác thực thất bại, ghi log, hiể thị màn hình, cập nhật các biến hệ thống, chuyển trang trạng thái lockout 
// nếu sai nhiều lần
static void deny(auth_method_t m) {
    s_fail_count++;
    audit(fail_evt(m), 0xFF, s_fail_count);
    sl_buzz_fail();
    sl_display_show_fail(m);

    const sl_settings_t *st = sl_settings_get();
    if (st && st->max_fail_attempts && s_fail_count >= st->max_fail_attempts) {
        s_lockout_secs = st->lockout_duration_sec ? st->lockout_duration_sec : 300;
        transition(ST_LOCKOUT);
    }
}

/* ================================================================
 * XỬ LÝ SỰ KIỆN THEO TỪNG STATE
 * ================================================================ */
static void st_locked(const sl_event_t *e) {
    switch (e->id) {
        case SENSOR_EVT_AUTH_OK:
            grant(e->user_id, e->method);
            transition(ST_UNLOCKED);
            break;
        case SENSOR_EVT_AUTH_FAIL:
            deny(e->method);
            break;
        case SENSOR_EVT_PIN_UPDATED:
            sl_display_show_pin(e->pin_display);   // hiện "**__" lên màn
            break;
        case NAV_UNLOCK_REQ:                       // mở thủ công từ panel trong nhà
            sl_buzz_ok();
            audit(EVT_UNLOCK_PIN, 0xFF, 0);        
            transition(ST_UNLOCKED);
            break;
        case NAV_ENTER_ADMIN:
            transition(ST_ADMIN);
            break;
        default:
            break;
    }
}

static void st_unlocked(const sl_event_t *e) {
    switch (e->id) {
        case HSM_EVT_AUTO_LOCK:
            if (s_autolock_left > 0) s_autolock_left--;
            if (s_autolock_left == 0) {
                lock_or_defer();   // hết giờ: chỉ khoá nếu cửa đã đóng
            } else if (s_screen_on) {
                sl_display_show_countdown(s_autolock_left);
            }
            break;
        case NAV_LOCK_REQ:
            audit(EVT_LOCK_MANUAL, 0xFF, 0);
            lock_or_defer();       // khoá thủ công cũng tôn trọng trạng thái cửa
            break;
        case SENSOR_EVT_AUTH_OK:
            s_pending_lock = false;      // có người vừa xác thực: huỷ ý định khoá cũ
            autolock_start();            // coi như gia hạn (nạp lại timer nếu AUTO)
            break;
        case NAV_ENTER_ADMIN:
            transition(ST_ADMIN);
            break;
        default:
            break;
    }
}

static void st_lockout(const sl_event_t *e) {
    switch (e->id) {
        case HSM_EVT_LOCKOUT_EXPIRE:
            transition(ST_LOCKED);
            break;
        case NAV_LOCK_REQ:
            ESP_LOGI(TAG, "Go lockout som tu panel trong nha");
            transition(ST_LOCKED);
            break;
        case SENSOR_EVT_AUTH_OK:
        case SENSOR_EVT_AUTH_FAIL:
            sl_buzz_fail();            // còn lockout: từ chối mọi xác thực
            break;
        default:
            break;
    }
}

static void st_admin(const sl_event_t *e) {
    switch (e->id) {
        case NAV_EXIT_ADMIN:
            transition(ST_LOCKED);
            break;

        case NAV_UNLOCK_REQ:
            do_unlock();
            sl_display_show_locked(false);
            autolock_start();   // chỉ chạy nếu AUTO và timeout > 0
            break;

        case HSM_EVT_AUTO_LOCK:
            if (s_autolock_left > 0) s_autolock_left--;
            if (s_autolock_left == 0) {
                lock_or_defer();
            } else if (s_screen_on) {
                sl_display_show_countdown(s_autolock_left);
            }
            break;
        
        case SENSOR_EVT_ENROLL_DONE:
        case SENSOR_EVT_ENROLL_FAIL:
            /* TODO: báo kết quả enroll lên màn admin */
            break;
        default:
            break;
    }
}

static void st_alarm(const sl_event_t *e) {
    switch (e->id) {
        case SENSOR_EVT_AUTH_OK:
            /* Chỉ ADMIN mới được tắt báo động bằng xác thực */
            if (is_admin_user(e->user_id)) {
                ESP_LOGI(TAG, "ADMIN tat bao dong");
                resolve_after_alarm();
            } else {
                sl_buzz_fail();        // user thường: không cho tắt
            }
            break;
        case NAV_LOCK_REQ:
            /* Nút khoá từ panel trong nhà: người đang ở trong, cho phép gỡ */
            resolve_after_alarm();
            break;
        default:
            break;
    }
}

/* ================================================================
 * XỬ LÝ SỰ KIỆN CỬA — gom một chỗ vì phản ứng khác nhau theo state
 * ================================================================ */
static void handle_door(const sl_event_t *e) {
    bool opened = (e->id == PERIPH_EVT_DOOR_OPENED);
    s_door_state = opened ? DOOR_OPEN : DOOR_CLOSED;

    if (opened) door_alarm_arm();      // bắt đầu đếm cửa-mở-quá-lâu (nếu bật)
    else        door_alarm_disarm();

    switch (s_state) {
        case ST_LOCKED:
            if (opened) {
                /* Chốt đang khoá mà cửa bật mở: nghi bị cạy/phá cửa.
                 * Có thể là chìa cơ hợp lệ nên chỉ báo động khi bật tamper. */
                const sl_settings_t *st = sl_settings_get();
                if (st && st->tamper_alarm_enabled) {
                    s_alarm_reason = EVT_TAMPER;
                    audit(EVT_TAMPER, 0xFF, 0);
                    transition(ST_ALARM);
                } else {
                    ESP_LOGW(TAG, "Cua mo trong khi LOCKED (chia co / tamper off)");
                }
            }
            break;

        case ST_UNLOCKED:
            if (!opened && s_pending_lock) {
                /* Đã hết giờ tự khoá từ trước, nay cửa vừa đóng -> khoá ngay */
                s_pending_lock = false;
                transition(ST_LOCKED);
            }
            break;
        
            case ST_ADMIN:
            if (!opened && s_pending_lock) {
                s_pending_lock = false;
                do_lock();
                sl_display_show_admin(true);
            }
            break;

        case ST_ALARM:
            /* Cửa đóng chỉ gỡ báo động nếu lý do là cửa-mở-quá-lâu.
             * Báo động tamper phải do ADMIN gỡ. */
            if (!opened && s_alarm_reason == EVT_DOOR_TIMEOUT) {
                resolve_after_alarm();
            }
            break;

        default:
            break;
    }
}

// Khi timer gọi hàm callback gửi sự kiện timeout cánh cửa
// Hàm này sẽ được gọi và chuyển sang alarm nếu như đang ở bật
// tự động khóa cửa và cửa chưa đóng
static void handle_door_timeout(void) {
    if (s_door_state != DOOR_OPEN) return;     // cửa đã đóng trước khi hết giờ
    if (s_state == ST_ALARM) return;           // đang báo động rồi
    if (s_door_mode != DOOR_MODE_AUTO) {       // HOLD: cố ý giữ mở
        ESP_LOGI(TAG, "HOLD: bo qua door-timeout");
        return;
    }
    const sl_settings_t *st = sl_settings_get();
    if (st && !st->door_open_alarm_enabled) return;
    s_alarm_reason = EVT_DOOR_TIMEOUT;
    audit(EVT_DOOR_TIMEOUT, 0xFF, 0);
    transition(ST_ALARM);
}

/* ================================================================
 * DISPATCH — gồm nhóm sự kiện áp dụng cho mọi state
 * ================================================================ */
static void hsm_dispatch(const sl_event_t *e) {
    /* 1) Đổi chế độ cửa: chỉ là cấu hình, áp dụng ở mọi state */
    if (e->id == NAV_SET_DOOR_MODE) {
        s_door_mode = (sl_door_mode_t)e->user_id;
        ESP_LOGI(TAG, "door mode -> %s",
                 s_door_mode == DOOR_MODE_HOLD ? "HOLD" : "AUTO");
        if (s_state == ST_UNLOCKED) autolock_start();   // HOLD sẽ tự dừng timer
        return;
    }

    /* 2) Ngủ / thức màn hình: trực giao với trạng thái khoá.
     * Power module tự quản POWER_SLEEP/ACTIVE; HSM chỉ bật tắt màn hình.*/
    if (e->id == PERIPH_EVT_PIR_DETECTED) {
        s_screen_on = true;
        sl_display_set_power(true);
        if (s_state == ST_UNLOCKED && s_autolock_left > 0)
            sl_display_show_countdown(s_autolock_left); 
        return;
    }
    if (e->id == PERIPH_EVT_SLEEP_TIMEOUT) {
        if (s_state != ST_ALARM && s_state != ST_ADMIN) {
            s_screen_on = false;
            sl_display_set_power(false);
        }
        return;
    }

    /* 3) Sự kiện cửa thật : xử lý tập trung */
    if (e->id == PERIPH_EVT_DOOR_OPENED || e->id == PERIPH_EVT_DOOR_CLOSED) {
        handle_door(e);
        return;
    }
    if (e->id == PERIPH_EVT_DOOR_TIMEOUT) {
        handle_door_timeout();
        return;
    }

    /* 4) Tamper: vào báo động từ bất kỳ state nào */
    if (e->id == PERIPH_EVT_TAMPER) {
        s_alarm_reason = EVT_TAMPER;
        audit(EVT_TAMPER, 0xFF, 0);
        transition(ST_ALARM);
        return;
    }
    

    /* 5) Còn lại: theo state hiện tại */
    switch (s_state) {
        case ST_LOCKED:   st_locked(e);   break;
        case ST_UNLOCKED: st_unlocked(e); break;
        case ST_LOCKOUT:  st_lockout(e);  break;
        case ST_ADMIN:    st_admin(e);    break;
        case ST_ALARM:    st_alarm(e);    break;
    }
}

//Task xử lý các event của toàn bộ trạng thái máy
static void hsm_task(void *arg) {
    (void)arg;
    ESP_LOGI(TAG, "[hsm_task] started in state %s", st_name(s_state));
    sl_event_t e;
    for (;;) {
        if (xQueueReceive(s_q, &e, portMAX_DELAY) == pdTRUE) {
            hsm_dispatch(&e);
        }
    }
}

/* ================================================================
 * STATE KHỞI ĐẦU — fail-safe LOCKED, trừ khi còn đang lockout
 * ================================================================ */
static void enter_initial(void) {
    sl_sysstate_t ss;
    uint32_t now = _now();
    s_state = ST_LOCKED;

    if (sl_sysstate_load(&ss) == SL_OK) {
        if (ss.is_locked_out && ss.lockout_until > now) {
            s_fail_count   = ss.global_fail_count;
            s_lockout_secs = (uint16_t)(ss.lockout_until - now);  // nạp lại thời gian CÒN LẠI
            s_state        = ST_LOCKOUT;
        } else if (ss.is_locked_out) {
            ss.is_locked_out = false;        // lockout đã hết khi mất điện -> dọn cờ
            ss.global_fail_count = 0;
            sl_sysstate_save(&ss);
        }
    }

    state_enter(s_state);
    audit(EVT_BOOT, 0xFF, 0);
}

/* ================================================================
 * PUBLIC: init + task
 * ================================================================ */
//Hàm khởi tạo chung cho HSM; khởi tạo các timer; khởi tại queue nhận event; lấy một số biến cài đặt hệ thống
// Ví dụ như thời gian tự động khóa; trạng thái đóng mở của cánh cửa; load trạng thái cũ của cánh cửa; vào lockout
// nếu vẫn chưa hết thời gian khóa; còn nếu hết rồi thì vào locked
esp_err_t sl_hsm_init(QueueHandle_t evt_queue) {
    if (!evt_queue) return ESP_ERR_INVALID_ARG;
    s_q = evt_queue;

    s_autolock_tmr = xTimerCreate("autolock", pdMS_TO_TICKS(1000), pdTRUE,  NULL, cb_autolock);
    s_lockout_tmr  = xTimerCreate("lockout",  pdMS_TO_TICKS(1000), pdFALSE, NULL, cb_lockout);
    s_door_tmr     = xTimerCreate("door",     pdMS_TO_TICKS(1000), pdFALSE, NULL, cb_door);
    if (!s_autolock_tmr || !s_lockout_tmr || !s_door_tmr) {
        ESP_LOGE(TAG, "timer create failed");
        return ESP_ERR_NO_MEM;
    }
    const sl_settings_t *st0 = sl_settings_get();
    s_autolock_secs = st0 ? st0->auto_lock_timeout_sec : 30;

    /* Nạp trạng thái cửa hiện tại từ power (power init chạy trước HSM) */
    s_door_state = sl_door_get_state();

    enter_initial();
    ESP_LOGI(TAG, "HSM init OK (state=%s)", st_name(s_state));
    return ESP_OK;
}

// Tạo task xử lý event toàn hệ thống
void sl_hsm_start_task(void) {
    xTaskCreate(hsm_task, "hsm", 4096, NULL, 4, NULL);
}

/* ================================================================
 * PUBLIC: truy vấn + lệnh (chỉ đẩy event)
 * ================================================================ */
sl_hsm_state_t sl_hsm_get_state(void)     { return s_state; }
sl_door_mode_t sl_hsm_get_door_mode(void) { return s_door_mode; }
uint16_t sl_hsm_get_autolock_secs(void) { return s_autolock_secs; }
bool sl_hsm_get_screen_state(){ return s_screen_on;}

void sl_hsm_set_autolock_secs(uint16_t secs) {
    s_autolock_secs = secs;
    const sl_settings_t *cur = sl_settings_get();
    if (cur) {
        sl_settings_t st = *cur;
        st.auto_lock_timeout_sec = (uint8_t)secs;
        sl_settings_save(&st);   // nhớ qua reboot
    }
}



void sl_hsm_set_door_mode(sl_door_mode_t mode) { post(NAV_SET_DOOR_MODE, (uint8_t)mode); }
void sl_hsm_request_unlock(void)               { post(NAV_UNLOCK_REQ, 0xFF); }
void sl_hsm_request_lock(void)                 { post(NAV_LOCK_REQ, 0xFF); }
void sl_hsm_enter_admin(void)                  { post(NAV_ENTER_ADMIN, 0xFF); }
void sl_hsm_exit_admin(void)                   { post(NAV_EXIT_ADMIN, 0xFF); }

/* ================================================================
 * SEAM HIỂN THỊ — weak no-op, adapter LVGL sẽ override
 * ================================================================ */
__attribute__((weak)) void sl_display_show_locked(bool locked)       { (void)locked; }
__attribute__((weak)) void sl_display_show_granted(const char *name) { (void)name; }
__attribute__((weak)) void sl_display_show_fail(auth_method_t m)     { (void)m; }
__attribute__((weak)) void sl_display_show_lockout(uint32_t until)   { (void)until; }
__attribute__((weak)) void sl_display_show_admin(bool on)            { (void)on; }
__attribute__((weak)) void sl_display_show_alarm(bool on)            { (void)on; }
__attribute__((weak)) void sl_display_show_pin(const char *masked)   { (void)masked; }
__attribute__((weak)) void sl_display_set_power(bool on)             { (void)on; }
__attribute__((weak)) void sl_display_show_countdown(uint16_t secs_left) { (void)secs_left; }
__attribute__((weak)) void sl_display_show_wait_close(void)             { }