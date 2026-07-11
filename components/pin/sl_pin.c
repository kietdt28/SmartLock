#include "sl_pin.h"
#include "sl_bus.h"          
#include "sl_userdb.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>
#include "psa/crypto.h"

static const char *TAG = "sl_pin";
static bool s_key_event = false; 

/* ================================================================
 * STATE NỘI BỘ
 * ================================================================ */
static mpr121_handle_t   s_dev          = NULL;   
static bool              s_inited       = false;

static uint16_t          s_prev_status  = 0;      

static char              s_pin_buf[PIN_LENGTH + 1];
static uint8_t           s_pin_len      = 0;
static pin_input_state_t s_state        = PIN_STATE_IDLE;

static int64_t           s_last_press_us = 0;
#define DEBOUNCE_US      50000           // 50ms

static int64_t _now_us(void) { return esp_timer_get_time(); }

sl_pin_err_t sl_pin_init(i2c_master_bus_handle_t bus_handle) {
    ESP_LOGI(TAG, "Initializing MPR121 (addr=0x%02X)...", SL_PIN_MPR121_ADDR);

    psa_status_t psa_stat = psa_crypto_init();
    if (psa_stat != PSA_SUCCESS) {
        ESP_LOGE(TAG, "Failed to initialize PSA Crypto hardware!");
        return SL_PIN_ERR_INIT;
    }

    mpr121_config_t cfg = {
        .int_io_num            = GPIO_NUM_NC,       
        .i2c_bus               = bus_handle,         
        .i2c_address           = SL_PIN_MPR121_ADDR,
        .concurrency_semaphore = g_i2c_mutex,        
        .touch_callback        = NULL,               
        .input_callback        = NULL,
        .i2c_timeout           = 100,               
    };

    esp_err_t err = mpr121_initialize(&cfg, &s_dev);
    if (err != ESP_OK || s_dev == NULL) {
        ESP_LOGE(TAG, "mpr121_initialize failed: %s", esp_err_to_name(err));
        return SL_PIN_ERR_INIT;
    }

    for (uint8_t e = 0; e < 12; e++) {
        mpr121_touch_set_touch_threshold(s_dev, e, 12);   // ngưỡng chạm
        mpr121_touch_set_release_threshold(s_dev, e, 6);  // ngưỡng nhả
    }

    err = mpr121_touch_configure(s_dev, 12, 0, true);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mpr121_touch_configure failed: %s", esp_err_to_name(err));
        return SL_PIN_ERR_INIT;
    }


    mpr121_read_touch_state(s_dev, &s_prev_status);

    memset(s_pin_buf, 0, sizeof(s_pin_buf));
    s_pin_len = 0;
    s_state   = PIN_STATE_IDLE;

    s_inited = true;
    ESP_LOGI(TAG, "MPR121 ready (12 electrodes)");
    return SL_PIN_OK;
}

void sl_pin_deinit(void) {
    s_inited = false;
}

static void _process_key(char key) {
    int x=s_pin_len+1;
    ESP_LOGI(TAG, "Key '%c' (len=%d)", key, x);

    if (key == '#') {
        if (s_pin_len == PIN_LENGTH) {
            s_state = PIN_STATE_READY;
            ESP_LOGI(TAG, "PIN entry complete");
        } else {
            ESP_LOGW(TAG, "# pressed but only %d/%d digits", s_pin_len, PIN_LENGTH);
        }
        return;
    }

    if (key == '*') {
        if (s_pin_len > 0) {
            s_pin_len--;
            s_pin_buf[s_pin_len] = '\0';
            s_state = (s_pin_len == 0) ? PIN_STATE_IDLE : PIN_STATE_ENTERING;
        }
        return;
    }

    if (key >= '0' && key <= '9') {
        if (s_pin_len < PIN_LENGTH) {
            s_pin_buf[s_pin_len++] = key;
            s_pin_buf[s_pin_len]   = '\0';
            s_state = (s_pin_len == PIN_LENGTH) ? PIN_STATE_READY : PIN_STATE_ENTERING;
        } else {
            ESP_LOGW(TAG, "PIN buffer full");
        }
    }
}

sl_pin_err_t sl_pin_poll(void) {
    if (!s_inited) return SL_PIN_ERR_NOT_INIT;
    if (s_state == PIN_STATE_READY) return SL_PIN_OK; 


    if (gpio_get_level(SL_PIN_IRQ_GPIO) == 1) return SL_PIN_OK;

    uint16_t status_now = 0;
    esp_err_t err = mpr121_read_touch_state(s_dev, &status_now);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "mpr121_read_touch_state: %s", esp_err_to_name(err));
        return SL_PIN_ERR_READ;
    }

    uint16_t pressed = status_now & ~s_prev_status;

    if (pressed != 0) {
        int64_t now = _now_us();
        if (now - s_last_press_us < DEBOUNCE_US) {
            s_prev_status = status_now;
            return SL_PIN_OK;
        }
        s_last_press_us = now;

        for (int i = 0; i < 12; i++) {
            if (pressed & (1 << i)) {
                ESP_LOGE("sl_pin","Docduoc %d",i);
                _process_key(SL_KEYMAP[i]);
                s_key_event=true;
                break;  
            }
        }
    }

    s_prev_status = status_now;
    return SL_PIN_OK;
}

pin_input_state_t sl_pin_get_state(void)  { return s_state; }
uint8_t           sl_pin_get_length(void) { return s_pin_len; }

bool sl_pin_consume_key_event(void) {
    bool e = s_key_event;
    s_key_event = false;
    return e;
}
void sl_pin_get_display_str(char *out_str) {
    for (int i = 0; i < PIN_LENGTH; i++)
        out_str[i] = (i < s_pin_len) ? '*' : '_';
    out_str[PIN_LENGTH] = '\0';
}

void sl_pin_reset(void) {
    memset(s_pin_buf, 0, sizeof(s_pin_buf));
    s_pin_len = 0;
    s_state   = PIN_STATE_IDLE;
}


void sl_pin_hash(const char *pin_str, uint8_t *out_hash) {
    size_t hash_len;
    
    // Gọi hàm băm của PSA Crypto
    psa_status_t status = psa_hash_compute(
        PSA_ALG_SHA_256,
        (const uint8_t *)pin_str,
        strlen(pin_str),
        out_hash,
        32,
        &hash_len
    );

    if (status != PSA_SUCCESS) {
        ESP_LOGE(TAG, "PSA Hash computation failed with error code: %d", (int)status);
        memset(out_hash, 0, SL_PIN_HASH_LEN); 
    }
}

pin_auth_result_t sl_pin_auth(sl_user_t *out_user) {
    if (!s_inited)                  return PIN_AUTH_INCOMPLETE;
    if (s_state != PIN_STATE_READY) return PIN_AUTH_INCOMPLETE;

    uint8_t hash[SL_PIN_HASH_LEN];
    sl_pin_hash(s_pin_buf, hash);

    sl_user_t user;
    sl_err_t db_err = sl_userdb_find_by_pin(hash, &user);

    sl_pin_reset();   // xoá buffer bất kể đúng/sai

    if (db_err == SL_OK) {
        if (out_user) memcpy(out_user, &user, sizeof(sl_user_t));
        return PIN_AUTH_OK;
    }
    return PIN_AUTH_WRONG;
}

sl_err_t sl_pin_enroll(uint8_t user_id, uint32_t timeout_ms) {
    if (!s_inited) return SL_ERR_NOT_INIT;

    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK) {
        ESP_LOGE(TAG, "User %d not found", user_id);
        return SL_ERR_NOT_FOUND;
    }

    uint8_t hash_first[SL_PIN_HASH_LEN];
    uint8_t hash_second[SL_PIN_HASH_LEN];
    char    first_pin[PIN_LENGTH + 1];

    /* --- Lần 1 --- */
    ESP_LOGI(TAG, "==> Nhập PIN mới (%d số):", PIN_LENGTH);
    sl_pin_reset();
    int64_t deadline = _now_us() + (int64_t)timeout_ms * 1000;
    while (s_state != PIN_STATE_READY) {
        sl_pin_poll();
        vTaskDelay(pdMS_TO_TICKS(20));
        if (timeout_ms > 0 && _now_us() > deadline) {
            ESP_LOGW(TAG, "Enroll timeout (scan 1)");
            sl_pin_reset();
            return SL_ERR_NOT_FOUND;
        }
    }
    strncpy(first_pin, s_pin_buf, PIN_LENGTH + 1);
    sl_pin_hash(first_pin, hash_first);
    sl_pin_reset();

    /* --- Lần 2 --- */
    ESP_LOGI(TAG, "==> Nhập lại PIN để xác nhận:");
    deadline = _now_us() + (int64_t)timeout_ms * 1000;
    while (s_state != PIN_STATE_READY) {
        sl_pin_poll();
        vTaskDelay(pdMS_TO_TICKS(20));
        if (timeout_ms > 0 && _now_us() > deadline) {
            ESP_LOGW(TAG, "Enroll timeout (scan 2)");
            memset(first_pin, 0, sizeof(first_pin));
            sl_pin_reset();
            return SL_ERR_NOT_FOUND;
        }
    }
    sl_pin_hash(s_pin_buf, hash_second);
    sl_pin_reset();

    if (memcmp(hash_first, hash_second, SL_PIN_HASH_LEN) != 0) {
        ESP_LOGW(TAG, "PIN mismatch giữa 2 lần nhập");
        memset(first_pin, 0, sizeof(first_pin));
        return SL_ERR_INVALID_ARG;
    }

    memcpy(user.pin_hash, hash_first, SL_PIN_HASH_LEN);
    user.has_pin = true;
    memset(first_pin, 0, sizeof(first_pin));

    sl_err_t err = sl_userdb_update(&user);
    if (err != SL_OK) {
        ESP_LOGE(TAG, "Save PIN to DB failed: %d", err);
        return SL_ERR_NVS;
    }
    ESP_LOGI(TAG, "PIN enrolled for '%s'", user.name);
    return SL_OK;
}

sl_err_t sl_pin_remove(uint8_t user_id) {
    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK) return SL_ERR_NOT_FOUND;
    if (!user.has_pin) return SL_OK;

    memset(user.pin_hash, 0, SL_PIN_HASH_LEN);
    user.has_pin = false;
    return sl_userdb_update(&user);
}

void sl_pin_dump_touch_status(void) {
    if (!s_inited) return;
    uint16_t status = 0;
    mpr121_read_touch_state(s_dev, &status);
    printf("MPR121 Touch Status: 0x%04X\n", status);
    for (int i = 0; i < 12; i++)
        printf("ELE%d=%c ", i, (status & (1 << i)) ? 'T' : '-');
    printf("\n");
}