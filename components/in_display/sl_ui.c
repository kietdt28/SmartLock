#include "sl_ui.h"
#include <string.h>
#include <stdio.h>
#include "esp_log.h"
#include "sl_hsm.h"
#include "esp_lvgl_port.h"
#include "sl_iristest.h"
#include "sl_power.h"


/*=======================================
Vẽ màu, cài phông chữ cho màn hình
========================================*/
#define COL_BG       lv_color_hex(0x0A1020)    
#define COL_PANEL    lv_color_hex(0x162038)    
#define COL_PRIMARY  lv_color_hex(0x1E78D7)    
#define COL_ACCENT   lv_color_hex(0x7E57C2)    
#define COL_DANGER   lv_color_hex(0xEF5350)    
#define COL_WARN     lv_color_hex(0x9575CD)    
#define COL_TEXT     lv_color_hex(0xFFFFFF)    
#define COL_SUBTLE   lv_color_hex(0x93A1B5)   


#if LV_FONT_MONTSERRAT_28
    #define FONT_BIG   &lv_font_montserrat_28
#else
    #define FONT_BIG   &lv_font_montserrat_14
#endif
#if LV_FONT_MONTSERRAT_20
    #define FONT_TITLE &lv_font_montserrat_20
#else
    #define FONT_TITLE &lv_font_montserrat_14
#endif
#define FONT_BODY      &lv_font_montserrat_14

static int s_pending_fp_slot = -1;

/* ── Internal state ── */
static lv_obj_t   *s_time_lbl  = NULL;
static lv_obj_t   *s_date_lbl  = NULL;
static lv_obj_t   *s_wifi_lbl   = NULL;
static lv_obj_t   *s_ble_lbl    = NULL;
static lv_obj_t   *s_ble_strike = NULL;
static lv_obj_t   *s_cam_view  = NULL;
static lv_obj_t   *s_lock_pill = NULL;
static lv_obj_t   *s_lock_lbl  = NULL;
static lv_obj_t   *s_main_btn  = NULL;     /* nút hành động chính: UNLOCK / LOCK / SILENCE */
static lv_obj_t   *s_main_lbl  = NULL;
static lv_timer_t *s_clock_tmr = NULL;

static lv_obj_t   *s_kb         = NULL;     /* keyboard (add member)   */
static lv_obj_t   *s_member_ta  = NULL;     /* member name field       */

static lv_obj_t   *s_pin_dots   = NULL;     /* PIN display             */
static char        s_pin[9]     = {0};
static uint8_t     s_pin_len    = 0;
typedef enum { PIN_GATE, PIN_SET_NEW, PIN_SET_MEMBER } pin_purpose_t;
static pin_purpose_t s_pin_purpose = PIN_GATE;

static int       s_edit_user_id = -1;     /* member being enrolled (-1 = none) */
static char      s_edit_name[32] = {0};
static lv_obj_t *s_role_sw       = NULL;  /* Admin-role switch (add member)    */
static int       s_pending_del   = -1;    /* member id pending delete          */

static int         s_view_user_id      = -1;                /* member open in detail   */
static screen_id_t s_pin_member_return = SCREEN_ADD_MEMBER; /* where PIN entry returns */

/* Ô báo tiến trình enroll (vân tay + thẻ) */
static lv_obj_t   *s_enroll_box = NULL;
static lv_obj_t   *s_enroll_lbl = NULL;
static bool s_admin_active = false; 

/* Forward decls */
static void build_iris_test(lv_obj_t *scr);
static void build_home(lv_obj_t *scr);
static void build_pin_entry(lv_obj_t *scr);
static void build_settings(lv_obj_t *scr);
static void build_member_info(lv_obj_t *scr);
static void build_member_detail(lv_obj_t *scr);
static void build_add_member(lv_obj_t *scr);
static void build_access_log(lv_obj_t *scr);
static void build_network(lv_obj_t *scr);
static void build_lock_settings(lv_obj_t *scr);
static void set_lock_pill(bool locked);
static void home_refresh_action(void);


// Hàm calll back trở về một màn hình bât kì
static void nav_back_cb(lv_event_t *e)
{
    screen_id_t target = (screen_id_t)(intptr_t)lv_event_get_user_data(e);
    ui_nav_to(target, LV_SCR_LOAD_ANIM_MOVE_RIGHT);
}

// Hàm tạo tiêu đề cho mỗi trang màn hình
static void make_header(lv_obj_t *scr, const char *title, int back_target)
{
    lv_obj_t *bar = lv_obj_create(scr);
    lv_obj_set_size(bar, UI_W, 40);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_style_bg_color(bar, COL_PANEL, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 4, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    if (back_target >= 0) {
        lv_obj_t *btn = lv_btn_create(bar);
        lv_obj_set_size(btn, 34, 30);
        lv_obj_align(btn, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_set_style_bg_color(btn, COL_ACCENT, 0);
        lv_obj_set_style_shadow_width(btn, 0, 0);
        lv_obj_t *l = lv_label_create(btn);
        lv_label_set_text(l, LV_SYMBOL_LEFT);
        lv_obj_center(l);
        lv_obj_add_event_cb(btn, nav_back_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)back_target);
    }
    lv_obj_t *t = lv_label_create(bar);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_color(t, COL_TEXT, 0);
    lv_obj_set_style_text_font(t, FONT_TITLE, 0);
    lv_obj_center(t);
}


// Wrap tạo các button dùng để tạo button gán hàm callback
static lv_obj_t *make_btn(lv_obj_t *parent, const char *txt, lv_color_t col,
                          lv_event_cb_t cb, void *ud)
{
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_set_style_bg_color(btn, col, 0);
    lv_obj_set_style_radius(btn, 8, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_color(l, COL_TEXT, 0);
    lv_obj_set_style_text_font(l, FONT_BODY, 0);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, ud);
    return btn;
}

static void toast_del_cb(lv_timer_t *t)
{ lv_obj_t *o = (lv_obj_t *)t->user_data; if (o) lv_obj_del(o); }

//Hàm hiển thị thông điêọ
static void ui_toast(const char *msg, lv_color_t col)
{
    lv_obj_t *box = lv_obj_create(lv_layer_top());
    lv_obj_set_size(box, 210, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(box, col, 0);
    lv_obj_set_style_radius(box, 8, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 10, 0);
    lv_obj_align(box, LV_ALIGN_BOTTOM_MID, 0, -16);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *l = lv_label_create(box);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, 190);
    lv_label_set_text(l, msg);
    lv_obj_set_style_text_color(l, lv_color_white(), 0);
    lv_obj_set_style_text_font(l, FONT_BODY, 0);
    lv_timer_t *tm = lv_timer_create(toast_del_cb, 1800, box);
    lv_timer_set_repeat_count(tm, 1);
}


// Hiển thị các quá trình đăng kí mống mắt, vân tay, thẻ từ, để người dùng dễ theo dõi
static void enroll_overlay_show(const char *msg)
{
    if (!s_enroll_box) {
        s_enroll_box = lv_obj_create(lv_layer_top());
        lv_obj_set_size(s_enroll_box, 200, 120);
        lv_obj_center(s_enroll_box);
        lv_obj_set_style_bg_color(s_enroll_box, COL_PANEL, 0);
        lv_obj_set_style_border_color(s_enroll_box, COL_ACCENT, 0);
        lv_obj_set_style_border_width(s_enroll_box, 1, 0);
        lv_obj_set_style_radius(s_enroll_box, 10, 0);
        lv_obj_clear_flag(s_enroll_box, LV_OBJ_FLAG_SCROLLABLE);

        lv_obj_t *title = lv_label_create(s_enroll_box);
        lv_label_set_text(title, LV_SYMBOL_OK "  Enroll");
        lv_obj_set_style_text_color(title, COL_TEXT, 0);
        lv_obj_set_style_text_font(title, FONT_BODY, 0);
        lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 0);

        s_enroll_lbl = lv_label_create(s_enroll_box);
        lv_label_set_long_mode(s_enroll_lbl, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(s_enroll_lbl, 170);
        lv_obj_set_style_text_color(s_enroll_lbl, COL_PRIMARY, 0);
        lv_obj_set_style_text_font(s_enroll_lbl, FONT_TITLE, 0);
        lv_obj_set_style_text_align(s_enroll_lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(s_enroll_lbl, LV_ALIGN_CENTER, 0, 12);
    }
    if (s_enroll_lbl) lv_label_set_text(s_enroll_lbl, msg);
    lv_obj_move_foreground(s_enroll_box);
}

// Xóa ô thông báo đang hiển thị
static void enroll_overlay_hide(void)
{
    if (s_enroll_box) {
        lv_obj_del(s_enroll_box);
        s_enroll_box = NULL;
        s_enroll_lbl = NULL;
    }
}
// Gửi event unlock đến HSM 
static void do_unlock(void)
{
    ui_hook_unlock_now();
    ui_nav_to(SCREEN_HOME,LV_SCR_LOAD_ANIM_NONE);

    ui_toast("Door unlocked", COL_PRIMARY);
    set_lock_pill(ui_hook_is_locked());
}
// Gửi event Lock đến HSM
static void do_lock(void)
{
    ui_hook_lock_now();
    ui_nav_to(SCREEN_HOME,LV_SCR_LOAD_ANIM_NONE);
    ui_toast("Door locked", COL_PRIMARY);
    set_lock_pill(ui_hook_is_locked());
}

// Hỏi lại xem có chắc chắn mở khóa không
static void confirm_unlock_cb(lv_event_t *e)
{
    lv_obj_t *mb = lv_event_get_current_target(e);
    const char *t = lv_msgbox_get_active_btn_text(mb);
    if (t && strcmp(t, "Unlock") == 0) do_unlock();
    lv_msgbox_close(mb);
}

//Hỏi lại xem có chắc chắn khóa không
static void confirm_lock_cb(lv_event_t *e)
{
    lv_obj_t *mb = lv_event_get_current_target(e);
    const char *t = lv_msgbox_get_active_btn_text(mb);
    if (t && strcmp(t, "Lock") == 0) do_lock();
    lv_msgbox_close(mb);
}


/* ════════════════════════════════════════════════════════════
Điều khiển chính của màn hình trong, xác định xem build màn hình nào
 * ════════════════════════════════════════════════════════════ */
void ui_nav_to(screen_id_t id, lv_scr_load_anim_t anim)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    if (id == SCREEN_HOME && s_admin_active) {
        s_admin_active = false;
        sl_hsm_exit_admin();
    }
    switch (id) {
        case SCREEN_HOME:          build_home(scr);          break;
        case SCREEN_ADMIN_PIN:     s_pin_purpose = PIN_GATE;
                                   build_pin_entry(scr);     break;
        case SCREEN_SET_PIN:       build_pin_entry(scr);     break;
        case SCREEN_SETTINGS:      build_settings(scr);      break;
        case SCREEN_MEMBER_INFO:   build_member_info(scr);   break;
        case SCREEN_MEMBER_DETAIL: build_member_detail(scr); break;
        case SCREEN_ADD_MEMBER:    build_add_member(scr);    break;
        case SCREEN_ACCESS_LOG:    build_access_log(scr);    break;
        case SCREEN_NETWORK:       build_network(scr);       break;
        case SCREEN_LOCK_SETTINGS: build_lock_settings(scr); break;
        case SCREEN_IRIS_TEST:     build_iris_test(scr);     break;
        default:                   build_home(scr);          break;
    }
    lv_scr_load_anim(scr, anim, 200, 0, true);   /* auto-del old screen */
}   

/* ════════════════════════════════════════════════════════════
 *  HOME
 * ════════════════════════════════════════════════════════════ */

// Kiểm tra trạng thái khóa cửa và build nút tương ứng (Mở nếu đang đóng/ Đóng nếu đang mở)
static void set_lock_pill(bool locked)
{
    if (!s_lock_pill || !s_lock_lbl) return;
    lv_label_set_text(s_lock_lbl, locked ? LV_SYMBOL_OK "  Locked"
                                         : LV_SYMBOL_WARNING "  Unlocked");
    lv_obj_set_style_bg_color(s_lock_pill, locked ? COL_PANEL : COL_WARN, 0);
    lv_obj_set_style_text_color(s_lock_lbl, locked ? COL_SUBTLE
                                                   : COL_TEXT, 0);
}


//Kiểm tra các kết nối và hiển thị lên màn hình 
static void update_net_icons(void)
{
    bool ble  = ui_hook_ble_connected();
    bool wifi = ui_hook_wifi_connected();
    if (s_ble_lbl)
        lv_obj_set_style_text_color(s_ble_lbl, ble ? COL_PRIMARY : COL_SUBTLE, 0);
    if (s_ble_strike)
        (ble ? lv_obj_add_flag : lv_obj_clear_flag)(s_ble_strike, LV_OBJ_FLAG_HIDDEN);
    if (s_wifi_lbl)
        (wifi ? lv_obj_clear_flag : lv_obj_add_flag)(s_wifi_lbl, LV_OBJ_FLAG_HIDDEN);
}


// Callback của timer LVGL gọi để cập nhật các trạng thái cần hiển thị trên màn hình chính
static void home_clock_cb(lv_timer_t *t)
{
    (void)t;
    char tb[16] = {0}, db[40] = {0};
    ui_hook_get_datetime(tb, sizeof tb, db, sizeof db);
    if (s_time_lbl) lv_label_set_text(s_time_lbl, tb);
    if (s_date_lbl) lv_label_set_text(s_date_lbl, db);
    update_net_icons();
    set_lock_pill(ui_hook_is_locked());      /* keep badge in sync */
    home_refresh_action();                   /* nút chính bám trạng thái thực tế */
}

// Xóa các trạng thái của màn hình chính (khi cần build màn hình mới)
static void home_del_cb(lv_event_t *e)
{
    (void)e;
    if (s_clock_tmr) { lv_timer_del(s_clock_tmr); s_clock_tmr = NULL; }
    s_time_lbl = s_date_lbl = NULL;
    s_wifi_lbl = s_ble_lbl = s_ble_strike = NULL;
    s_cam_view = s_lock_pill = s_lock_lbl = NULL;
    s_main_btn = s_main_lbl = NULL;
}

/*Hàm callback của nútbấm để tắt bật, các trạng thái; hoặc đóng mở 
cánh cửa tùy thuộc vào tình hình thực tế của cửa hiện tại*/
static void on_main_action_clicked(lv_event_t *e)
{
    (void)e;
    sl_hsm_state_t st = sl_hsm_get_state();
    if (st == ST_ALARM) {
        sl_hsm_request_lock();
        ui_toast("Alarm silenced", COL_PRIMARY);
        return;
    }
    if (st == ST_LOCKOUT) {
        sl_hsm_request_lock();
        ui_toast("Lockout cleared", COL_PRIMARY);
        return;
    }
    if (ui_hook_is_locked()) {
        static const char *btns[] = {"Cancel", "Unlock", ""};
        lv_obj_t *mb = lv_msgbox_create(NULL, "Unlock", "Open the door now?",
                                        btns, false);
        lv_obj_add_event_cb(mb, confirm_unlock_cb, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_center(mb);
    } else {
        static const char *btns[] = {"Cancel", "Lock", ""};
        lv_obj_t *mb = lv_msgbox_create(NULL, "Lock", "Close the door now?",
                                        btns, false);
        lv_obj_add_event_cb(mb, confirm_lock_cb, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_center(mb);
    }
}

// Cập nhật lại trạng thái của và hiển thị lên màn hình
static void home_refresh_action(void)
{
    if (!s_main_btn || !s_main_lbl) return;
    sl_hsm_state_t st = sl_hsm_get_state();
    if (st == ST_ALARM) {
        lv_label_set_text(s_main_lbl, LV_SYMBOL_BELL "  SILENCE ALARM");
        lv_obj_set_style_bg_color(s_main_btn, COL_DANGER, 0);
    } else if (st == ST_LOCKOUT) {
        lv_label_set_text(s_main_lbl, LV_SYMBOL_REFRESH "  EXIT LOCKOUT");
        lv_obj_set_style_bg_color(s_main_btn, COL_DANGER, 0);
    } else if (ui_hook_is_locked()) {
        lv_label_set_text(s_main_lbl, LV_SYMBOL_OK "  UNLOCK");
        lv_obj_set_style_bg_color(s_main_btn, COL_PRIMARY, 0);
    } else {
        lv_label_set_text(s_main_lbl, LV_SYMBOL_OK "  LOCK");
        lv_obj_set_style_bg_color(s_main_btn, COL_WARN, 0);
    }
}

// Hàm call back của nút setting trên màn hình chính
static void on_settings_clicked(lv_event_t *e)
{ (void)e; ui_nav_to(SCREEN_ADMIN_PIN, LV_SCR_LOAD_ANIM_MOVE_LEFT); }

// Hàm chính build màn hình Home
static void build_home(lv_obj_t *scr)
{
    /* Status bar */
    lv_obj_t *bar = lv_obj_create(scr);
    lv_obj_set_size(bar, UI_W, 28);
    lv_obj_set_pos(bar, 0, 0);
    lv_obj_set_style_bg_color(bar, COL_PANEL, 0);
    lv_obj_set_style_border_width(bar, 0, 0);
    lv_obj_set_style_radius(bar, 0, 0);
    lv_obj_set_style_pad_all(bar, 2, 0);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    s_time_lbl = lv_label_create(bar);
    lv_obj_set_style_text_color(s_time_lbl, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_time_lbl, FONT_BODY, 0);
    lv_obj_align(s_time_lbl, LV_ALIGN_LEFT_MID, 4, 0);

    s_date_lbl = lv_label_create(bar);
    lv_obj_set_style_text_color(s_date_lbl, COL_SUBTLE, 0);
    lv_obj_set_style_text_font(s_date_lbl, FONT_BODY, 0);
    lv_obj_center(s_date_lbl);

    //Wifi
    s_wifi_lbl = lv_label_create(bar);
    lv_label_set_text(s_wifi_lbl, LV_SYMBOL_WIFI);
    lv_obj_set_style_text_color(s_wifi_lbl, COL_SUBTLE, 0);
    lv_obj_align(s_wifi_lbl, LV_ALIGN_RIGHT_MID, -28, 0);

    //BLE
    s_ble_lbl = lv_label_create(bar);
    lv_label_set_text(s_ble_lbl, LV_SYMBOL_BLUETOOTH);
    lv_obj_align(s_ble_lbl, LV_ALIGN_RIGHT_MID, -6, 0);

    static lv_point_t strike[2] = {{222, 21}, {236, 6}};
    s_ble_strike = lv_line_create(bar);
    lv_line_set_points(s_ble_strike, strike, 2);
    lv_obj_set_style_line_color(s_ble_strike, COL_DANGER, 0);
    lv_obj_set_style_line_width(s_ble_strike, 2, 0);

    //Camera
    lv_obj_t *cam = lv_obj_create(scr);
    lv_obj_set_size(cam, UI_W - 12, 176);
    lv_obj_set_pos(cam, 6, 34);
    lv_obj_set_style_bg_color(cam, lv_color_black(), 0);
    lv_obj_set_style_border_color(cam, COL_ACCENT, 0);
    lv_obj_set_style_border_width(cam, 1, 0);
    lv_obj_set_style_radius(cam, 8, 0);
    lv_obj_clear_flag(cam, LV_OBJ_FLAG_SCROLLABLE);
    s_cam_view = cam;
    lv_obj_t *cl = lv_label_create(cam);
    lv_label_set_text(cl, LV_SYMBOL_IMAGE "  CAMERA");
    lv_obj_set_style_text_color(cl, COL_SUBTLE, 0);
    lv_obj_center(cl);

    //LockState
    s_lock_pill = lv_obj_create(scr);
    lv_obj_set_size(s_lock_pill, 140, 26);
    lv_obj_set_pos(s_lock_pill, (UI_W - 140) / 2, 216);
    lv_obj_set_style_radius(s_lock_pill, 13, 0);
    lv_obj_set_style_border_width(s_lock_pill, 0, 0);
    lv_obj_set_style_pad_all(s_lock_pill, 0, 0);
    lv_obj_clear_flag(s_lock_pill, LV_OBJ_FLAG_SCROLLABLE);
    s_lock_lbl = lv_label_create(s_lock_pill);
    lv_obj_set_style_text_font(s_lock_lbl, FONT_BODY, 0);
    lv_obj_center(s_lock_lbl);

    s_main_btn = lv_btn_create(scr);
    lv_obj_set_size(s_main_btn, UI_W - 12, 28);
    lv_obj_set_pos(s_main_btn, 6, 250);
    lv_obj_set_style_radius(s_main_btn, 8, 0);
    lv_obj_set_style_shadow_width(s_main_btn, 0, 0);
    s_main_lbl = lv_label_create(s_main_btn);
    lv_obj_set_style_text_color(s_main_lbl, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_main_lbl, FONT_BODY, 0);
    lv_obj_center(s_main_lbl);
    lv_obj_add_event_cb(s_main_btn, on_main_action_clicked, LV_EVENT_CLICKED, NULL);
    home_refresh_action();

    //Setting
    lv_obj_t *s = make_btn(scr, LV_SYMBOL_SETTINGS "  Settings",
                           COL_PANEL, on_settings_clicked, NULL);
    lv_obj_set_size(s, UI_W - 12, 28);
    lv_obj_set_pos(s, 6, 280);

    s_clock_tmr = lv_timer_create(home_clock_cb, 1000, NULL);
    home_clock_cb(NULL);
    lv_obj_add_event_cb(scr, home_del_cb, LV_EVENT_DELETE, NULL);
}

/* ═════════════════════════════════════
 *  PIN ENTRY (admin gate / set new PIN)
 * ═════════════════════════════════════*/

// Cập nhật lại số phím đã nhập
static void pin_refresh_dots(void)
{
    char dots[16] = {0};
    for (uint8_t i = 0; i < s_pin_len && i < 8; i++) dots[i] = '*';
    lv_label_set_text(s_pin_dots, s_pin_len ? dots : "_ _ _ _ _ _");
}

// Hàm callback khi một phím được nhập
static void pin_btnm_cb(lv_event_t *e)
{
    lv_obj_t *bm = lv_event_get_target(e);
    const char *txt = lv_btnmatrix_get_btn_text(bm,
                          lv_btnmatrix_get_selected_btn(bm));
    
    // lv_event_code_t code = lv_event_get_code(e);
    // uint16_t btn_id = lv_btnmatrix_get_selected_btn(bm);
    // ESP_LOGI("manhinh", "Event: %d, Btn: %d", code, btn_id); 
    static uint32_t last_click_time = 0;
    uint32_t now = lv_tick_get();

    // Bỏ qua nếu 2 click cách nhau < 400ms
    if (now - last_click_time < 400) return;
    last_click_time = now;

    if (!txt) return;

    if (strcmp(txt, LV_SYMBOL_BACKSPACE) == 0) {
        if (s_pin_len > 0) s_pin[--s_pin_len] = '\0';
    } else if (strcmp(txt, LV_SYMBOL_OK) == 0) {
        if (s_pin_len == 0) return;
        if (s_pin_purpose == PIN_GATE) {
            bool ok = ui_hook_check_admin_pin(s_pin);
            s_pin_len = 0; s_pin[0] = '\0'; pin_refresh_dots();
            if (ok) 
            {
                if (!s_admin_active) { 
                    s_admin_active = true; 
                    sl_hsm_enter_admin();
                }
                ui_nav_to(SCREEN_SETTINGS, LV_SCR_LOAD_ANIM_MOVE_LEFT);
            }
            else    ui_toast("Wrong PIN", COL_DANGER);
        } else if (s_pin_purpose == PIN_SET_NEW) {
            ui_hook_set_admin_pin(s_pin);
            s_pin_len = 0; s_pin[0] = '\0'; pin_refresh_dots();
            ui_toast("Admin PIN updated", COL_PRIMARY);
            ui_nav_to(SCREEN_LOCK_SETTINGS, LV_SCR_LOAD_ANIM_MOVE_RIGHT);
        } else { /* PIN_SET_MEMBER */
            if (s_edit_user_id >= 0) ui_hook_member_set_pin(s_edit_user_id, s_pin);
            s_pin_len = 0; s_pin[0] = '\0'; pin_refresh_dots();
            ui_toast("Member PIN set", COL_PRIMARY);
            ui_nav_to(s_pin_member_return, LV_SCR_LOAD_ANIM_MOVE_RIGHT);
        }
        return;
    } else if (s_pin_len < 8) {
        s_pin[s_pin_len++] = txt[0];
        s_pin[s_pin_len]   = '\0';
    }
    pin_refresh_dots();
}

// Build màn hình bàn phím (được sử dụng lại nhiều lần)
static void build_pin_entry(lv_obj_t *scr)
{
    const char *title; int back;
    switch (s_pin_purpose) {
        case PIN_GATE:       title = "Enter admin PIN";   back = SCREEN_HOME;          break;
        case PIN_SET_NEW:    title = "Set new admin PIN"; back = SCREEN_LOCK_SETTINGS; break;
        default:             title = "Set member PIN";    back = s_pin_member_return;  break;
    }
    make_header(scr, title, back);

    s_pin_len = 0; s_pin[0] = '\0';
    s_pin_dots = lv_label_create(scr);
    lv_obj_set_style_text_color(s_pin_dots, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_pin_dots, FONT_BIG, 0);
    lv_obj_align(s_pin_dots, LV_ALIGN_TOP_MID, 0, 56);
    pin_refresh_dots();

    static const char *map[] = {
        "1", "2", "3", "\n",
        "4", "5", "6", "\n",
        "7", "8", "9", "\n",
        LV_SYMBOL_BACKSPACE, "0", LV_SYMBOL_OK, ""
    };
    lv_obj_t *bm = lv_btnmatrix_create(scr);
    lv_btnmatrix_set_map(bm, map);
    lv_obj_set_size(bm, UI_W - 20, 180);
    lv_obj_align(bm, LV_ALIGN_BOTTOM_MID, 0, -10);
    lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bm, 0, 0);
    lv_obj_set_style_text_font(bm, FONT_TITLE, LV_PART_ITEMS);
    lv_obj_add_event_cb(bm, pin_btnm_cb, LV_EVENT_CLICKED, NULL);
    
}

/* ════════════════════════════════════════════════════════════
 *  SETTINGS MENU (Chứa các button đến các trang con)
 * ════════════════════════════════════════════════════════════ */
// Hàm call back khi vào member (xem từng thành viên)
static void on_member(lv_event_t *e){ (void)e; ui_nav_to(SCREEN_MEMBER_INFO,  LV_SCR_LOAD_ANIM_MOVE_LEFT); }

//Hàm callback khi vào thêm thành viên
static void on_add(lv_event_t *e)   { (void)e; s_edit_user_id = -1; s_edit_name[0] = '\0';
                                      ui_nav_to(SCREEN_ADD_MEMBER, LV_SCR_LOAD_ANIM_MOVE_LEFT); }

// Hàm call back khi vào xem log
static void on_log(lv_event_t *e)   { (void)e; ui_nav_to(SCREEN_ACCESS_LOG,   LV_SCR_LOAD_ANIM_MOVE_LEFT); }

//Hàm call back khi vào màn hình cài đặt mạng (chỉ hiện thị chưa dùng được)
static void on_net(lv_event_t *e)   { (void)e; ui_nav_to(SCREEN_NETWORK,      LV_SCR_LOAD_ANIM_MOVE_LEFT); }

// Hàm callback vào trong cài đặt trạng thái cửa
static void on_lockset(lv_event_t *e){(void)e; ui_nav_to(SCREEN_LOCK_SETTINGS,LV_SCR_LOAD_ANIM_MOVE_LEFT); }

// Hàm callback để về màn hình chính
static void on_logout(lv_event_t *e){ (void)e; ui_nav_to(SCREEN_HOME,         LV_SCR_LOAD_ANIM_MOVE_RIGHT); }

// Hàm call back để vào màn hình test mống mắt
static void on_iristest(lv_event_t *e){ (void)e; ui_nav_to(SCREEN_IRIS_TEST, LV_SCR_LOAD_ANIM_MOVE_LEFT); }

// Hàm call back này để reset các ngoại vi
static void reset_confirm_cb(lv_event_t *e)
{
    lv_obj_t *mb = lv_event_get_current_target(e);
    const char *t = lv_msgbox_get_active_btn_text(mb);
    bool go = (t && strcmp(t, "Reset") == 0);
    lv_msgbox_close(mb);
    if (go) {
        bool ok = ui_hook_reset_system();
        ui_toast(ok ? "Peripherals reset OK" : "Reset: some errors",
                 ok ? COL_PRIMARY : COL_DANGER);
    }
}

static void on_reset_system(lv_event_t *e)
{
    (void)e;
    static const char *btns[] = {"Cancel", "Reset", ""};
    lv_obj_t *mb = lv_msgbox_create(NULL, "Reset system",
                                    "Re-init peripherals (FP / Card / Keypad)?",
                                    btns, false);
    lv_obj_add_event_cb(mb, reset_confirm_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_center(mb);
}


//Hiển thị các List trong từng mục  (Ví dụ System: thì có Network; Lock; Rest..; Logout)
static lv_obj_t *menu_list(lv_obj_t *scr)
{
    lv_obj_t *list = lv_list_create(scr);
    lv_obj_set_size(list, UI_W, UI_H - 40);
    lv_obj_set_pos(list, 0, 40);
    lv_obj_set_style_bg_color(list, COL_BG, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    return list;
}


// Build màn hình setting gán các call back ở bên trên
static void build_settings(lv_obj_t *scr)
{
    make_header(scr, "Settings", SCREEN_HOME);
    lv_obj_t *list = menu_list(scr);

    lv_list_add_text(list, "Management");
    lv_obj_add_event_cb(lv_list_add_btn(list, LV_SYMBOL_LIST, "Members"),
                        on_member, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(lv_list_add_btn(list, LV_SYMBOL_PLUS, "Add member"),
                        on_add, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(lv_list_add_btn(list, LV_SYMBOL_FILE, "Access log"),
                        on_log, LV_EVENT_CLICKED, NULL);

    lv_list_add_text(list, "System");
    lv_obj_add_event_cb(lv_list_add_btn(list, LV_SYMBOL_WIFI, "Network (WiFi / BLE)"),
                        on_net, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(lv_list_add_btn(list, LV_SYMBOL_SETTINGS, "Lock settings"),
                        on_lockset, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(lv_list_add_btn(list, LV_SYMBOL_REFRESH, "Reset system"),
                        on_reset_system, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(lv_list_add_btn(list, LV_SYMBOL_POWER, "Log out"),
                        on_logout, LV_EVENT_CLICKED, NULL);

    lv_list_add_text(list, "Test");
    lv_obj_add_event_cb(lv_list_add_btn(list, LV_SYMBOL_IMAGE, "Iris test"),
                        on_iristest, LV_EVENT_CLICKED, NULL);
}

/* ════════════════
 *  TEST_IRIS
 * ════════════════*/
#define IRIS_MAX_ROWS 16
static int       s_iris_sel[2] = { -1, -1 };
static lv_obj_t *s_iris_btn[IRIS_MAX_ROWS];
static lv_obj_t *s_iris_run_btn = NULL;


// Làm nổi bật ảnh được nhấn
static void iris_paint(void)
{
    bool ready = (s_iris_sel[0] >= 0 || s_iris_sel[1] >= 0);   /* 1 hoặc 2 ảnh */
    if (s_iris_run_btn)
        lv_obj_set_style_bg_color(s_iris_run_btn, ready ? COL_PRIMARY : COL_PANEL, 0);
    int n = sl_iristest_count();
    for (int i = 0; i < n && i < IRIS_MAX_ROWS; i++) {
        if (!s_iris_btn[i]) continue;
        bool sel = (s_iris_sel[0] == i || s_iris_sel[1] == i);
        lv_obj_set_style_bg_color(s_iris_btn[i], sel ? COL_PRIMARY : COL_PANEL, 0);
        lv_obj_set_style_bg_opa(s_iris_btn[i], sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

// Hàm call back khi một ảnh được nhấn và làm nổi bật lên
static void iris_row_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if      (s_iris_sel[0] == idx) { s_iris_sel[0] = s_iris_sel[1]; s_iris_sel[1] = -1; }
    else if (s_iris_sel[1] == idx) { s_iris_sel[1] = -1; }
    else if (s_iris_sel[0] < 0)    { s_iris_sel[0] = idx; }
    else if (s_iris_sel[1] < 0)    { s_iris_sel[1] = idx; }
    else { s_iris_sel[0] = s_iris_sel[1]; s_iris_sel[1] = idx; }
    iris_paint();
}

// Chạy phân đoạn nếu chỉ có 1; chạy so khớp nếu 2 ảnh được chọn (Hiển thị và gọi hàm "sl_iristest_run_async" bên test_iris )
static void iris_run_cb(lv_event_t *e)
{
    (void)e;
    int a = s_iris_sel[0], b = s_iris_sel[1];
    if (a < 0 && b < 0) { ui_toast("Chon it nhat 1 anh", COL_WARN); return; }
    if (a < 0) { a = b; b = -1; }            /* chỉ 1 ảnh -> dồn về a */

    bool ok = sl_iristest_run_async(a, b);    /* b = -1 nghĩa là chỉ phân đoạn */
    ui_toast(ok ? (b < 0 ? "Phan doan 1 anh..." : "Dang chay so khop...")
                : "Dang ban hoac loi",
             ok ? COL_PRIMARY : COL_DANGER);
}



//Hàm callback để xem ảnh giải mã (mục đích debug xem code có đọc được đúng ảnh không)
static void iris_view_cb(lv_event_t *e)
{
    (void)e;
    int idx = (s_iris_sel[0] >= 0) ? s_iris_sel[0] : s_iris_sel[1];
    if (idx < 0) { ui_toast("Chon 1 anh de xem", COL_WARN); return; }
    bool ok = sl_iristest_view_async(idx);
    ui_toast(ok ? "Dang giai ma de xem..." : "Dang ban hoac loi",
             ok ? COL_PRIMARY : COL_DANGER);
}

// Xóa gán các hàng ảnh; để ảnh được hiển thị đúng cách khi out ra vào lại trang này
static void iris_scr_del_cb(lv_event_t *e)
{
    (void)e;
    s_iris_run_btn = NULL;
    for (int i = 0; i < IRIS_MAX_ROWS; i++) s_iris_btn[i] = NULL;
}

// Hàm call back của tìm ảnh trong database
static void iris_find_cb(lv_event_t *e)
{
    (void)e;
    int idx = (s_iris_sel[0] >= 0) ? s_iris_sel[0] : s_iris_sel[1];
    if (idx < 0) { ui_toast("Chon 1 anh truoc", COL_DANGER); return; }
 
    if (sl_iris_identify_async(idx)) ui_toast("Dang tim trong database...", COL_PRIMARY);
    else                             ui_toast("Dang ban, thu lai sau", COL_DANGER);
}


// Build màn hình chính của test mống mắt
static void build_iris_test(lv_obj_t *scr)
{
    make_header(scr, "Iris test", SCREEN_SETTINGS);
    lv_obj_add_event_cb(scr, iris_scr_del_cb, LV_EVENT_DELETE, NULL);

    s_iris_sel[0] = s_iris_sel[1] = -1;
    for (int i = 0; i < IRIS_MAX_ROWS; i++) s_iris_btn[i] = NULL;

    int n = sl_iristest_count();
    if (n < 2) {
        lv_obj_t *l = lv_label_create(scr);
        lv_label_set_text(l, "Can it nhat 2 anh JPG\ntrong /spiffs");
        lv_obj_set_style_text_color(l, COL_SUBTLE, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        return;
    }

    lv_obj_t *list = lv_list_create(scr);
    // lv_obj_set_size(list, UI_W, UI_H - 40 - 92);
    lv_obj_set_size(list, UI_W, UI_H - 40 - 140);
    
    lv_obj_set_pos(list, 0, 40);
    lv_obj_set_style_bg_color(list, COL_BG, 0);
    lv_obj_set_style_border_width(list, 0, 0);

    lv_list_add_text(list, "Chon 2 anh");
    for (int i = 0; i < n && i < IRIS_MAX_ROWS; i++) {
        lv_obj_t *b = lv_list_add_btn(list, LV_SYMBOL_IMAGE, sl_iristest_name(i));
        lv_obj_add_event_cb(b, iris_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        s_iris_btn[i] = b;
    }
    
    lv_obj_t *view_btn = make_btn(scr, LV_SYMBOL_EYE_OPEN "  Xem anh giai ma",
                                COL_PANEL, iris_view_cb, NULL);
    lv_obj_set_size(view_btn, UI_W - 16, 40);
    lv_obj_align(view_btn, LV_ALIGN_BOTTOM_MID, 0, -92);

    lv_obj_t *find_btn = make_btn(scr, LV_SYMBOL_LIST "  Tim trong database",
                                COL_ACCENT, iris_find_cb, NULL);
    lv_obj_set_size(find_btn, UI_W - 16, 40);
    lv_obj_align(find_btn, LV_ALIGN_BOTTOM_MID, 0, -48);

    s_iris_run_btn = make_btn(scr, LV_SYMBOL_PLAY "  Run test", COL_PANEL,
                                iris_run_cb, NULL);
    lv_obj_set_size(s_iris_run_btn, UI_W - 16, 40);
    lv_obj_align(s_iris_run_btn, LV_ALIGN_BOTTOM_MID, 0, -4);
    iris_paint();
}
/* ════════════════════════════════════════════════════════════
 *  MEMBER INFO
 * ════════════════════════════════════════════════════════════ */

 //Hàm call back khi bấm nút xác nhận xóa một thành viên
static void mem_del_confirm_cb(lv_event_t *e)
{
    lv_obj_t *mb = lv_event_get_current_target(e);
    const char *t = lv_msgbox_get_active_btn_text(mb);
    bool del = (t && strcmp(t, "Delete") == 0);
    lv_msgbox_close(mb);
    if (del && s_pending_del >= 0) 
    {
        ui_hook_member_delete(s_pending_del);
        ui_nav_to(SCREEN_MEMBER_INFO, LV_SCR_LOAD_ANIM_NONE);
        ui_toast("People removed", COL_PRIMARY);
    }   /* refresh list */

    s_pending_del = -1;
}

// Hàm call back khi nhấn vào xem thông tin chi tiết một thành viên
static void mem_click_cb(lv_event_t *e)
{
    s_view_user_id = (int)(intptr_t)lv_event_get_user_data(e);
    ui_nav_to(SCREEN_MEMBER_DETAIL, LV_SCR_LOAD_ANIM_MOVE_LEFT);
}


// Hàm build chính hiển thị danh sách các thành viên
static void build_member_info(lv_obj_t *scr)
{
    make_header(scr, "Members", SCREEN_SETTINGS);
    lv_obj_t *list = menu_list(scr);
    int n = ui_hook_member_count();
    if (n <= 0) { lv_list_add_text(list, "No members yet"); return; }
    for (int i = 0; i < n; i++) {
        lv_obj_t *b = lv_list_add_btn(list, LV_SYMBOL_OK, ui_hook_member_info(i));
        lv_obj_add_event_cb( b,mem_click_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)ui_hook_member_id(i));
    }
}

/* ════════════════════════════════════════════════════════════
 *  MEMBER DETAIL (view + edit one member)
 * ════════════════════════════════════════════════════════════ */

//Hàm đăng kí vân tay bên trong member detail
static void md_fp_enroll(lv_event_t *e)
{ (void)e; if (s_view_user_id < 0) return;
  ui_hook_enroll_fingerprint(s_view_user_id);
  enroll_overlay_show("Starting..."); }


// Đăng kí thẻ từ bên trong member Detail
static void md_card_enroll(lv_event_t *e)
{ (void)e; if (s_view_user_id < 0) return;
  ui_hook_enroll_card(s_view_user_id);
  enroll_overlay_show("Tap card on reader..."); }


// Xóa card bên trong member detail
static void confirm_rm_card(lv_event_t *e)
{
    lv_obj_t *mb = lv_event_get_current_target(e);
    const char *t = lv_msgbox_get_active_btn_text(mb);
    if (t && strcmp(t, "Accept") == 0)
    {
        ui_hook_member_remove_card(s_view_user_id);
        ui_toast("Card removed", COL_PRIMARY);
    }
    else
    {
        ui_toast("Card didn't remove", COL_PRIMARY);
    }
    lv_msgbox_close(mb);
    ui_nav_to(SCREEN_MEMBER_DETAIL, LV_SCR_LOAD_ANIM_NONE);
}

// Hàm này nhấn vào sẽ hiển thị lên có chắc chắn xóa hay không chống ấn nhầm
static void on_remove_card_clicked(lv_event_t *e)
{ (void)e; if (s_view_user_id < 0) return;

    static const char *btns[] = {"Cancel", "Accept", ""};
    lv_obj_t *mb = lv_msgbox_create(NULL, "Remove", "Do you actually remove now?",
                                    btns, false);
    lv_obj_add_event_cb(mb, confirm_rm_card, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_center(mb);
}

//Cài đặt mã pin cho thành viên
static void md_pin_set(lv_event_t *e)
{ (void)e; if (s_view_user_id < 0) return;
  s_edit_user_id      = s_view_user_id;
  s_pin_member_return = SCREEN_MEMBER_DETAIL;
  s_pin_purpose       = PIN_SET_MEMBER;
  ui_nav_to(SCREEN_SET_PIN, LV_SCR_LOAD_ANIM_MOVE_LEFT); }

//Hàm xóa mã Pin của thành viên
static void confirm_rm_pin(lv_event_t *e)
{
    lv_obj_t *mb = lv_event_get_current_target(e);
    const char *t = lv_msgbox_get_active_btn_text(mb);
    if (t && strcmp(t, "Accept") == 0)
    {
        ui_hook_member_remove_pin(s_view_user_id);
        ui_toast("Pin removed", COL_PRIMARY);
    }
    else
    {
        ui_toast("Pin didn't remove", COL_PRIMARY);
    }
    lv_msgbox_close(mb);
    ui_nav_to(SCREEN_MEMBER_DETAIL, LV_SCR_LOAD_ANIM_NONE);
}

//Hàm này để hiển thị lên màn hình xem có chắc chắn muốn  xóa hay không
static void on_remove_pin_clicked(lv_event_t *e)
{ (void)e; if (s_view_user_id < 0) return;
    static const char *btns[] = {"Cancel", "Accept", ""};
    lv_obj_t *mb = lv_msgbox_create(NULL, "Remove", "Do you actually remove now?",
                                    btns, false);
    lv_obj_add_event_cb(mb, confirm_rm_pin, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_center(mb);
}

// Xóa một thành viên
static void md_delete(lv_event_t *e)
{ (void)e;
  s_pending_del = s_view_user_id;
  static const char *btns[] = {"Cancel", "Delete", ""};
  lv_obj_t *mb = lv_msgbox_create(NULL, "Member", "Delete this member?", btns, false);
  lv_obj_add_event_cb(mb, mem_del_confirm_cb, LV_EVENT_VALUE_CHANGED, NULL);
  lv_obj_center(mb); }

// Hàm tạo các button chi tiết bên trong từng thành viên 
static void md_cred_block(lv_obj_t *box, const char *status, bool present,
                          const char *action_txt, lv_event_cb_t action_cb,
                          const char *remove_txt, lv_event_cb_t remove_cb)
{
    lv_obj_t *s = lv_label_create(box);
    lv_label_set_text(s, status);
    lv_obj_set_style_text_color(s, present ? COL_PRIMARY : COL_SUBTLE, 0);
    lv_obj_set_style_text_font(s, FONT_BODY, 0);

    lv_obj_t *a = make_btn(box, action_txt, COL_ACCENT, action_cb, NULL);
    lv_obj_set_width(a, UI_W - 24); lv_obj_set_height(a, 38);

    if (present && remove_cb) {
        lv_obj_t *r = make_btn(box, remove_txt, COL_PANEL, remove_cb, NULL);
        lv_obj_set_width(r, UI_W - 24); lv_obj_set_height(r, 34);
    }
}


// Các hàm đăng kí mống mắt
static lv_obj_t *s_iris_pick = NULL;
 
static void iris_pick_close(void)
{
    if (s_iris_pick) { lv_obj_del(s_iris_pick); s_iris_pick = NULL; }
}
 
static void iris_pick_cancel_cb(lv_event_t *e) { (void)e; iris_pick_close(); }
 
static void iris_pick_item_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    int uid = s_view_user_id;
    iris_pick_close();
    if (uid < 0) return;
 
    if (sl_iris_enroll_async((uint8_t)uid, idx))
        enroll_overlay_show("Dang xu ly anh...");
    else
        ui_toast("Dang ban, thu lai sau", COL_DANGER);
}
 
// Button enroll mống mắt khi nhất vào nó sẽ quét ảnh trong spiffs với tên là "enr_Tenanhr.jpg", sau đó hiển thị lên
static void md_iris_enroll(lv_event_t *e)
{
    (void)e;
    if (s_view_user_id < 0) return;
 
    int n = sl_iris_enroll_count();
    if (n <= 0) { ui_toast("Khong co anh enr_*.jpg trong /spiffs", COL_DANGER); return; }
 
    iris_pick_close();
    s_iris_pick = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_iris_pick, UI_W - 20, UI_H - 80);
    lv_obj_center(s_iris_pick);
    lv_obj_set_style_bg_color(s_iris_pick, COL_PANEL, 0);
    lv_obj_set_style_border_color(s_iris_pick, COL_ACCENT, 0);
    lv_obj_set_style_border_width(s_iris_pick, 1, 0);
    lv_obj_set_style_radius(s_iris_pick, 10, 0);
    lv_obj_set_flex_flow(s_iris_pick, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(s_iris_pick, 8, 0);
 
    lv_obj_t *title = lv_label_create(s_iris_pick);
    lv_label_set_text(title, "Chon anh dang ky");
    lv_obj_set_style_text_color(title, COL_TEXT, 0);
    lv_obj_set_style_text_font(title, FONT_BODY, 0);
 
    lv_obj_t *list = lv_list_create(s_iris_pick);
    lv_obj_set_width(list, lv_pct(100));
    lv_obj_set_flex_grow(list, 1);
    lv_obj_set_style_bg_color(list, COL_BG, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    for (int i = 0; i < n; i++) {
        lv_obj_t *b = lv_list_add_btn(list, LV_SYMBOL_IMAGE, sl_iris_enroll_name(i));
        lv_obj_add_event_cb(b, iris_pick_item_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
 
    lv_obj_t *cancel = make_btn(s_iris_pick, LV_SYMBOL_CLOSE "  Huy",
                                COL_PANEL, iris_pick_cancel_cb, NULL);
    lv_obj_set_width(cancel, lv_pct(100));
    lv_obj_set_height(cancel, 36);
}

// Xác nhận xóa một mống mắt
static void confirm_rm_iris(lv_event_t *e)
{
    lv_obj_t *mb = lv_event_get_current_target(e);
    const char *t = lv_msgbox_get_active_btn_text(mb);
    if (t && strcmp(t, "Accept") == 0) {
        ui_hook_member_remove_iris(s_view_user_id);
        ui_toast("Iris removed", COL_PRIMARY);
    }
    lv_msgbox_close(mb);
    ui_nav_to(SCREEN_MEMBER_DETAIL, LV_SCR_LOAD_ANIM_NONE);
}

// Nút xóa mống mắt
static void on_remove_iris_clicked(lv_event_t *e)
{
    (void)e;
    if (s_view_user_id < 0) return;
    static const char *btns[] = { "Cancel", "Accept", "" };
    lv_obj_t *mb = lv_msgbox_create(NULL, "Remove", "Remove iris of this member?",
                                    btns, false);
    lv_obj_add_event_cb(mb, confirm_rm_iris, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_center(mb);
}

//Xác nhận một vân tay 
static void confirm_rm_one_fp(lv_event_t *e)
{
    lv_obj_t *mb = lv_event_get_current_target(e);
    const char *t = lv_msgbox_get_active_btn_text(mb);
    if (t && strcmp(t, "Accept") == 0 && s_pending_fp_slot >= 0) {
        ui_hook_member_remove_fingerprint_slot(s_view_user_id, s_pending_fp_slot);
        ui_toast("Fingerprint removed", COL_PRIMARY);
    }
    s_pending_fp_slot = -1;
    lv_msgbox_close(mb);
    ui_nav_to(SCREEN_MEMBER_DETAIL, LV_SCR_LOAD_ANIM_NONE);
}

// Xóa một vân tay
static void on_remove_one_fp_clicked(lv_event_t *e)
{
    if (s_view_user_id < 0) return;
    s_pending_fp_slot = (int)(intptr_t)lv_event_get_user_data(e);
    static const char *btns[] = {"Cancel", "Accept", ""};
    lv_obj_t *mb = lv_msgbox_create(NULL, "Remove",
                                    "Remove this fingerprint?", btns, false);
    lv_obj_add_event_cb(mb, confirm_rm_one_fp, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_center(mb);
}

// Hiển thị vân tay hiện đang có của một thành viên
static void md_fp_section(lv_obj_t *box, const ui_member_t *m)
{
    char buf[40];
    snprintf(buf, sizeof buf, LV_SYMBOL_OK "  Fingerprint: %d/%d",
             m->fp_count, UI_MAX_FP);
    lv_obj_t *s = lv_label_create(box);
    lv_label_set_text(s, buf);
    lv_obj_set_style_text_color(s, m->fp_count > 0 ? COL_PRIMARY : COL_SUBTLE, 0);
    lv_obj_set_style_text_font(s, FONT_BODY, 0);

    for (int i = 0; i < m->fp_count; i++) {
        char line[36];
        snprintf(line, sizeof line, LV_SYMBOL_TRASH "  Van %d (slot %d)",
                 i + 1, m->fp_slots[i]);
        lv_obj_t *r = make_btn(box, line, COL_PANEL,
                               on_remove_one_fp_clicked,
                               (void *)(intptr_t)m->fp_slots[i]);
        lv_obj_set_width(r, UI_W - 24);
        lv_obj_set_height(r, 34);
    }

    if (m->fp_count < UI_MAX_FP) {
        lv_obj_t *a = make_btn(box, "Enroll fingerprint", COL_ACCENT,
                               md_fp_enroll, NULL);
        lv_obj_set_width(a, UI_W - 24);
        lv_obj_set_height(a, 38);
    }
}

// Xây dựng màn hình thông tin chi tiết của một thành viên
static void build_member_detail(lv_obj_t *scr)
{
    make_header(scr, "Member", SCREEN_MEMBER_INFO);

    ui_member_t m;
    if (s_view_user_id < 0 || !ui_hook_member_get(s_view_user_id, &m)) {
        lv_obj_t *l = lv_label_create(scr);
        lv_label_set_text(l, "Member not found");
        lv_obj_set_style_text_color(l, COL_SUBTLE, 0);
        lv_obj_center(l);
        return;
    }

    lv_obj_t *box = lv_obj_create(scr);
    lv_obj_set_size(box, UI_W, UI_H - 40);
    lv_obj_set_pos(box, 0, 40);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 12, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, 8, 0);   /* scrollable by default */

    /* Name + role */
    lv_obj_t *nm = lv_label_create(box);
    lv_label_set_text(nm, m.name);
    lv_obj_set_style_text_color(nm, COL_TEXT, 0);
    lv_obj_set_style_text_font(nm, FONT_TITLE, 0);

    lv_obj_t *rl = lv_label_create(box);
    lv_label_set_text(rl, m.role == UI_ROLE_ADMIN ? "Role: Admin" : "Role: Member");
    lv_obj_set_style_text_color(rl, COL_SUBTLE, 0);
    lv_obj_set_style_text_font(rl, FONT_BODY, 0);

    char buf[40];

    /* Fingerprint */
    md_fp_section(box, &m);

    /* Card */
    if (m.has_card) snprintf(buf, sizeof buf, LV_SYMBOL_OK "  Card: %s", m.card_uid);
    else            snprintf(buf, sizeof buf, "Card: none");
    md_cred_block(box, buf, m.has_card,
                  m.has_card ? "Re-enroll card" : "Enroll card", md_card_enroll,
                  "Remove card", on_remove_card_clicked);

    /* PIN (hash only -> show set/not set) */
    md_cred_block(box, m.has_pin ? LV_SYMBOL_OK "  PIN: set" : "PIN: not set", m.has_pin,
                  m.has_pin ? "Change PIN" : "Set PIN", md_pin_set,
                  "Remove PIN", on_remove_pin_clicked);
    md_cred_block(box, m.has_iris ? LV_SYMBOL_OK "  Iris: enrolled" : "Iris: none", m.has_iris,
    m.has_iris ? "Re-enroll iris" : "Enroll iris", md_iris_enroll,
            "Remove iris", on_remove_iris_clicked);
            
    /* Stats */
    lv_obj_t *st = lv_label_create(box);
    snprintf(buf, sizeof buf, "Unlocks: %u", m.access_count);
    lv_label_set_text(st, buf);
    lv_obj_set_style_text_color(st, COL_SUBTLE, 0);
    lv_obj_set_style_text_font(st, FONT_BODY, 0);

    /* Delete member */
    lv_obj_t *del = make_btn(box, LV_SYMBOL_TRASH "  Delete member",
                             COL_DANGER, md_delete, NULL);
    lv_obj_set_width(del, UI_W - 24); lv_obj_set_height(del, 42);
}

/* ════════════════════════════════════════════════════════════
 *  ADD MEMBER  (name + enroll fingerprint/card/PIN)
 * ════════════════════════════════════════════════════════════ */

// Hàm dùng để thoát tắt bàn phím đi; khi người dùng nhất phím ready hoặc cancel
static void kb_event_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if ((c == LV_EVENT_READY || c == LV_EVENT_CANCEL) && s_kb)
        lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
}

// Nhận giá trị nhận từ bàn phím vào vùng textarea
static void ta_focus_cb(lv_event_t *e)
{
    if (!s_kb) return;
    lv_keyboard_set_textarea(s_kb, lv_event_get_target(e));
    lv_obj_clear_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_kb);
}

// Xóa các biến toàn cục của chức năng addmember; để lúc sau vào lại không bị loạn
static void addmem_del_cb(lv_event_t *e){ (void)e; s_member_ta = NULL; s_kb = NULL; s_role_sw = NULL; }

/* Hàm callback khiaans tạo thành viên; nó sẽ lấy text được nhập từ keyboard(bạn phím ảo), 
sau đó truyền vào làm tên cho thành viên*/
static void on_create_member(lv_event_t *e)
{
    (void)e;
    const char *nm = s_member_ta ? lv_textarea_get_text(s_member_ta) : "";
    ui_role_t role = (s_role_sw && lv_obj_has_state(s_role_sw, LV_STATE_CHECKED))
                       ? UI_ROLE_ADMIN : UI_ROLE_MEMBER;
    int id = ui_hook_member_add(nm, role);
    if (id < 0) { ui_toast("Cannot add (DB full or invalid)", COL_DANGER); return; }
    s_edit_user_id = id;
    strncpy(s_edit_name, (nm && nm[0]) ? nm : "(new)", sizeof s_edit_name - 1);
    s_edit_name[sizeof s_edit_name - 1] = '\0';
    ui_toast("Member created", COL_PRIMARY);
    ui_nav_to(SCREEN_ADD_MEMBER, LV_SCR_LOAD_ANIM_NONE);   /* re-render -> enroll mode */
}

// Các hàm call back đăng kỹ; và thêm thành viên khác khi đã tạo xong 1 thành viên
static void on_enroll_fp(lv_event_t *e)
{ (void)e; if (s_edit_user_id < 0) return;
  ui_hook_enroll_fingerprint(s_edit_user_id);
  enroll_overlay_show("Starting..."); }

static void on_enroll_card(lv_event_t *e)
{ (void)e; if (s_edit_user_id < 0) return;
  ui_hook_enroll_card(s_edit_user_id);
  enroll_overlay_show("Tap card on reader..."); }

static void on_enroll_pin(lv_event_t *e)
{ (void)e; if (s_edit_user_id < 0) return;
  s_pin_member_return = SCREEN_ADD_MEMBER;
  s_pin_purpose = PIN_SET_MEMBER;
  ui_nav_to(SCREEN_SET_PIN, LV_SCR_LOAD_ANIM_MOVE_LEFT); }

static void on_add_another(lv_event_t *e)
{ (void)e; s_edit_user_id = -1; s_edit_name[0] = '\0';
  ui_nav_to(SCREEN_ADD_MEMBER, LV_SCR_LOAD_ANIM_NONE); }


// Hàm xây dựng màn hình thêm thành viên 
static void build_add_member(lv_obj_t *scr)
{
    make_header(scr, "Add member", SCREEN_SETTINGS);

    lv_obj_t *box = lv_obj_create(scr);
    lv_obj_set_size(box, UI_W, UI_H - 40);
    lv_obj_set_pos(box, 0, 40);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 12, 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(box, 10, 0);

// Đăng ký tên
    if (s_edit_user_id < 0) {
        s_member_ta = lv_textarea_create(box);
        lv_textarea_set_one_line(s_member_ta, true);
        lv_textarea_set_placeholder_text(s_member_ta, "Member name");
        lv_obj_set_width(s_member_ta, UI_W - 24);
        lv_obj_add_event_cb(s_member_ta, ta_focus_cb, LV_EVENT_FOCUSED, NULL);

        lv_obj_t *row = lv_obj_create(box);
        lv_obj_set_size(row, UI_W - 24, 40);
        lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        lv_obj_set_style_pad_all(row, 0, 0);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *rl = lv_label_create(row);
        lv_label_set_text(rl, "Admin role");
        lv_obj_set_style_text_color(rl, COL_TEXT, 0);
        lv_obj_set_style_text_font(rl, FONT_BODY, 0);
        lv_obj_align(rl, LV_ALIGN_LEFT_MID, 0, 0);
        s_role_sw = lv_switch_create(row);
        lv_obj_align(s_role_sw, LV_ALIGN_RIGHT_MID, 0, 0);

        lv_obj_t *bc = make_btn(box, LV_SYMBOL_PLUS "  Create member",
                                COL_PRIMARY, on_create_member, NULL);
        lv_obj_set_width(bc, UI_W - 24); lv_obj_set_height(bc, 46);

        s_kb = lv_keyboard_create(scr);
        lv_obj_set_size(s_kb, UI_W, 150);
        lv_obj_align(s_kb, LV_ALIGN_BOTTOM_MID, 0, 0);
        lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(s_kb, kb_event_cb, LV_EVENT_ALL, NULL);
    } else {
// Khởi tạo các nút bấm đề đăng ký hoặc là thêm thành viên mới sau khi đăng ký tên
        lv_obj_t *info = lv_label_create(box);
        char t[48];
        snprintf(t, sizeof t, LV_SYMBOL_OK "  %s", s_edit_name[0] ? s_edit_name : "(new)");
        lv_label_set_text(info, t);
        lv_obj_set_style_text_color(info, COL_PRIMARY, 0);
        lv_obj_set_style_text_font(info, FONT_TITLE, 0);

        lv_obj_t *bf = make_btn(box, LV_SYMBOL_OK "  Enroll fingerprint", COL_ACCENT, on_enroll_fp,   NULL);
        lv_obj_t *bc = make_btn(box, LV_SYMBOL_SD_CARD "  Enroll card",     COL_ACCENT, on_enroll_card, NULL);
        lv_obj_t *bp = make_btn(box, LV_SYMBOL_KEYBOARD "  Set PIN",         COL_ACCENT, on_enroll_pin,  NULL);
        lv_obj_t *ba = make_btn(box, LV_SYMBOL_PLUS "  Add another",         COL_PANEL,  on_add_another, NULL);
        lv_obj_set_width(bf, UI_W - 24); lv_obj_set_height(bf, 44);
        lv_obj_set_width(bc, UI_W - 24); lv_obj_set_height(bc, 44);
        lv_obj_set_width(bp, UI_W - 24); lv_obj_set_height(bp, 44);
        lv_obj_set_width(ba, UI_W - 24); lv_obj_set_height(ba, 36);
    }
    lv_obj_add_event_cb(scr, addmem_del_cb, LV_EVENT_DELETE, NULL);
}

/* ════════════════════════════════════════════════════════════
 *  ACCESS LOG
 * ════════════════════════════════════════════════════════════ */
static void build_access_log(lv_obj_t *scr)
{
    make_header(scr, "Access log", SCREEN_SETTINGS);
    lv_obj_t *list = menu_list(scr);
    int n = ui_hook_log_count();
    if (n <= 0) { lv_list_add_text(list, "No records"); return; }
    for (int i = 0; i < n; i++)
        lv_list_add_btn(list, LV_SYMBOL_RIGHT, ui_hook_log_text(i));
}

/* ════════════════════════════════════════════════════════════
 *  NETWORK (WiFi / BLE)
 * ════════════════════════════════════════════════════════════ */

//  Các hàm nào chỉ là ảo; sau mục đích để sau này khi mở rộng viết thêm bắt wifi hoặc BLE thật vào đây
static void on_wifi_scan(lv_event_t *e)
{ (void)e; ui_hook_wifi_scan(); ui_toast("Scanning WiFi...", COL_ACCENT); }

static void on_ble_switch(lv_event_t *e)
{
    bool en = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    ui_hook_ble_enable(en);
    ui_toast(en ? "BLE on" : "BLE off", COL_ACCENT);
}

static void build_network(lv_obj_t *scr)
{
    make_header(scr, "Network", SCREEN_SETTINGS);

    /* BLE (primary link) */
    lv_obj_t *bl = lv_label_create(scr);
    lv_label_set_text(bl, ui_hook_ble_connected()
                          ? LV_SYMBOL_BLUETOOTH "  BLE: connected"
                          : LV_SYMBOL_BLUETOOTH "  BLE: not connected");
    lv_obj_set_style_text_color(bl, ui_hook_ble_connected() ? COL_PRIMARY : COL_SUBTLE, 0);
    lv_obj_set_style_text_font(bl, FONT_BODY, 0);
    lv_obj_set_pos(bl, 12, 54);

    lv_obj_t *sw_lbl = lv_label_create(scr);
    lv_label_set_text(sw_lbl, "Enable BLE");
    lv_obj_set_style_text_color(sw_lbl, COL_TEXT, 0);
    lv_obj_set_style_text_font(sw_lbl, FONT_BODY, 0);
    lv_obj_set_pos(sw_lbl, 12, 86);

    lv_obj_t *sw = lv_switch_create(scr);
    lv_obj_set_pos(sw, UI_W - 70, 80);
    if (ui_hook_ble_connected()) lv_obj_add_state(sw, LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, on_ble_switch, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *wl = lv_label_create(scr);
    lv_label_set_text(wl, ui_hook_wifi_connected()
                          ? LV_SYMBOL_WIFI "  WiFi: connected"
                          : LV_SYMBOL_WIFI "  WiFi: not connected");
    lv_obj_set_style_text_color(wl, ui_hook_wifi_connected() ? COL_PRIMARY : COL_SUBTLE, 0);
    lv_obj_set_style_text_font(wl, FONT_BODY, 0);
    lv_obj_set_pos(wl, 12, 150);

    lv_obj_t *btn = make_btn(scr, "Scan WiFi", COL_ACCENT, on_wifi_scan, NULL);
    lv_obj_set_size(btn, UI_W - 24, 44);
    lv_obj_set_pos(btn, 12, 178);
}

/* ════════════════════════════════════════════════════════════
 *  LOCK SETTINGS (auto-lock + change admin PIN)
 * ════════════════════════════════════════════════════════════ */
static const int s_autolock_opts[] = {10, 30, 60};   /* seconds */


//Callback cài đặt tham thời gian tự động khóa; cũng gửi event để HSM xử lý
static void on_autolock_cb(lv_event_t *e)
{
    uint16_t sel = lv_roller_get_selected(lv_event_get_target(e));
    if (sel < 4) sl_hsm_set_autolock_secs((uint16_t)s_autolock_opts[sel]);
}


//Hàm callback dể bật tắt chế độ tự động khóa; chỉ dùng để gửi event đến HSM
static void on_automode_cb(lv_event_t *e)
{
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    sl_hsm_set_door_mode(on ? DOOR_MODE_AUTO : DOOR_MODE_HOLD);
    ui_nav_to(SCREEN_LOCK_SETTINGS, LV_SCR_LOAD_ANIM_NONE);
    ui_toast(on ? "Auto-lock: ON" : "Hold open (guest)", COL_ACCENT);
}

// static void on_change_pin(lv_event_t *e)
// { (void)e; s_pin_purpose = PIN_SET_NEW; ui_nav_to(SCREEN_SET_PIN, LV_SCR_LOAD_ANIM_MOVE_LEFT); }

// Builc màn hình cài đặt hệ thống (chỉ có tự động khóa; và cìa đặt thời gian khóa)
static void build_lock_settings(lv_obj_t *scr)
{
    make_header(scr, "Lock settings", SCREEN_SETTINGS);

    lv_obj_t *am_lbl = lv_label_create(scr);
    lv_label_set_text(am_lbl, "Auto-lock door");
    lv_obj_set_style_text_color(am_lbl, COL_TEXT, 0);
    lv_obj_set_style_text_font(am_lbl, FONT_BODY, 0);
    lv_obj_set_pos(am_lbl, 12, 66);
    
    lv_obj_t *am_sw = lv_switch_create(scr);
    lv_obj_set_pos(am_sw, UI_W - 70, 60);
    if (sl_hsm_get_door_mode() == DOOR_MODE_AUTO){
        lv_obj_add_state(am_sw, LV_STATE_CHECKED);

        lv_obj_t *lbl = lv_label_create(scr);
        lv_label_set_text(lbl, "Auto-lock after");
        lv_obj_set_style_text_color(lbl, COL_TEXT, 0);
        lv_obj_set_style_text_font(lbl, FONT_BODY, 0);
        lv_obj_set_pos(lbl, 12, 100);

        lv_obj_t *roller = lv_roller_create(scr);
        lv_roller_set_options(roller, "10 s\n30 s\n60 s", LV_ROLLER_MODE_NORMAL);
        lv_roller_set_visible_row_count(roller, 3);
        lv_obj_set_width(roller, UI_W - 24);
        lv_obj_set_pos(roller, 12, 120);
        /* preselect from current value */
        int cur = sl_hsm_get_autolock_secs();
        for (uint16_t i = 0; i < 4; i++)
            if (s_autolock_opts[i] == cur) { lv_roller_set_selected(roller, i, LV_ANIM_OFF); break; }
        lv_obj_add_event_cb(roller, on_autolock_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }

    lv_obj_add_event_cb(am_sw, on_automode_cb, LV_EVENT_VALUE_CHANGED, NULL);

}

/* ════════════════════════════════════════════════════════════
 *  PUBLIC API
 * ════════════════════════════════════════════════════════════ */


//Sau khi đã khởi tạo lvlgl; hàm này mục đích đưa đến màn hình chính
void ui_init(void) { ui_nav_to(SCREEN_HOME, LV_SCR_LOAD_ANIM_NONE); }

// Hiển thị tiến trình của các task đăng ký vân tay thẻ từ (Hàm này sẽ được hàm callback của timer sl_ui_hook.c)
// hàm này lấy giá trị global của task đăng ký vân tay để hiển thị trạng thái của quá trình đăng ký hiện tại
void ui_notify_enroll_progress(const char *msg)
{
    enroll_overlay_show((msg && msg[0]) ? msg : "...");
}

//Cũng giống hàm bên trên nhưng đê show kết quả
void ui_notify_enroll_result(bool ok, const char *msg)
{
    enroll_overlay_hide();   /* đóng ô tiến trình (nếu có) trước khi báo kết quả */
    ui_toast((msg && msg[0]) ? msg : (ok ? "Enrolled" : "Failed"),
            ok ? COL_PRIMARY : COL_DANGER);
}

// Hàm hiển thị kết quả phân đoạn của các test mống mắt: đăng kí; Tìm trong database (gửi mở khóa tới ui là ở đây)
void sl_iris_op_report(sl_iris_op_result_t res, int matched_id, float score)
{
    char name[32] = {0};
    if (matched_id >= 0) {
        ui_member_t m;
        if (ui_hook_member_get(matched_id, &m))
            snprintf(name, sizeof name, "%s", m.name);
    }

    char       msg[96];
    lv_color_t col = COL_PRIMARY;
    switch (res) {
        case IRIS_OP_ENROLL_OK:
            snprintf(msg, sizeof msg, "Da dang ky mong mat");
            break;
        case IRIS_OP_ENROLL_DUP:
            snprintf(msg, sizeof msg, "Trung voi %s (%.3f), tu choi",
                    name[0] ? name : "nguoi khac", score);
            col = COL_DANGER;
            break;
        case IRIS_OP_ENROLL_FAIL:
            snprintf(msg, sizeof msg, "Dang ky that bai");
            col = COL_DANGER;
            break;
        case IRIS_OP_IDENTIFY_MATCH:
            ui_hook_unlock_now();
            snprintf(msg, sizeof msg, "Khop: %s (%.3f)", name[0] ? name : "?", score);
            
            break;
        case IRIS_OP_IDENTIFY_NONE:
            snprintf(msg, sizeof msg, "Khong khop ai (%.3f)", score);
            col = COL_DANGER;
            break;
        default:
            snprintf(msg, sizeof msg, "Loi nhan dang");
            col = COL_DANGER;
            break;
    }
 
    if (lvgl_port_lock(0)) {
        enroll_overlay_hide();   /* đóng ô "Dang xu ly..." nếu đang hiện */
        ui_toast(msg, col);
        lvgl_port_unlock();
    }
}
 

/* ════════════════════════════════════════════════════════════
Các hàm weak chỉ khai báo tạm thời; được viết dần trong hook.c
 * ════════════════════════════════════════════════════════════ */
__attribute__((weak))
void ui_hook_get_datetime(char *tb, size_t tl, char *db, size_t dl)
{ snprintf(tb, tl, "08:12"); snprintf(db, dl, "Tue 02/06"); }

__attribute__((weak)) bool ui_hook_wifi_connected(void) { return false; }
__attribute__((weak)) bool ui_hook_ble_connected(void)  { return true;  }

__attribute__((weak)) bool ui_hook_is_locked(void)  { return true; }
__attribute__((weak)) void ui_hook_unlock_now(void) {}

__attribute__((weak)) void ui_hook_lock_now(void) {}


__attribute__((weak)) bool ui_hook_check_admin_pin(const char *pin) { return strcmp(pin, "1234") == 0; }
__attribute__((weak)) void ui_hook_set_admin_pin(const char *pin)   { (void)pin; }

__attribute__((weak)) int  ui_hook_member_count(void) { return 2; }
__attribute__((weak)) const char *ui_hook_member_name(int i)
{ static const char *d[] = {"Alice", "Bob"}; return (i >= 0 && i < 2) ? d[i] : ""; }
__attribute__((weak)) const char *ui_hook_member_info(int i)
{ static const char *d[] = {"Alice  -  Admin  -  FP PIN", "Bob  -  Member  -  Card"};
  return (i >= 0 && i < 2) ? d[i] : ""; }
__attribute__((weak)) int  ui_hook_member_id(int i) { return i; }
__attribute__((weak)) int  ui_hook_member_add(const char *n, ui_role_t r) { (void)n; (void)r; return -1; }
__attribute__((weak)) bool ui_hook_member_delete(int id) { (void)id; return false; }
__attribute__((weak)) void ui_hook_member_set_pin(int id, const char *p) { (void)id; (void)p; }

__attribute__((weak)) bool ui_hook_member_get(int id, ui_member_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof *out);
    snprintf(out->name, sizeof out->name, "Member %d", id);
    out->role = UI_ROLE_MEMBER;
    out->has_fp = true;  out->fp_count = 1;  out->fp_slots[0] = 3;
    out->has_pin = true;
    out->access_count = 7;
    return true;
}
__attribute__((weak)) void ui_hook_member_remove_fingerprint(int id) { (void)id; }
__attribute__((weak)) void ui_hook_member_remove_card(int id)        { (void)id; }
__attribute__((weak)) void ui_hook_member_remove_pin(int id)         { (void)id; }

__attribute__((weak)) void ui_hook_enroll_fingerprint(int id) { (void)id; }
__attribute__((weak)) void ui_hook_enroll_card(int id)        { (void)id; }

__attribute__((weak)) int ui_hook_log_count(void) { return 2; }
__attribute__((weak)) const char *ui_hook_log_text(int i)
{ static const char *d[] = {"02/06 08:12  Unlock (FP)  Alice",
                            "02/06 07:55  Unlock (Card)  Bob"};
  return (i >= 0 && i < 2) ? d[i] : ""; }

__attribute__((weak)) void ui_hook_wifi_scan(void) {}
__attribute__((weak)) void ui_hook_ble_enable(bool en) { (void)en; }

__attribute__((weak)) int  ui_hook_get_autolock(void)  { return 30; }
__attribute__((weak)) void ui_hook_set_autolock(int s) { (void)s; }

__attribute__((weak)) bool ui_hook_reset_system(void) { return false; }