#include "sl_power.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <string.h>
#include "esp_ldo_regulator.h"

static const char *TAG = "sl_power";

/* ================================================================
 * STATE NỘI BỘ
 * ================================================================ */
static volatile sl_power_state_t s_power_state  = POWER_SLEEP;
static volatile sl_door_state_t  s_door_state   = DOOR_UNKNOWN;
static volatile bool             s_relay_locked  = true;
static volatile bool             s_alarm_active  = false;
static volatile sl_led_mode_t    s_led_mode      = LED_OFF;
static volatile bool             s_led_level     = false; // GPIO level hiện tại

/* FreeRTOS handles */
static SemaphoreHandle_t s_pir_sem    = NULL;  // ISR → power_task
static QueueHandle_t     s_buzz_queue = NULL;  // lệnh buzzer
static QueueHandle_t     s_hsm_queue  = NULL;  // event → HSM

static TimerHandle_t     s_sleep_timer = NULL; // đếm ngược → SLEEP
static TimerHandle_t     s_led_timer   = NULL; // toggle LED

/* Khi true: không cho hệ thống rơi vào SLEEP (HSM bật ở ALARM/ADMIN) */
static volatile bool     s_sleep_inhibit = false;

/* portMUX cho door_state — cập nhật từ ISR, đọc từ task */
static portMUX_TYPE s_door_mux = portMUX_INITIALIZER_UNLOCKED;

/* ================================================================
 * HELPER: Gửi event lên HSM
 * ================================================================ */
static void post_event(sl_event_id_t id) {
    if (!s_hsm_queue) return;
    sl_event_t evt;
    memset(&evt, 0, sizeof(evt));
    evt.id      = id;
    evt.user_id = 0xFF;
    /* pdMS_TO_TICKS(0) = không chờ, bỏ nếu queue đầy */
    if (xQueueSend(s_hsm_queue, &evt, 0) != pdTRUE) {
        ESP_LOGW(TAG, "HSM queue full, dropped event 0x%02X", id);
    }
}

/* ================================================================
 * ISR: PIR — RISING EDGE (LOW → HIGH khi HC-SR501 phát hiện người)
 * ================================================================ */
static void IRAM_ATTR isr_pir(void *arg) {
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_pir_sem, &woken);
    portYIELD_FROM_ISR(woken);
}

/* ================================================================
 * ISR: Door sensor (reed switch) — ANY EDGE
 * ================================================================ */
static void IRAM_ATTR isr_door(void *arg) {
    int level = gpio_get_level(SL_DOOR_GPIO);


    portENTER_CRITICAL_ISR(&s_door_mux);
    s_door_state = (level == 0) ? DOOR_CLOSED : DOOR_OPEN;
    portEXIT_CRITICAL_ISR(&s_door_mux);
    if (!s_hsm_queue) return; 
    
    sl_event_t evt;
    evt.id         = (level == 0) ? PERIPH_EVT_DOOR_CLOSED : PERIPH_EVT_DOOR_OPENED;
    evt.user_id    = 0xFF;
    evt.method     = 0;
    evt.fail_count = 0;
    evt.pin_display[0] = '\0';

    BaseType_t woken = pdFALSE;
    xQueueSendFromISR(s_hsm_queue, &evt, &woken);
    portYIELD_FROM_ISR(woken);
}

/* ================================================================
 * TIMER CALLBACKS
 * ================================================================ */
static void cb_sleep_timeout(TimerHandle_t t) {
    (void)t;
    if (s_power_state == POWER_ACTIVE) {
        ESP_LOGI(TAG, "Inactivity timeout → SLEEP");
        sl_power_sleep();
    }
}

/* Ghi chú: callback "cửa mở quá lâu" đã được gỡ khỏi power.
 * Trước đây nó vừa bắn event, vừa kêu còi, vừa ghi audit, tức là power
 * tự ra quyết định an ninh và hành động chéo tầng. Giờ power chỉ còn báo
 * sự kiện cửa qua ISR (PERIPH_EVT_DOOR_OPENED / _CLOSED), còn HSM sở hữu
 * trọn vẹn timer cửa-mở, quyết định báo động, kêu còi và ghi audit. */



/* ================================================================
 * POWER TASK
 * ================================================================ */
static void power_task(void *arg) {
    ESP_LOGI(TAG, "[power_task] started");
    while (1) {
        xSemaphoreTake(s_pir_sem, portMAX_DELAY);
        ESP_LOGI(TAG, "PIR detected → WAKE");

        if (s_power_state == POWER_SLEEP) {
            ESP_LOGI(TAG, "PIR detected → WAKE");
            sl_power_wake();
        } else {
            sl_power_feed_watchdog();
        }
    }
}

/* ================================================================
 * BUZZER TASK
 * ================================================================ */
static void buzzer_task(void *arg) {
    ESP_LOGI(TAG, "[buzzer_task] started");
    sl_buzz_cmd_t cmd;
    
    // Thêm biến để lưu trạng thái chớp tắt của còi khi báo động
    uint8_t alarm_toggle_state = 0; 

    while (1) {
        // Nếu đang có báo động, chỉ đợi 500ms (để còn chớp tắt còi). 
        // Nếu không có báo động, đợi vô hạn (portMAX_DELAY) để tiết kiệm CPU.
        TickType_t wait_ticks = s_alarm_active ? pdMS_TO_TICKS(300) : portMAX_DELAY;

        // Đọc Queue với thời gian đợi động
        if (xQueueReceive(s_buzz_queue, &cmd, wait_ticks) == pdTRUE) {
            
            // Nếu nhận được lệnh:
            if (s_alarm_active && cmd != BUZZ_ALARM_OFF) continue;

            switch (cmd) {
                case BUZZ_KEY_PRESS:
                    gpio_set_level(SL_BUZZER_GPIO, 1);
                    vTaskDelay(pdMS_TO_TICKS(SL_BUZZER_BEEP_KEY_MS));
                    gpio_set_level(SL_BUZZER_GPIO, 0);
                    break;

                case BUZZ_AUTH_OK:
                    gpio_set_level(SL_BUZZER_GPIO, 1);
                    vTaskDelay(pdMS_TO_TICKS(400));
                    gpio_set_level(SL_BUZZER_GPIO, 0);
                    break;

                case BUZZ_AUTH_FAIL:
                    for (int i = 0; i < 3; i++) {
                        gpio_set_level(SL_BUZZER_GPIO, 1);
                        vTaskDelay(pdMS_TO_TICKS(SL_BUZZER_BEEP_ERR_MS));
                        gpio_set_level(SL_BUZZER_GPIO, 0);
                        if (i < 2) vTaskDelay(pdMS_TO_TICKS(100));
                    }
                    break;

                case BUZZ_LOCKOUT:
                    gpio_set_level(SL_BUZZER_GPIO, 1);
                    vTaskDelay(pdMS_TO_TICKS(2000));
                    gpio_set_level(SL_BUZZER_GPIO, 0);
                    break;

                case BUZZ_ALARM_ON:
                    s_alarm_active = true;
                    alarm_toggle_state = 1; // Khởi tạo còi kêu ngay lập tức
                    gpio_set_level(SL_BUZZER_GPIO, alarm_toggle_state);
                    ESP_LOGW(TAG, "ALARM ON");
                    break;

                case BUZZ_ALARM_OFF:
                    s_alarm_active = false;
                    gpio_set_level(SL_BUZZER_GPIO, 0); // Tắt còi ngay lập tức
                    ESP_LOGI(TAG, "ALARM OFF");
                    break;
            }
        } else {
            // xQueueReceive bị timeout (hết 500ms mà không có lệnh mới)
            // Nếu báo động đang bật, ta đảo trạng thái của còi (Tích tắc)
            if (s_alarm_active) {
                alarm_toggle_state = !alarm_toggle_state; // Đảo trạng thái 1 -> 0 -> 1...
                gpio_set_level(SL_BUZZER_GPIO, alarm_toggle_state);
            }
        }
    }
}

/* ================================================================
 * PUBLIC: sl_power_init
 * ================================================================ */
esp_err_t sl_power_init(void *hsm_queue) {
    s_hsm_queue = (QueueHandle_t)hsm_queue;

    s_pir_sem    = xSemaphoreCreateBinary();
    s_buzz_queue = xQueueCreate(4, sizeof(sl_buzz_cmd_t));
    esp_err_t ret;

    // ==========================================
    // BƯỚC 1: KÍCH HOẠT LDO4 ĐỂ CẤP NGUỒN CHO MIỀN SDIO (GPIO39 - GPIO48)
    // ==========================================
    esp_ldo_channel_handle_t ldo4_handle = NULL;
    
    // Cấu hình LDO4 xuất mức áp 3.3V  
    esp_ldo_channel_config_t ldo_cfg = {
        .chan_id = 4,           // ID = 4 tương ứng LDO4 điều khiển VDD_SDIO trên P4
        .voltage_mv = 3300,     // Thiết lập điện áp 3.3V để đồng bộ mức logic thông dụng
    };

    ESP_LOGI(TAG, "Đang kích hoạt LDO4 để mở khóa miền nguồn VDD_SDIO...");
    ret = esp_ldo_acquire_channel(&ldo_cfg, &ldo4_handle);
    vTaskDelay(pdMS_TO_TICKS(50));
    if (!s_pir_sem || !s_buzz_queue) {
        ESP_LOGE(TAG, "Failed to create semaphore/queue");
        return ESP_ERR_NO_MEM;
    }
    esp_err_t isr_err = gpio_install_isr_service(0);
    if (isr_err != ESP_OK && isr_err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "gpio_install_isr_service failed: %s",
                 esp_err_to_name(isr_err));
        return isr_err;
    }
    gpio_config_t pir_cfg = {
        .pin_bit_mask = (1ULL << SL_PIR_GPIO),
        .mode         = GPIO_MODE_INPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,    // GPIO34 không có pull nội
        .pull_down_en = GPIO_PULLDOWN_DISABLE,   // HC-SR501 tự kéo LOW khi idle
        .intr_type    = GPIO_INTR_POSEDGE,       // RISING: LOW→HIGH = có người
    };
    gpio_config(&pir_cfg);
    gpio_isr_handler_add(SL_PIR_GPIO, isr_pir, NULL);
    ESP_LOGI(TAG, "PIR    GPIO%-2d  RISING EDGE  (HC-SR501)", SL_PIR_GPIO);

    gpio_config_t door_cfg = {
        .pin_bit_mask = (1ULL << SL_DOOR_GPIO),
        .mode         = GPIO_MODE_INPUT_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_ENABLE,      // kéo HIGH khi hở mạch
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_ANYEDGE,        // cả mở lẫn đóng
    };
    gpio_config(&door_cfg);
    gpio_set_level(SL_DOOR_GPIO,1);

    ESP_LOGI(TAG, "Chan 45 la: %d",gpio_get_level(SL_DOOR_GPIO));
    
    gpio_isr_handler_add(SL_DOOR_GPIO, isr_door, NULL);
    int door_level = gpio_get_level(SL_DOOR_GPIO);
    portENTER_CRITICAL(&s_door_mux);
    s_door_state = (door_level == 0) ? DOOR_CLOSED : DOOR_OPEN;
    portEXIT_CRITICAL(&s_door_mux);
    ESP_LOGI(TAG, "Door   GPIO%-2d  ANY EDGE     (state=%s)",
             SL_DOOR_GPIO, s_door_state == DOOR_OPEN ? "OPEN" : "CLOSED");

    gpio_config_t out_cfg = {
        .mode         = GPIO_MODE_OUTPUT,
        .pull_up_en   = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type    = GPIO_INTR_DISABLE,
    };
    out_cfg.pin_bit_mask = (1ULL << SL_RELAY_GPIO);
    gpio_config(&out_cfg);
    gpio_set_level(SL_RELAY_GPIO, SL_RELAY_LOCK_LEVEL);
    s_relay_locked = true;
    ESP_LOGI(TAG, "Relay  GPIO%-2d  OUTPUT       (LOCKED)", SL_RELAY_GPIO);


    out_cfg.pin_bit_mask = (1ULL << SL_BUZZER_GPIO);
    gpio_config(&out_cfg);
    gpio_set_level(SL_BUZZER_GPIO, 0);
    ESP_LOGI(TAG, "Buzzer GPIO%-2d  OUTPUT       (OFF)", SL_BUZZER_GPIO);


    s_sleep_timer = xTimerCreate(
        "sleep",
        pdMS_TO_TICKS(SL_PIR_ACTIVE_TIMEOUT_MS),
        pdFALSE,    // one-shot
        NULL,
        cb_sleep_timeout
    );

    if (!s_sleep_timer ) {
        ESP_LOGE(TAG, "Timer creation failed");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Power module initialized");
    return ESP_OK;
}

/* ================================================================
 * PUBLIC: sl_power_start_tasks
 * ================================================================ */
void sl_power_start_tasks(void) {
    xTaskCreate(power_task,  "pwr",    2048, NULL, 3, NULL);
    xTaskCreate(buzzer_task, "buzz",   1536, NULL, 2, NULL);
    ESP_LOGI(TAG, "power_task + buzzer_task started");
}

/* ================================================================
 * PUBLIC: Power state
 * ================================================================ */
sl_power_state_t sl_power_get_state(void) {
    return s_power_state;
}

void sl_power_wake(void) {
    if (s_power_state == POWER_ACTIVE) {
        /* Đã ACTIVE rồi → chỉ reset timer */
        sl_power_feed_watchdog();
        return;
    }

    s_power_state = POWER_ACTIVE;
    ESP_LOGI(TAG, "SLEEP → ACTIVE (timeout=%ds)",
             SL_PIR_ACTIVE_TIMEOUT_MS / 1000);

    xTimerStart(s_sleep_timer, pdMS_TO_TICKS(10));
    post_event(PERIPH_EVT_PIR_DETECTED);
}

void sl_power_sleep(void) {
    if (s_sleep_inhibit) return;               // ALARM/ADMIN: không cho ngủ
    if (s_power_state == POWER_SLEEP) return;  

    s_power_state = POWER_SLEEP;
    ESP_LOGI(TAG, "ACTIVE → SLEEP");

    xTimerStop(s_sleep_timer, pdMS_TO_TICKS(10));

    post_event(PERIPH_EVT_SLEEP_TIMEOUT);
}

void sl_power_feed_watchdog(void) {
    if (s_sleep_inhibit) return;               // đang cấm ngủ: giữ thức, khỏi đếm
    if (s_power_state == POWER_SLEEP) {
        sl_power_wake();
        return;
    }
    if (s_sleep_timer) {
        xTimerReset(s_sleep_timer, pdMS_TO_TICKS(10));
    }
}

void sl_power_set_sleep_inhibit(bool inhibit) {
    s_sleep_inhibit = inhibit;
    if (inhibit) {
        /* Dừng đếm ngủ ngay để trạng thái nguồn khớp với màn vẫn sáng */
        if (s_sleep_timer) xTimerStop(s_sleep_timer, pdMS_TO_TICKS(10));
    } else {
        /* Bỏ cấm: nếu đang thức thì nạp lại đồng hồ ngủ như bình thường */
        if (s_power_state == POWER_ACTIVE && s_sleep_timer)
            xTimerReset(s_sleep_timer, pdMS_TO_TICKS(10));
    }
}

/* ================================================================
 * PUBLIC: Relay
 * ================================================================ */
void sl_relay_unlock(void) {
    gpio_set_level(SL_RELAY_GPIO, SL_RELAY_UNLOCK_LEVEL);
    s_relay_locked = false;
    ESP_LOGI(TAG, "RELAY UNLOCKED");
}

void sl_relay_lock(void) {
    gpio_set_level(SL_RELAY_GPIO, SL_RELAY_LOCK_LEVEL);
    s_relay_locked = true;
    ESP_LOGI(TAG, "RELAY LOCKED");
}

bool sl_relay_is_locked(void) {
    return s_relay_locked;
}

/* ================================================================
 * PUBLIC: Door sensor
 * ================================================================ */
sl_door_state_t sl_door_get_state(void) {
    portENTER_CRITICAL(&s_door_mux);
    sl_door_state_t state = s_door_state;
    portEXIT_CRITICAL(&s_door_mux);
    return state;
}

/* ================================================================
 * PUBLIC: Buzzer — non-blocking
 * ================================================================ */
void sl_buzzer_cmd(sl_buzz_cmd_t cmd) {
    if (!s_buzz_queue) return;
    /* Gửi không chờ: nếu queue đầy → bỏ lệnh cũ nhất không quan trọng */
    if (xQueueSend(s_buzz_queue, &cmd, 0) != pdTRUE) {
        ESP_LOGD(TAG, "buzzer queue full, cmd %d dropped", cmd);
    }
}

