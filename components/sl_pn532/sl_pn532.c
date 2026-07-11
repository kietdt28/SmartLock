#include "sl_pn532.h"
#include "sl_userdb.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "sl_pn532";

static pn532_io_t s_io;
static bool       s_inited = false;


static sl_pn532_err_t _finish_init(void) {
    esp_err_t err = pn532_init(&s_io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pn532_init failed: %s", esp_err_to_name(err));
        pn532_delete_driver(&s_io);
        return SL_PN532_ERR_INIT;
    }

    uint32_t fw = 0;
    err = pn532_get_firmware_version(&s_io, &fw);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "PN532 not responding! Check wiring & I2C-mode jumper.");
        pn532_release(&s_io);
        pn532_delete_driver(&s_io);
        return SL_PN532_ERR_INIT;
    }

    ESP_LOGI(TAG, "PN532 OK — IC=0x%02lX Ver=%lu.%lu",
             (unsigned long)((fw >> 24) & 0xFF),
             (unsigned long)((fw >> 16) & 0xFF),
             (unsigned long)((fw >>  8) & 0xFF));

    s_inited = true;
    return SL_PN532_OK;
}

sl_pn532_err_t sl_pn532_init_with_bus(i2c_master_bus_handle_t bus) {
    ESP_LOGI(TAG, "Initializing PN532 (shared bus)...");
    (void)bus;  
    esp_err_t err = pn532_new_driver_i2c(
        GPIO_NUM_NC, GPIO_NUM_NC,           // sda/scl=NC -> dùng lại bus có sẵn theo port
        SL_PN532_RST, GPIO_NUM_NC,          // irq=NC    -> lib poll STATUS, không cài ISR
        SL_PN532_I2C_PORT, &s_io);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "pn532_new_driver_i2c(shared) failed: %s", esp_err_to_name(err));
        return SL_PN532_ERR_INIT;
    }
    return _finish_init();
}

sl_pn532_err_t sl_pn532_read_card(sl_card_t *out, uint32_t timeout_ms) {
    if (!s_inited || !out) return SL_PN532_ERR_NOT_INIT;

    esp_err_t err = pn532_read_passive_target_id(
        &s_io, PN532_BRTY_ISO14443A_106KBPS,
        out->uid, &out->uid_len, (int32_t)timeout_ms);

    if (err == ESP_ERR_TIMEOUT) return SL_PN532_ERR_NO_CARD;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "read_passive_target_id err: %s", esp_err_to_name(err));
        return SL_PN532_ERR_READ;
    }
    return SL_PN532_OK;
}

sl_pn532_err_t sl_pn532_auth_card(sl_user_t *out_user, uint32_t timeout_ms) {
    if (!s_inited || !out_user) return SL_PN532_ERR_NOT_INIT;

    sl_card_t card;
    sl_pn532_err_t pe = sl_pn532_read_card(&card, timeout_ms);
    
    if (pe != SL_PN532_OK) 
    {
        ESP_LOGW(TAG, "Khong doc duoc the nao");
        return pe;
    }

    sl_err_t db = sl_userdb_find_by_rfid(card.uid, card.uid_len, out_user);
    if (db != SL_OK) {
        char s[32]; sl_pn532_uid_to_str(card.uid, card.uid_len, s);
        ESP_LOGW(TAG, "Unknown card: %s", s);
        return SL_PN532_ERR_READ;       // thẻ lạ 
    }
    return SL_PN532_OK;                 // out_user hợp lệ 
}


sl_pn532_err_t sl_pn532_enroll_card(uint8_t user_id, uint32_t timeout_ms) 
{
    if (!s_inited) return SL_PN532_ERR_NOT_INIT;

    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK) {
        ESP_LOGE(TAG, "User %d not found", user_id);
        return SL_PN532_ERR_NOT_INIT;
    }

    sl_card_t card;
    if (sl_pn532_read_card(&card, timeout_ms) != SL_PN532_OK) return SL_PN532_ERR_NO_CARD;

    sl_user_t existing;
    if (sl_userdb_find_by_rfid(card.uid, card.uid_len, &existing) == SL_OK &&
        existing.id != user_id) {
        ESP_LOGW(TAG, "Card already registered to: %s", existing.name);
        return SL_PN532_ERR_DUPLICATE;
    }

    memcpy(user.rfid_uid, card.uid, card.uid_len);
    user.rfid_uid_len = card.uid_len;
    user.has_rfid     = true;

    if (sl_userdb_update(&user) != SL_OK) {
        ESP_LOGE(TAG, "Save to DB failed");
        return SL_PN532_ERR_READ;
    }

    char s[32]; sl_pn532_uid_to_str(card.uid, card.uid_len, s);
    ESP_LOGI(TAG, "Card %s enrolled for %s", s, user.name);
    return SL_PN532_OK;
}

sl_err_t sl_pn532_remove_card(uint8_t user_id) {
    sl_user_t user;
    if (sl_userdb_find_by_id(user_id, &user) != SL_OK) return SL_ERR_NOT_FOUND;
    if (!user.has_rfid) return SL_OK;

    memset(user.rfid_uid, 0, sizeof(user.rfid_uid));
    user.rfid_uid_len = 0;
    user.has_rfid     = false;
    return sl_userdb_update(&user);
}

void sl_pn532_uid_to_str(const uint8_t *uid, uint8_t uid_len, char *out_str) {
    if (!uid || uid_len == 0 || !out_str) { if (out_str) out_str[0] = '\0'; return; }
    int pos = 0;
    for (int i = 0; i < uid_len; i++) {
        if (i > 0) out_str[pos++] = ':';
        pos += snprintf(&out_str[pos], 4, "%02X", uid[i]);
    }
    out_str[pos] = '\0';
}

void sl_pn532_deinit(void) {
    if (s_inited) {
        pn532_release(&s_io);
        pn532_delete_driver(&s_io);
        s_inited = false;
        ESP_LOGI(TAG, "PN532 deinit done");
    }
}