#include "sl_as608.h"
#include "sl_userdb.h"
#include "sl_db_modules.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <string.h>

static const char *TAG = "sl_fp";

/* ================================================================
 * HANDLE — dùng xuyên suốt toàn bộ module
 * ================================================================ */
static as608_handle_t s_handle;
static bool           s_inited = false;

/* Callback báo tiến trình enroll (đăng ký từ tầng giao diện) */
static sl_fp_progress_cb_t s_prog_cb  = NULL;
static void               *s_prog_ctx = NULL;

void sl_fp_set_progress_cb(sl_fp_progress_cb_t cb, void *ctx) {
    s_prog_cb  = cb;
    s_prog_ctx = ctx;
}

/* Phát 1 sự kiện tiến trình nếu có callback. An toàn khi chưa đăng ký. */
static void _fp_progress(sl_fp_event_t ev) {
    if (s_prog_cb) s_prog_cb(ev, s_prog_ctx);
}

static uint32_t _ts(void) {
    return (uint32_t)(esp_timer_get_time() / 1000000ULL);
}

/* ================================================================
 * HAL FUNCTIONS 
 * ================================================================ */
static uint8_t _uart_init(void) {
    uart_config_t cfg = {
        .baud_rate  = AS608_UART_BAUD,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };

    esp_err_t ret = uart_param_config(AS608_UART_PORT, &cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "uart_param_config failed: %s", esp_err_to_name(ret));
        return 1;
    }

    ret = uart_set_pin(AS608_UART_PORT,
                       AS608_UART_TX_PIN, AS608_UART_RX_PIN,
                       UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "uart_set_pin failed: %s", esp_err_to_name(ret));
        return 1;
    }

    ret = uart_driver_install(AS608_UART_PORT,
                              AS608_BUF_SIZE * 2,
                              AS608_BUF_SIZE * 2,
                              0, NULL, 0);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "uart_driver_install failed: %s", esp_err_to_name(ret));
        return 1;
    }

    ESP_LOGI(TAG, "UART%d init OK (TX=%d RX=%d baud=%d)",
             AS608_UART_PORT, AS608_UART_TX_PIN,
             AS608_UART_RX_PIN, AS608_UART_BAUD);
    return 0;
}

static uint8_t _uart_deinit(void) {
    esp_err_t ret = uart_driver_delete(AS608_UART_PORT);
    return (ret == ESP_OK) ? 0 : 1;
}

static uint8_t _uart_write(uint8_t *data, uint16_t len) {
    int sent = uart_write_bytes(AS608_UART_PORT, (const char *)data, len);
    if (sent < 0 || (uint16_t)sent != len) {
        ESP_LOGE(TAG, "uart_write_bytes failed (sent=%d)", sent);
        return 1;
    }
    return 0;
}

static uint16_t _uart_read(uint8_t *buf, uint16_t len) {
    int n = uart_read_bytes(AS608_UART_PORT, buf, len, pdMS_TO_TICKS(200));
    return (n < 0) ? 0 : (uint16_t)n;
}


static uint8_t _uart_flush(void) {
    return (uart_flush_input(AS608_UART_PORT) == ESP_OK) ? 0 : 1;
}

static void _delay_ms(uint32_t ms) {
    vTaskDelay(pdMS_TO_TICKS(ms));
}


static void _debug_print(const char *const fmt, ...) {

    ESP_LOGI(TAG, "%s", fmt);
}

/* ================================================================
 * HELPER NỘIBỘ
 * ================================================================ */
static sl_fp_err_t _capture_to_buffer(as608_buffer_number_t buf_num) {
    as608_status_t status;

    for (int attempt = 0; attempt < AS608_ENROLL_RETRY_MAX; attempt++) {

        /* Bước 1: Chụp ảnh */
        uint8_t res = as608_get_image(&s_handle, AS608_CHIP_ADDR, &status);
        if (res != 0) {
            ESP_LOGE(TAG, "as608_get_image() call failed (res=%d)", res);
            return SL_FP_ERR_CHIP;
        }

        if (status == AS608_STATUS_NO_FINGERPRINT) {
            /* Không có ngón tay */
            return SL_FP_ERR_NO_FINGER;
        }

        if (status != AS608_STATUS_OK) {
            /* Ảnh kém: khô, ướt, bẩn, ít đặc trưng → thử lại */
            ESP_LOGW(TAG, "Image quality issue (status=0x%02X), retry %d/%d",
                     status, attempt + 1, AS608_ENROLL_RETRY_MAX);
            _delay_ms(200);
            continue;
        }

        /* Bước 2: Tạo đặc trưng từ ảnh → CharBuffer[buf_num] */
        res = as608_generate_feature(&s_handle, AS608_CHIP_ADDR, buf_num, &status);
        if (res != 0) {
            ESP_LOGE(TAG, "as608_generate_feature() call failed");
            return SL_FP_ERR_CHIP;
        }

        if (status == AS608_STATUS_OK) {
            ESP_LOGI(TAG, "Feature captured to buffer %d OK", buf_num);
            return SL_FP_OK;
        }

        /* Ảnh có nhưng đặc trưng kém → thử lại */
        ESP_LOGW(TAG, "Feature gen issue (status=0x%02X), retry %d/%d",
                 status, attempt + 1, AS608_ENROLL_RETRY_MAX);
        _delay_ms(200);
    }

    ESP_LOGE(TAG, "Capture failed after %d attempts", AS608_ENROLL_RETRY_MAX);
    return SL_FP_ERR_IMAGE;
}

/* ================================================================
 * HELPER: Tìm slot trống trong chip
 * ================================================================ */
sl_fp_err_t sl_fp_find_free_slot(uint16_t *out_slot) {
    as608_status_t status;
    uint8_t table[32];

    uint8_t res = as608_get_index_table(&s_handle, AS608_CHIP_ADDR,
                                         0, table, &status);
    if (res != 0 || status != AS608_STATUS_OK) {
        ESP_LOGE(TAG, "get_index_table failed (res=%d status=0x%02X)",
                 res, status);
        return SL_FP_ERR_CHIP;
    }

    for (int i = 0; i < 32; i++) {
        for (int j = 0; j < 8; j++) {
            uint16_t slot = (uint16_t)(i * 8 + j);
            if (slot >= AS608_MAX_PAGE) {
                ESP_LOGE(TAG, "Chip library full!");
                return SL_FP_ERR_LIB_FULL;
            }
            if (!(table[i] & (1 << j))) {
                *out_slot = slot;
                ESP_LOGI(TAG, "Free slot found: %d", slot);
                return SL_FP_OK;
            }
        }
    }

    return SL_FP_ERR_LIB_FULL;
}

/* ================================================================
 * PUBLIC: sl_fp_init
 * ================================================================ */
sl_fp_err_t sl_fp_init(void) {
    ESP_LOGI(TAG, "Initializing AS608 fingerprint sensor...");

    /* Xoá handle về 0, gán function pointers */
    DRIVER_AS608_LINK_INIT(&s_handle, as608_handle_t);
    DRIVER_AS608_LINK_UART_INIT(&s_handle,    _uart_init);
    DRIVER_AS608_LINK_UART_DEINIT(&s_handle,  _uart_deinit);
    DRIVER_AS608_LINK_UART_WRITE(&s_handle,   _uart_write);
    DRIVER_AS608_LINK_UART_READ(&s_handle,    _uart_read);
    DRIVER_AS608_LINK_UART_FLUSH(&s_handle,   _uart_flush);
    DRIVER_AS608_LINK_DELAY_MS(&s_handle,     _delay_ms);
    DRIVER_AS608_LINK_DEBUG_PRINT(&s_handle,  _debug_print);

    uint8_t res = as608_init(&s_handle, AS608_CHIP_ADDR);
    if (res != 0) {
        ESP_LOGE(TAG, "as608_init failed (res=%d) — check wiring & baud rate", res);
        return SL_FP_ERR_INIT;
    }

    s_inited = true;
    ESP_LOGI(TAG, "AS608 ready (packet_size=%d)", s_handle.packet_size);
    return SL_FP_OK;
}

void sl_fp_deinit(void) {
    if (s_inited) {
        as608_deinit(&s_handle);
        s_inited = false;
        ESP_LOGI(TAG, "AS608 deinit done");
    }
}


sl_fp_err_t sl_fp_auth(sl_user_t *out_user) {
    if (!s_inited || !out_user) return SL_FP_ERR_NOT_INIT;


    sl_fp_err_t fp_err = _capture_to_buffer(AS608_BUFFER_NUMBER_1);
    if (fp_err == SL_FP_ERR_NO_FINGER) return SL_FP_ERR_NO_FINGER;
    if (fp_err != SL_FP_OK)            return SL_FP_ERR_IMAGE;

    as608_status_t status;
    uint16_t found_page = 0, score = 0;

    uint8_t res = as608_high_speed_search(
        &s_handle, AS608_CHIP_ADDR,
        AS608_BUFFER_NUMBER_1,
        AS608_START_PAGE, AS608_MAX_PAGE,
        &found_page, &score, &status
    );

    if (res != 0) {
        ESP_LOGE(TAG, "high_speed_search call failed");
        return SL_FP_ERR_CHIP;
    }

    if (status == AS608_STATUS_NOT_FOUND || status == AS608_STATUS_NOT_MATCH) {
        ESP_LOGW(TAG, "Fingerprint not found in chip library");
        return SL_FP_ERR_NO_MATCH;
    }

    if (status != AS608_STATUS_OK) {
        ESP_LOGE(TAG, "Search error: 0x%02X", status);
        return SL_FP_ERR_CHIP;
    }

    ESP_LOGI(TAG, "Chip match: slot=%d score=%d", found_page, score);


    sl_err_t db_err = sl_userdb_find_by_fp(found_page, out_user);
    if (db_err == SL_ERR_NOT_FOUND) {

        ESP_LOGW(TAG, "Slot %d found in chip but no user in DB", found_page);
        return SL_FP_ERR_NOT_FOUND;
    }

    if (out_user->role == ROLE_GUEST && out_user->valid_until != 0) {
        if (_ts() > out_user->valid_until) {
            ESP_LOGW(TAG, "Guest %s: access expired", out_user->name);
            return SL_FP_ERR_NO_MATCH;
        }
    }

    ESP_LOGI(TAG, "Auth OK: %s (role=%d, score=%d)",
             out_user->name, out_user->role, score);
    return SL_FP_OK;
}

 static sl_fp_err_t fp_wait_present(uint32_t timeout_ms)
{
    as608_status_t st;
    int64_t t=esp_timer_get_time();
    for (;;) {
        if (as608_get_image(&s_handle, AS608_CHIP_ADDR, &st) == 0 && st == AS608_STATUS_OK)
            return SL_FP_OK;
        if (esp_timer_get_time()- t  >= 1000*timeout_ms) return SL_FP_ERR_TIMEOUT;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* Chờ tới khi NHẤC tay ra (get_image báo không có vân) */
static sl_fp_err_t fp_wait_removed(uint32_t timeout_ms)
{
    as608_status_t st;
    int64_t t=esp_timer_get_time();
    for (;;) {
        if (as608_get_image(&s_handle, AS608_CHIP_ADDR, &st) == 0 && st == AS608_STATUS_NO_FINGERPRINT)
            return SL_FP_OK;
        if (esp_timer_get_time()- t >= 1000*timeout_ms) return SL_FP_ERR_TIMEOUT;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}
 
sl_fp_err_t sl_fp_enroll(uint8_t user_id, uint16_t *out_slot) {
    if (!s_inited) return SL_FP_ERR_NOT_INIT;

    /* Kiểm tra user tồn tại */
    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK) {
        ESP_LOGE(TAG, "User %d not found in DB", user_id);
        return SL_FP_ERR_NOT_FOUND;
    }
    if (user.fp_count >= SL_MAX_FP_PER_USER) {
        ESP_LOGW(TAG, "User %d da du %d van tay", user_id, SL_MAX_FP_PER_USER);
        return SL_FP_ERR_FP_FULL;
    }

    /* Tìm slot trống trong chip */
    uint16_t free_slot = 0;
    sl_fp_err_t err = sl_fp_find_free_slot(&free_slot);
    if (err != SL_FP_OK) return err;

    ESP_LOGI(TAG, "Enrolling '%s' into chip slot %d", user.name, free_slot);

    /* ---- Lần chụp 1 ----*/
    _fp_progress(SL_FP_EV_PLACE_1);
    ESP_LOGI(TAG, "==> Place finger (scan 1/2)");
    if (fp_wait_present(AS608_WAIT_PRESENT_MS) != SL_FP_OK) 
    {
        ESP_LOGI(TAG, "==>error time out");
        return SL_FP_ERR_TIMEOUT;
    }
    _delay_ms(AS608_SETTLE_MS);
    err = _capture_to_buffer(AS608_BUFFER_NUMBER_1);
    if (err != SL_FP_OK) {
        ESP_LOGE(TAG, "Scan 1 failed: %d", err);
        return err;
    }
    _fp_progress(SL_FP_EV_OK_1);

    /* ---- Nhấc tay ----*/
    _fp_progress(SL_FP_EV_LIFT);
    ESP_LOGI(TAG, "==> Lift finger...");
    _delay_ms(AS608_LIFT_GRACE_MS);
    if (fp_wait_removed(AS608_WAIT_REMOVE_MS) != SL_FP_OK) return SL_FP_ERR_TIMEOUT;

    /* ---- Lần chụp 2 ----*/
    _fp_progress(SL_FP_EV_PLACE_2);
    ESP_LOGI(TAG, "==> Place finger again (scan 2/2)");
    _delay_ms(AS608_REPLACE_GUARD_MS);
    if (fp_wait_present(AS608_WAIT_PRESENT_MS) != SL_FP_OK) return SL_FP_ERR_TIMEOUT;
    _delay_ms(AS608_SETTLE_MS);
    err = _capture_to_buffer(AS608_BUFFER_NUMBER_2);
    if (err != SL_FP_OK) {
        ESP_LOGE(TAG, "Scan 2 failed: %d", err);
        return err;
    }
    _fp_progress(SL_FP_EV_OK_2);

    as608_status_t status;
    uint8_t res = as608_combine_feature(&s_handle, AS608_CHIP_ADDR, &status);
    if (res != 0 || status != AS608_STATUS_OK) {
        ESP_LOGE(TAG, "combine_feature failed (res=%d status=0x%02X)",
                 res, status);
        return SL_FP_ERR_IMAGE;
    }
    ESP_LOGI(TAG, "Template combined OK");

  
    res = as608_store_feature(&s_handle, AS608_CHIP_ADDR,
                              AS608_BUFFER_NUMBER_1,
                              free_slot, &status);
    if (res != 0 || status != AS608_STATUS_OK) {
        ESP_LOGE(TAG, "store_feature failed (res=%d status=0x%02X)",
                 res, status);
        return SL_FP_ERR_CHIP;
    }
    ESP_LOGI(TAG, "Template stored at chip slot %d", free_slot);

    user.fp_slot_id[user.fp_count++] = (uint8_t)free_slot;
    user.has_fingerprint = true;

    if (sl_userdb_update(&user) != SL_OK) {
        ESP_LOGE(TAG, "DB update failed, rolling back chip slot %d", free_slot);
        as608_delete_feature(&s_handle, AS608_CHIP_ADDR,
                             free_slot, 1, &status);
        return SL_FP_ERR_DB;
    }

    if (out_slot) *out_slot = free_slot;

    ESP_LOGI(TAG, "Enroll done: user='%s' chip_slot=%d", user.name, free_slot);
    return SL_FP_OK;
}

sl_fp_err_t sl_fp_delete(uint8_t user_id) {
    if (!s_inited) return SL_FP_ERR_NOT_INIT;

    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK) {
        return SL_FP_ERR_NOT_FOUND;
    }

    if (!user.has_fingerprint || user.fp_count == 0) {
        ESP_LOGW(TAG, "User %s khong co van de xoa", user.name);
        return SL_FP_OK;
    }

    as608_status_t status;
    for (int i = 0; i < user.fp_count; i++) {
        uint8_t slot = user.fp_slot_id[i];
        uint8_t res = as608_delete_feature(&s_handle, AS608_CHIP_ADDR,
                                           slot, 1, &status);
        if (res != 0 || status != AS608_STATUS_OK) {
            /* Lỗi 1 slot vẫn xóa tiếp các slot còn lại để dọn sạch chip */
            ESP_LOGE(TAG, "delete_feature slot %d failed (status=0x%02X)",
                     slot, status);
        }
    }

    memset(user.fp_slot_id, 0, sizeof user.fp_slot_id);
    user.fp_count        = 0;
    user.has_fingerprint = false;

    if (sl_userdb_update(&user) != SL_OK) {
        return SL_FP_ERR_DB;
    }

    ESP_LOGI(TAG, "Da xoa toan bo van cua '%s'", user.name);
    return SL_FP_OK;
}
sl_fp_err_t sl_fp_delete_one(uint8_t user_id, uint8_t slot) {
    if (!s_inited) return SL_FP_ERR_NOT_INIT;

    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK)
        return SL_FP_ERR_NOT_FOUND;

    /* Xác định vị trí của slot trong mảng nén */
    int k = -1;
    for (int i = 0; i < user.fp_count; i++) {
        if (user.fp_slot_id[i] == slot) { k = i; break; }
    }
    if (k < 0) {
        ESP_LOGW(TAG, "Slot %d khong thuoc user %d", slot, user_id);
        return SL_FP_ERR_NOT_FOUND;
    }

    as608_status_t status;
    uint8_t res = as608_delete_feature(&s_handle, AS608_CHIP_ADDR,
                                       slot, 1, &status);
    if (res != 0 || status != AS608_STATUS_OK) {
        ESP_LOGE(TAG, "delete_feature failed (res=%d status=0x%02X)",
                 res, status);
        return SL_FP_ERR_CHIP;
    }

    /* Dồn mảng: bỏ phần tử k, các phần tử sau dịch lên một bậc */
    for (int i = k; i + 1 < user.fp_count; i++)
        user.fp_slot_id[i] = user.fp_slot_id[i + 1];
    user.fp_count--;
    user.fp_slot_id[user.fp_count] = 0;
    user.has_fingerprint = (user.fp_count > 0);

    if (sl_userdb_update(&user) != SL_OK)
        return SL_FP_ERR_DB;

    ESP_LOGI(TAG, "Da xoa van slot %d cua '%s', con %d van",
             slot, user.name, user.fp_count);
    return SL_FP_OK;
}

sl_fp_err_t sl_fp_delete_all(void) {
    if (!s_inited) return SL_FP_ERR_NOT_INIT;

    as608_status_t status;
    uint8_t res = as608_empty_all_feature(&s_handle, AS608_CHIP_ADDR, &status);
    if (res != 0 || status != AS608_STATUS_OK) {
        ESP_LOGE(TAG, "empty_all_feature failed (status=0x%02X)", status);
        return SL_FP_ERR_CHIP;
    }

    ESP_LOGW(TAG, "All fingerprint templates deleted from chip!");
    return SL_FP_OK;
}


sl_fp_err_t sl_fp_get_count(uint16_t *out_count) {
    if (!s_inited || !out_count) return SL_FP_ERR_NOT_INIT;

    as608_status_t status;
    uint8_t res = as608_get_valid_template_number(
        &s_handle, AS608_CHIP_ADDR, out_count, &status);

    if (res != 0 || status != AS608_STATUS_OK) {
        return SL_FP_ERR_CHIP;
    }

    ESP_LOGI(TAG, "Chip has %d templates", *out_count);
    return SL_FP_OK;
}