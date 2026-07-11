#include "sl_sensor_task.h"
#include "sl_bus.h"
#include "sl_power.h"
#include "sl_userdb.h"
#include "sl_db_modules.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <string.h>
#include "sl_hsm.h"

static const char *TAG = "sensor";


SemaphoreHandle_t    g_db_mutex   = NULL;
static QueueHandle_t s_hsm_queue  = NULL;

static SemaphoreHandle_t s_rfid_sem = NULL;
static SemaphoreHandle_t s_pin_sem  = NULL;
static volatile bool s_auth_paused = false;

/* ===== ISR tự quản (gpio_install_isr_service đã gọi trong app_main) ===== */
static void IRAM_ATTR isr_rfid(void *arg) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_rfid_sem, &woken);
    portYIELD_FROM_ISR(woken);
}
static void IRAM_ATTR isr_pin(void *arg) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_pin_sem, &woken);
    portYIELD_FROM_ISR(woken);
}

void sl_sensor_pause_auth(bool pause) {
    s_auth_paused = pause;
    ESP_LOGI(TAG, "auth tasks %s", pause ? "PAUSED" : "RESUMED");
}

/* ===== gửi event + reset sleep timer ===== */
static void send_event(sl_event_id_t id, auth_method_t method,
                       uint8_t user_id, uint8_t fail_count) {
    if (!s_hsm_queue) return;
    sl_event_t evt;
    memset(&evt, 0, sizeof(evt));
    evt.id         = id;
    evt.method     = method;
    evt.user_id    = user_id;
    evt.fail_count = fail_count;
    sl_pin_get_display_str(evt.pin_display);
    xQueueSend(s_hsm_queue, &evt, pdMS_TO_TICKS(10));
    sl_power_feed_watchdog();
}

/* ================================================================
 * TASK 1: FP (AS608 — UART). Poll 200ms khi ACTIVE.
 * ================================================================ */
static void fp_task(void *arg) {
    ESP_LOGI(TAG, "[FP] started");
    while (1) {
        if (s_auth_paused) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
        if (sl_power_get_state() == POWER_SLEEP) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(200));
        ESP_LOGI(TAG, "[FP] Dang POll");

        sl_user_t user;
        sl_fp_err_t err = sl_fp_auth(&user);   

        if (err == SL_FP_ERR_NO_FINGER || err == SL_FP_ERR_IMAGE) continue;

        if (err == SL_FP_OK) {
            ESP_LOGI(TAG, "[FP] match: %s", user.name);
            send_event(SENSOR_EVT_AUTH_OK, AUTH_METHOD_FP, user.id, 0);
            vTaskDelay(pdMS_TO_TICKS(3000));
        } else {
            ESP_LOGW(TAG, "[FP] fail err=%d", err);
            send_event(SENSOR_EVT_AUTH_FAIL, AUTH_METHOD_FP, 0xFF, 0);
            vTaskDelay(pdMS_TO_TICKS(2000));
        }
    }
}

/* ================================================================
 * TASK 2: RFID (PN532 — I2C)
 * ================================================================ */
static void rfid_task(void *arg) {
    ESP_LOGI(TAG, "[RFID] started");

    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << SL_PN532_IRQ),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_NEGEDGE,    // PN532 kéo LOW khi có dữ liệu
    };
    gpio_config(&cfg);
    gpio_isr_handler_add(SL_PN532_IRQ, isr_rfid, NULL);

    /* Phát hiện PN532 treo trên bus chung: đếm số lần đọc lỗi GIAO TIẾP liên
     * tiếp. "Không có thẻ" (SL_PN532_ERR_NO_CARD) là bình thường, không tính.
     * Vượt ngưỡng thì khởi tạo lại chip ngay trong task này. */
    uint8_t       fail_streak = 0;
    const uint8_t FAIL_LIMIT  = 5;

    while (1) {
        if (s_auth_paused) {
            xSemaphoreTake(s_rfid_sem, 0);          // drain IRQ thừa
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        if (sl_power_get_state() == POWER_SLEEP) {
            /* Ngủ: chờ IRQ (hoặc 1s) rồi kiểm tra lại. Không poll I2C khi ngủ. */
            if (xSemaphoreTake(s_rfid_sem, pdMS_TO_TICKS(1000)) == pdTRUE) {
                sl_power_wake();
            }
            continue;
        }

        /* Chỉ quét khi đang khoá và chờ xác thực. Đã mở, đang lockout hay báo
         * động thì không cần đọc thẻ, đỡ chiếm bus chung với PIN. */
        if (sl_hsm_get_state() != ST_LOCKED) {
            xSemaphoreTake(s_rfid_sem, 0);
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        /* Bước 1: chỉ ĐỌC UID khi giữ bus, timeout ngắn để nhả bus sớm.
         * Nếu trong 100ms không lấy được bus chung thì bỏ qua vòng này và
         * KHÔNG tính là lỗi của PN532 (bus đang bận do OLED/PIN). */
        sl_card_t card;
        sl_pn532_err_t e = SL_PN532_ERR_NO_CARD;
        if (SL_I2C_LOCK()) {
            e = sl_pn532_read_card(&card, 100);
            SL_I2C_UNLOCK();
        } else {
            ESP_LOGW(TAG, "[RFID] khong lay duoc bus, bo qua vong nay");
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        ESP_LOGD(TAG, "[RFID] read e=%d", e);

        /* Bước 2: tra DB SAU KHI đã nhả bus, so sánh không còn giữ I2C */
        if (e == SL_PN532_OK) {
            fail_streak = 0;                      // đọc tốt -> chip còn sống
            sl_user_t user;
            if (sl_userdb_find_by_rfid(card.uid, card.uid_len, &user) == SL_OK) {
                ESP_LOGI(TAG, "[RFID] match: %s", user.name);
                send_event(SENSOR_EVT_AUTH_OK, AUTH_METHOD_RFID, user.id, 0);
                vTaskDelay(pdMS_TO_TICKS(3000));
            } else {
                ESP_LOGW(TAG, "[RFID] unknown card");
                send_event(SENSOR_EVT_AUTH_FAIL, AUTH_METHOD_RFID, 0xFF, 0);
                vTaskDelay(pdMS_TO_TICKS(1000));
            }
        } else if (e == SL_PN532_ERR_NO_CARD) {
            fail_streak = 0;                      // không có thẻ là bình thường
        } else {
            /* Lỗi giao tiếp (khác "không có thẻ"): nghi PN532 treo trên bus
             * chung. Đếm dồn, vượt ngưỡng thì re-init lại ngay tại đây. */
            if (++fail_streak >= FAIL_LIMIT) {
                ESP_LOGW(TAG, "[RFID] nghi treo (streak=%u) -> re-init PN532",
                         (unsigned)fail_streak);
                if (SL_I2C_LOCK()) {
                    sl_pn532_deinit();
                    sl_pn532_err_t re = sl_pn532_init_with_bus(g_i2c_bus);
                    SL_I2C_UNLOCK();
                    if (re == SL_PN532_OK) ESP_LOGI(TAG, "[RFID] re-init OK");
                    else                   ESP_LOGE(TAG, "[RFID] re-init FAIL (%d)", re);
                }
                fail_streak = 0;
                vTaskDelay(pdMS_TO_TICKS(200));   // cho chip ổn định sau re-init
            }
        }
        vTaskDelay(pdMS_TO_TICKS(333));
        xSemaphoreTake(s_rfid_sem, 0);   // drain IRQ thừa
    }
}

/* ================================================================
 * TASK 3: PIN (MPR121 — I2C). Tự cài ISR trên SL_PIN_IRQ_GPIO.
 * ================================================================ */
static void pin_task(void *arg) {
    ESP_LOGI(TAG, "[PIN] started");

    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << SL_PIN_IRQ_GPIO),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_NEGEDGE,
    };
    gpio_config(&cfg);
    gpio_isr_handler_add(SL_PIN_IRQ_GPIO, isr_pin, NULL);

    while (1) {
        xSemaphoreTake(s_pin_sem, portMAX_DELAY);
        ESP_LOGI(TAG, "[PIN] co ngat");
        if (s_auth_paused) 
        {
            ESP_LOGI(TAG, "[PIN] Bi bo qua");
            continue;
        } 
        
        if (sl_power_get_state() == POWER_SLEEP) sl_power_wake();

        sl_pin_poll();                 // lib tự khoá bus — KHÔNG SL_I2C_LOCK

        
        if(sl_pin_consume_key_event())
        {
            sl_buzz_key();
            send_event(SENSOR_EVT_PIN_UPDATED, AUTH_METHOD_PIN, 0xFF, 0);
        }


        if (sl_pin_get_state() == PIN_STATE_READY) {
            
            sl_user_t user;
            pin_auth_result_t r = sl_pin_auth(&user);   // CÁCH A: read-only
            if (r == PIN_AUTH_OK) {
                ESP_LOGI(TAG, "[PIN] match: %s", user.name);
                send_event(SENSOR_EVT_AUTH_OK, AUTH_METHOD_PIN, user.id, 0);
                vTaskDelay(pdMS_TO_TICKS(3000));
            } else if (r == PIN_AUTH_WRONG) {
                send_event(SENSOR_EVT_AUTH_FAIL, AUTH_METHOD_PIN, 0xFF, 0);
            }
        }
    }
}

/* ================================================================
 * PUBLIC: init + start
 * ================================================================ */
esp_err_t sl_sensor_system_init(QueueHandle_t hsm_queue) {
    ESP_LOGI(TAG, "Sensor system init...");
    if (!hsm_queue) { ESP_LOGE(TAG, "hsm_queue NULL"); return ESP_ERR_INVALID_ARG; }
    s_hsm_queue = hsm_queue;               // dùng CHUNG queue của app_main

    g_db_mutex = xSemaphoreCreateMutex();
    s_rfid_sem = xSemaphoreCreateBinary();
    s_pin_sem  = xSemaphoreCreateBinary();
    if (!g_db_mutex || !s_rfid_sem || !s_pin_sem) {
        ESP_LOGE(TAG, "semaphore alloc failed");
        return ESP_ERR_NO_MEM;
    }

    sl_pn532_err_t pe = sl_pn532_init_with_bus(g_i2c_bus);   // dùng lại g_i2c_bus
    if (pe != SL_PN532_OK) ESP_LOGW(TAG, "PN532 init failed (check wiring)");
    else                   ESP_LOGI(TAG, "PN532 OK");

    sl_pin_err_t ke = sl_pin_init(g_i2c_bus);
    if (ke != SL_PIN_OK) ESP_LOGW(TAG, "MPR121 init failed (check wiring)");
    else                 ESP_LOGI(TAG, "MPR121 OK");

    sl_fp_err_t fe = sl_fp_init();
    if (fe != SL_FP_OK) ESP_LOGW(TAG, "AS608 init failed (check UART)");
    else                ESP_LOGI(TAG, "AS608 OK");

    ESP_LOGI(TAG, "Sensor system ready");
    return ESP_OK;
}

void sl_sensor_tasks_start(QueueHandle_t hsm_queue) {
    s_hsm_queue = hsm_queue;
    xTaskCreate(fp_task,   "fp",   4096, NULL, 3, NULL);
    xTaskCreate(rfid_task, "rfid", 3072, NULL, 3, NULL);
    xTaskCreate(pin_task,  "pin",  3072, NULL, 3, NULL);
    ESP_LOGI(TAG, "fp + rfid + pin tasks started");
}

/* ================================================================
 * RESET NGOẠI VI THEO YÊU CẦU — gọi từ UI (Settings) khi nghi ngoại vi
 * bị treo. 
 * ================================================================ */
bool sl_sensor_reinit_peripherals(void) {
    ESP_LOGW(TAG, "Re-init peripherals (manual reset)...");
    bool all_ok = true;

    sl_sensor_pause_auth(true);
    vTaskDelay(pdMS_TO_TICKS(50));   // cho các task kịp dừng ở đầu vòng

    /* PN532: caller tự quản bus chung, giống đường sl_pn532_read_card */
    if (SL_I2C_LOCK()) {
        sl_pn532_deinit();
        sl_pn532_err_t pe = sl_pn532_init_with_bus(g_i2c_bus);
        SL_I2C_UNLOCK();
        if (pe != SL_PN532_OK) { ESP_LOGW(TAG, "PN532 re-init FAIL"); all_ok = false; }
        else                     ESP_LOGI(TAG, "PN532 re-init OK");
    } else {
        ESP_LOGW(TAG, "PN532 re-init: khong lay duoc bus");
        all_ok = false;
    }

    /* MPR121: thư viện tự khoá bus, KHÔNG bọc SL_I2C_LOCK kẻo tự deadlock */
    sl_pin_err_t ke = sl_pin_init(g_i2c_bus);
    if (ke != SL_PIN_OK) { ESP_LOGW(TAG, "MPR121 re-init FAIL"); all_ok = false; }
    else                   ESP_LOGI(TAG, "MPR121 re-init OK");

    /* AS608: UART riêng, không liên quan bus I2C */
    sl_fp_deinit();
    sl_fp_err_t fe = sl_fp_init();
    if (fe != SL_FP_OK) { ESP_LOGW(TAG, "AS608 re-init FAIL"); all_ok = false; }
    else                  ESP_LOGI(TAG, "AS608 re-init OK");

    sl_sensor_pause_auth(false);
    ESP_LOGI(TAG, "Re-init peripherals done (%s)", all_ok ? "OK" : "co loi");
    return all_ok;
}

/* ================================================================
 * CREDENTIAL CHANGE — gọi từ HSM (ADMIN) 
 * ================================================================ */
sl_err_t sl_cred_change_pin(uint8_t user_id, uint32_t timeout_ms) {
    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK) return SL_ERR_NOT_FOUND;

    sl_err_t err = sl_pin_enroll(user_id, timeout_ms);
    if (err == SL_OK && DB_LOCK() == pdTRUE) {
        sl_auditlog_append(EVT_USER_UPDATED, user_id, 0,
            (uint32_t)(esp_timer_get_time() / 1000000));
        DB_UNLOCK();
    }
    return err;
}

sl_err_t sl_cred_change_fp(uint8_t user_id) {
    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK) return SL_ERR_NOT_FOUND;

    if (user.has_fingerprint) sl_fp_delete(user_id);

    uint16_t slot = 0;
    if (sl_fp_enroll(user_id, &slot) != SL_FP_OK) return SL_ERR_NVS;

    sl_auditlog_append(EVT_USER_UPDATED, user_id, 0,(uint32_t)(esp_timer_get_time() / 1000000));
    ESP_LOGI(TAG, "FP changed: %s slot=%d", user.name, slot);
    return SL_OK;
}

sl_err_t sl_cred_change_rfid(uint8_t user_id, uint32_t timeout_ms) {
    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK) return SL_ERR_NOT_FOUND;

    if (user.has_rfid && SL_I2C_LOCK()) { sl_pn532_remove_card(user_id); SL_I2C_UNLOCK(); }

    if (!SL_I2C_LOCK()) return SL_ERR_NVS;
    sl_pn532_err_t pe = sl_pn532_enroll_card(user_id, timeout_ms);
    SL_I2C_UNLOCK();

    if (pe == SL_PN532_ERR_DUPLICATE) return SL_ERR_DUPLICATE;
    if (pe != SL_PN532_OK)            return SL_ERR_NVS;

    sl_auditlog_append(EVT_USER_UPDATED, user_id, 0,(uint32_t)(esp_timer_get_time() / 1000000));
    ESP_LOGI(TAG, "RFID changed: %s", user.name);
    return SL_OK;
}

sl_err_t sl_cred_remove_all(uint8_t user_id) {
    sl_fp_delete(user_id);
    if (SL_I2C_LOCK()) { sl_pn532_remove_card(user_id); SL_I2C_UNLOCK(); }
    sl_pin_remove(user_id);
    if (DB_LOCK() == pdTRUE) {
        sl_auditlog_append(EVT_USER_UPDATED, user_id, 0,
            (uint32_t)(esp_timer_get_time() / 1000000));
        DB_UNLOCK();
    }
    ESP_LOGI(TAG, "All credentials removed: user %d", user_id);
    return SL_OK;
}