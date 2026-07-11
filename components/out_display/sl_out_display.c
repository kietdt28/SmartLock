#include "sl_out_display.h"
#include "sl_hsm.h"        // prototype seam + sl_door_mode_t
#include "sl_types.h"      // auth_method_t
#include "sl_bus.h"        // g_i2c_bus, SL_I2C_LOCK/UNLOCK
#include "font5x7.h"

#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_sh1106.h"
#include "wrap_indoor_display.h"
#include "sl_ui.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>
#include <time.h>

static const char *TAG = "sl_out_display";

static esp_lcd_panel_io_handle_t s_io    = NULL;
static esp_lcd_panel_handle_t    s_panel = NULL;
static bool                      s_ready = false;

/* Framebuffer 1bpp theo page: s_fb[page*128 + x], bit b = pixel (x, page*8+b) */
static uint8_t s_fb[SH1106_WIDTH * SH1106_HEIGHT / 8];

static uint32_t _now(void) { return (uint32_t)time(NULL); }

/* ---- vẽ vào RAM, không đụng I2C ---- */
static void oled_clear(void) { memset(s_fb, 0, sizeof(s_fb)); }

static void oled_char(int x, int page, char c) {
    static const uint8_t underscore[5] = {0x40,0x40,0x40,0x40,0x40};
    if (page < 0 || page > 7) return;
    if (c >= 'a' && c <= 'z') c -= 32;                 // viết hoa
    const uint8_t *g;
    if (c == '_')                              g = underscore;
    else if (c < FONT_FIRST_CHAR || c > FONT_LAST_CHAR) g = FONT5x7[0]; // space
    else                                       g = FONT5x7[c - FONT_FIRST_CHAR];
    for (int i = 0; i < 5; i++) {
        int col = x + i;
        if (col < 0 || col >= SH1106_WIDTH) continue;
        s_fb[page * SH1106_WIDTH + col] = g[i];
    }
    /* cột thứ 6 làm khoảng cách, đã là 0 sau clear */
}

static void oled_str(int x, int page, const char *s) {
    while (*s && x + 5 <= SH1106_WIDTH) { oled_char(x, page, *s++); x += 6; }
}

static void oled_center(int page, const char *s) {
    int w = (int)strlen(s) * 6 - 1;
    int x = (SH1106_WIDTH - w) / 2;
    if (x < 0) x = 0;
    oled_str(x, page, s);
}

/* ---- đẩy framebuffer ra OLED, khoá bus chung trong lúc truyền ---- */
static void oled_flush(void) {
    if (!s_ready) return;
    if (!SL_I2C_LOCK()) { ESP_LOGW(TAG, "flush: bus ban, bo qua"); return; }
    esp_lcd_panel_draw_bitmap(s_panel, 0, 0, SH1106_WIDTH, SH1106_HEIGHT, s_fb);
    SL_I2C_UNLOCK();
}

static const char *method_str(auth_method_t m) {
    switch (m) {
        case AUTH_METHOD_FP:   return "FINGERPRINT";
        case AUTH_METHOD_RFID: return "CARD";
        case AUTH_METHOD_PIN:  return "PIN";
        default:               return "AUTH";
    }
}

/* ================================================================
 * INIT
 * ================================================================ */
void sl_out_display_init(void) {
    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_SH1106_DEFAULT_IO_CONFIG;
    io_cfg.scl_speed_hz = 400 * 1000;   // SH1106 chạy 400kHz riêng, cần pull-up đủ

    if (!SL_I2C_LOCK()) { ESP_LOGE(TAG, "init: bus ban"); return; }
    /* Nếu trình biên dịch báo lỗi kiểu tham số đầu, đổi sang
     * esp_lcd_new_panel_io_i2c_v2(g_i2c_bus, &io_cfg, &s_io). */
    esp_err_t err = esp_lcd_new_panel_io_i2c(g_i2c_bus, &io_cfg, &s_io);
    if (err == ESP_OK) {
        esp_lcd_panel_dev_config_t pc = { .bits_per_pixel = 1, .reset_gpio_num = -1 };
        err = esp_lcd_new_panel_sh1106(s_io, &pc, &s_panel);
    }
    if (err == ESP_OK) {
        esp_lcd_panel_reset(s_panel);
        esp_lcd_panel_init(s_panel);
        esp_lcd_panel_disp_on_off(s_panel, true);
    }
    SL_I2C_UNLOCK();

    if (err != ESP_OK) { ESP_LOGE(TAG, "SH1106 init failed: %s", esp_err_to_name(err)); return; }

    s_ready = true;
    oled_clear();
    oled_center(2, "SMART LOCK");
    oled_center(4, "BOOTING");
    oled_flush();
    ESP_LOGI(TAG, "SH1106 ready (0x%02X)", SH1106_I2C_ADDR);
}

/* ================================================================
 * SEAM — bản strong, override các weak no-op trong sl_hsm.c
 * ================================================================ */
void sl_display_show_locked(bool locked) {
    if (!s_ready) return;
    oled_clear();
    oled_center(1, "SMART LOCK");
    oled_center(4, locked ? "== LOCKED ==" : "==  OPEN  ==");
    oled_flush();
}

void sl_display_show_granted(const char *name) {
    if (!s_ready) return;
    oled_clear();
    oled_center(2, "WELCOME");
    oled_center(4, (name && name[0]) ? name : "USER");
    oled_flush();
}

void sl_display_show_fail(auth_method_t m) {
    if (!s_ready) return;
    oled_clear();
    oled_center(2, "DENIED");
    oled_center(4, method_str(m));
    oled_flush();
}

void sl_display_show_lockout(uint32_t until) {
    if (!s_ready) return;
    uint32_t now = _now();
    uint32_t rem = (until > now) ? (until - now) : 0;
    char buf[20];
    snprintf(buf, sizeof(buf), "WAIT %us", (unsigned)rem);
    oled_clear();
    oled_center(2, "LOCKED OUT");
    oled_center(4, buf);
    oled_flush();
}

void sl_display_show_admin(bool on) {
    if (!s_ready) return;
    if (!on) return;                  // thoát admin: state LOCKED sẽ vẽ lại ngay sau
    oled_clear();
    oled_center(2, "ADMIN MODE");
    oled_center(4, "SETTINGS");
    oled_flush();
}

void sl_display_show_alarm(bool on) {
    if (!s_ready) return;
    if (!on) return;                  // tắt báo động: state kế sẽ vẽ lại
    oled_clear();
    oled_center(1, "!! ALARM !!");
    oled_center(4, "CHECK DOOR");
    oled_flush();
}

void sl_display_show_pin(const char *masked) {
    if (!s_ready) return;
    oled_clear();
    oled_center(2, "ENTER PIN");
    oled_center(4, (masked && masked[0]) ? masked : "______");
    oled_flush();
}

void sl_display_set_power(bool on) {
    indoor_display_set_backlight(on);
    ESP_LOGE(TAG,"Bat man hinh");

    /* Màn ngoài cửa (SH1106): bật/tắt hiển thị qua I2C, khoá bus chung */
    if (s_ready && SL_I2C_LOCK()) {
        esp_lcd_panel_disp_on_off(s_panel, on);
        SL_I2C_UNLOCK();
    }
}

void sl_display_show_door_mode(sl_door_mode_t m) {
    if (!s_ready) return;
    oled_clear();
    oled_center(2, "DOOR MODE");
    oled_center(4, (m == DOOR_MODE_HOLD) ? "HOLD OPEN" : "AUTO LOCK");
    oled_flush();
}

void sl_display_show_countdown(uint16_t secs_left) {
    if (!s_ready) return;
    char buf[20];
    snprintf(buf, sizeof(buf), "LOCK IN %us", (unsigned)secs_left);
    oled_clear();
    oled_center(1, "UNLOCKED");
    oled_center(4, buf);
    oled_flush();
}

void sl_display_show_wait_close(void) {
    if (!s_ready) return;
    oled_clear();
    oled_center(1, "PLEASE");
    oled_center(3, "CLOSE DOOR");
    oled_center(5, "TO LOCK");
    oled_flush();
}