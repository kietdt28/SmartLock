#include "sl_nvs.h"
#include "esp_log.h"

static const char *TAG = "sl_nvs";


static sl_err_t map_err(esp_err_t e) {
    if (e == ESP_OK)                    return SL_OK;
    if (e == ESP_ERR_NVS_NOT_FOUND)     return SL_ERR_NOT_FOUND;
    ESP_LOGE(TAG, "NVS error: %s", esp_err_to_name(e));
    return SL_ERR_NVS;
}

sl_err_t sl_nvs_init(void) {
    esp_err_t err = nvs_flash_init();

    if (err == ESP_ERR_NVS_NO_FREE_PAGES ||
        err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS partition corrupt, erasing...");
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }

    return map_err(err);
}

sl_err_t sl_nvs_write_blob(const char *ns, const char *key,
                            const void *data, size_t size) {
    nvs_handle_t h;

    /* Mở namespace ở chế độ READ_WRITE: tạo mới nếu chưa có, mở nếu đã có */
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err != ESP_OK) return map_err(err);

    /* Ghi nhị phân, NVS lưu nguyên xi byte mà không quan tâm nội dung */
    err = nvs_set_blob(h, key, data, size);
    if (err != ESP_OK) {
        nvs_close(h);
        return map_err(err);
    }

    /* Chỉ commit mới thật sự flush xuống Flash */
    err = nvs_commit(h);
    nvs_close(h);
    return map_err(err);
}

sl_err_t sl_nvs_read_blob(const char *ns, const char *key,
                           void *out, size_t size) {
    nvs_handle_t h;

    /* Mở READ_ONLY cho an toàn, tránh vô tình ghi đè */
    esp_err_t err = nvs_open(ns, NVS_READONLY, &h);
    if (err != ESP_OK) {
        return map_err(err);
    }

    /* Truyền &size để NVS kiểm tra khớp kích thước; lệch size sẽ báo lỗi */
    err = nvs_get_blob(h, key, out, &size);
    nvs_close(h);
    return map_err(err);
}

/**
 * @brief  Ghi một byte (magic, count, cờ trạng thái).
 */
sl_err_t sl_nvs_write_u8(const char *ns, const char *key, uint8_t val) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err != ESP_OK) return map_err(err);
    err = nvs_set_u8(h, key, val);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return map_err(err);
}

/**
 * @brief  Đọc một byte.
 */
sl_err_t sl_nvs_read_u8(const char *ns, const char *key, uint8_t *out) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READONLY, &h);
    if (err != ESP_OK) return map_err(err);
    err = nvs_get_u8(h, key, out);
    nvs_close(h);
    return map_err(err);
}

/**
 * @brief  Ghi bốn byte (timestamp, bộ đếm).
 */
sl_err_t sl_nvs_write_u32(const char *ns, const char *key, uint32_t val) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err != ESP_OK) return map_err(err);
    err = nvs_set_u32(h, key, val);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return map_err(err);
}

/**
 * @brief  Đọc bốn byte.
 */
sl_err_t sl_nvs_read_u32(const char *ns, const char *key, uint32_t *out) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READONLY, &h);
    if (err != ESP_OK) return map_err(err);
    err = nvs_get_u32(h, key, out);
    nvs_close(h);
    return map_err(err);
}

/**
 * @brief  Xoá một key khỏi namespace rồi commit.
 */
sl_err_t sl_nvs_erase_key(const char *ns, const char *key) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err != ESP_OK) return map_err(err);
    err = nvs_erase_key(h, key);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return map_err(err);
}