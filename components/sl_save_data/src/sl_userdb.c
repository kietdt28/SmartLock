#include "sl_userdb.h"
#include "sl_nvs.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>

static const char *TAG        = "userdb";
static const char *NS         = "userdb";   // namespace NVS
static sl_user_t s_db[SL_MAX_USERS];   // mảng 20 slot
static uint8_t   s_count    = 0;        // số slot đang is_active = true
static bool      s_inited   = false;    // đã gọi init() chưa


// Tạo ket để truy cập lấy thông tin các thành viên trong namspace userdb
static void make_key(uint8_t slot, char *out) {
    snprintf(out, 16, "u_%02d", slot);
}

// Lưu thông tin thành viên vào vị trí "slot" trong ns userdb
static sl_err_t _write_slot(uint8_t slot) {
    char key[16];
    make_key(slot, key);
    return sl_nvs_write_blob(NS, key, &s_db[slot], sizeof(sl_user_t));
}

//đọc thông tin thành viên ở "slot"
static sl_err_t _read_slot(uint8_t slot) {
    char key[16];
    make_key(slot, key);
    return sl_nvs_read_blob(NS, key, &s_db[slot], sizeof(sl_user_t));
}

//tìm slot còn trống trong namespace "userdb"
static int _find_free_slot(void) {
    for (int i = 0; i < SL_MAX_USERS; i++) {
        if (!s_db[i].is_active) return i;
    }
    return -1;
}

// Tạo các giá trị mặc định trong lần khởi tạo đầu tiên của namespace này
static sl_err_t _format_new(void) {
    ESP_LOGI(TAG, "First boot detected — formatting userdb");
    memset(s_db, 0, sizeof(s_db));
    s_count = 0;

    sl_err_t err;
    err = sl_nvs_write_u8(NS, "magic", SL_MAGIC_USERDB);
    if (err != SL_OK) return err;
    err = sl_nvs_write_u8(NS, "ver", SL_DB_VERSION);
    if (err != SL_OK) return err;
    err = sl_nvs_write_u8(NS, "count", 0);
    return err;
}

// Đọc thông tin các thành viên đã có trong namespace "userdb" này lưu vào biến global "s_db"
static sl_err_t _load_from_nvs(void) {
    ESP_LOGI(TAG, "Loading userdb from NVS...");
    memset(s_db, 0, sizeof(s_db));

    uint8_t saved_count = 0;
    sl_nvs_read_u8(NS, "count", &saved_count);

    s_count = 0;
    for (int i = 0; i < SL_MAX_USERS; i++) {
        sl_err_t err = _read_slot(i);

        if (err == SL_ERR_NOT_FOUND) {
            /* Slot chưa từng được ghi, coi là slot trống */
            continue;
        }
        if (err != SL_OK) {
            ESP_LOGE(TAG, "Failed to read slot %d: err=%d", i, err);
            /* Lỗi đọc thì coi slot này trống và đi tiếp */
            memset(&s_db[i], 0, sizeof(sl_user_t));
            continue;
        }

        if (s_db[i].is_active) {
            s_count++;
            ESP_LOGI(TAG, "  Loaded user[%d]: %s (role=%d)",
                     i, s_db[i].name, s_db[i].role);
        }
    }

    ESP_LOGI(TAG, "Loaded %d/%d users", s_count, saved_count);
    return SL_OK;
}

//Nếu chưa được tạo; tạo phần vùng trên nvs với namspace là "userdb" khởi tạo biến các biến 
// "magic": mục đích để kieermt ra xem namspace này đã được tạo chưa
// "count": đếm số thành viên
// Nếu được tạo rồi thì load tất cả thông tin thành viên vào biến global "s_db"
// Với kiểu dữ liệu là "sl_user_t"
// Tối đã lưu được 20 người.
sl_err_t sl_userdb_init(void) {
    uint8_t magic = 0;
    sl_err_t err = sl_nvs_read_u8(NS, "magic", &magic);

    if (err == SL_ERR_NOT_FOUND || magic != SL_MAGIC_USERDB) {
        err = _format_new();
    } else {
        err = _load_from_nvs();
    }

    if (err == SL_OK) {
        s_inited = true;
        ESP_LOGI(TAG, "userdb ready, %d users", s_count);
    }
    return err;
}

//Thêm user và vị trí còn trống nếu còn dư chỗ, nếu có thì lưu vào và cập nhật count
// Hết chỗ thì kết thúc
sl_err_t sl_userdb_add(sl_user_t *user) {
    if (!s_inited)              return SL_ERR_NOT_INIT;
    if (!user)                  return SL_ERR_INVALID_ARG;
    if (s_count >= SL_MAX_USERS) return SL_ERR_FULL;

    // /* Kiểm tra trùng fp_slot_id với mọi user đang active */
    // if (user->has_fingerprint) {
    //     for (int n = 0; n < user->fp_count; n++) {
    //         uint8_t s = user->fp_slot_id[n];
    //         for (int i = 0; i < SL_MAX_USERS; i++) {
    //             if (!s_db[i].is_active || !s_db[i].has_fingerprint) continue;
    //             for (int j = 0; j < s_db[i].fp_count; j++) {
    //                 if (s_db[i].fp_slot_id[j] == s) {
    //                     ESP_LOGW(TAG, "fp_slot %d already used by user %d", s, i);
    //                     return SL_ERR_DUPLICATE;
    //                 }
    //             }
    //         }
    //     }
    // }

    // /* Kiểm tra trùng UID thẻ RFID */
    // if (user->has_rfid && user->rfid_uid_len > 0) {
    //     for (int i = 0; i < SL_MAX_USERS; i++) {
    //         if (s_db[i].is_active &&
    //             s_db[i].has_rfid &&
    //             s_db[i].rfid_uid_len == user->rfid_uid_len &&
    //             memcmp(s_db[i].rfid_uid, user->rfid_uid,
    //                    user->rfid_uid_len) == 0) {
    //             ESP_LOGW(TAG, "RFID UID already used by user %d", i);
    //             return SL_ERR_DUPLICATE;
    //         }
    //     }
    // }

    /* Tìm slot trống */
    int slot = _find_free_slot();
    if (slot < 0) return SL_ERR_FULL;   // không nên xảy ra nếu count đúng

    /* Gán id và trạng thái khởi đầu */
    user->id          = (uint8_t)slot;
    user->is_active   = true;
    user->access_count = 0;
    user->fail_count  = 0;

    /* Cập nhật RAM trước */
    memcpy(&s_db[slot], user, sizeof(sl_user_t));
    s_count++;

    /* Ghi NVS sau, nếu lỗi thì rollback RAM */
    sl_err_t err = _write_slot(slot);
    if (err != SL_OK) {
        memset(&s_db[slot], 0, sizeof(sl_user_t));
        s_count--;
        return err;
    }

    /* Cập nhật lại count trong NVS */
    err = sl_nvs_write_u8(NS, "count", s_count);
    if (err != SL_OK) {
        ESP_LOGW(TAG, "Failed to write count to NVS (non-critical)");
    }

    ESP_LOGI(TAG, "Added user[%d]: %s", slot, user->name);
    return SL_OK;
}

// Xóa thông tin một người từ namespace này
sl_err_t sl_userdb_delete(uint8_t id) {
    if (!s_inited)                          return SL_ERR_NOT_INIT;
    if (id >= SL_MAX_USERS)                 return SL_ERR_INVALID_ARG;
    if (!s_db[id].is_active)               return SL_ERR_NOT_FOUND;

    ESP_LOGI(TAG, "Deleting user[%d]: %s", id, s_db[id].name);

    s_db[id].is_active = false;
    s_count--;

    /* Ghi slot đã xoá (is_active = false) xuống NVS */
    sl_err_t err = _write_slot(id);
    if (err != SL_OK) {
        /* Rollback RAM nếu NVS lỗi */
        s_db[id].is_active = true;
        s_count++;
        return err;
    }

    sl_nvs_write_u8(NS, "count", s_count);
    return SL_OK;
}

/*Update thông tin thành viên (ví dụ: vị trí vân tay; mã thẻ từ, mã pin,...)*/
sl_err_t sl_userdb_update(const sl_user_t *user) {
    if (!s_inited)              return SL_ERR_NOT_INIT;
    if (!user)                  return SL_ERR_INVALID_ARG;
    if (user->id >= SL_MAX_USERS) return SL_ERR_INVALID_ARG;
    if (!s_db[user->id].is_active) return SL_ERR_NOT_FOUND;

    /* Sao lưu để rollback nếu NVS lỗi */
    sl_user_t backup;
    memcpy(&backup, &s_db[user->id], sizeof(sl_user_t));

    memcpy(&s_db[user->id], user, sizeof(sl_user_t));
    s_db[user->id].is_active = true;  // đảm bảo không vô tình xoá

    sl_err_t err = _write_slot(user->id);
    if (err != SL_OK) {
        memcpy(&s_db[user->id], &backup, sizeof(sl_user_t));
        return err;
    }

    ESP_LOGI(TAG, "Updated user[%d]: %s", user->id, user->name);
    return SL_OK;
}
/*Tìm thành viên trong biến toàn cục s_db và lưu vào con trỏ out, các hàm bên ui sẽ dùng để hiện thị*/
sl_err_t sl_userdb_find_by_id(uint8_t id, sl_user_t *out) {
    if (!s_inited)              return SL_ERR_NOT_INIT;
    if (id >= SL_MAX_USERS)     return SL_ERR_INVALID_ARG;
    if (!s_db[id].is_active)   return SL_ERR_NOT_FOUND;
    memcpy(out, &s_db[id], sizeof(sl_user_t));
    return SL_OK;
}

/* Tìm xem vị trí vân tay "fp_slot_id" được lưu trong as608
tương ứng với người nào, mục đích để xác thực hiển thị lên màn hình */
sl_err_t sl_userdb_find_by_fp(uint16_t fp_slot_id, sl_user_t *out) {
    if (!s_inited) return SL_ERR_NOT_INIT;
    for (int i = 0; i < SL_MAX_USERS; i++) {
        if (s_db[i].is_active && s_db[i].has_fingerprint) {
            for (int j = 0; j < s_db[i].fp_count; j++) {
                if (s_db[i].fp_slot_id[j] == (uint8_t)fp_slot_id) {
                    memcpy(out, &s_db[i], sizeof(sl_user_t));
                    return SL_OK;
                }
            }
        }
    }
    return SL_ERR_NOT_FOUND;
}

/* Tìm xem mã uid tương ứng với người mà*/
sl_err_t sl_userdb_find_by_rfid(const uint8_t *uid, uint8_t uid_len,
                                  sl_user_t *out) {
    if (!s_inited || !uid || uid_len == 0) return SL_ERR_INVALID_ARG;
    for (int i = 0; i < SL_MAX_USERS; i++) {
        if (s_db[i].is_active &&
            s_db[i].has_rfid &&
            s_db[i].rfid_uid_len == uid_len &&
            memcmp(s_db[i].rfid_uid, uid, uid_len) == 0) {
            memcpy(out, &s_db[i], sizeof(sl_user_t));
            return SL_OK;
        }
    }
    return SL_ERR_NOT_FOUND;
}

/* Tìm xem hash pin này tương ứng với người nào*/
sl_err_t sl_userdb_find_by_pin(const uint8_t *pin_hash, sl_user_t *out) {
    if (!s_inited || !pin_hash) return SL_ERR_INVALID_ARG;
    for (int i = 0; i < SL_MAX_USERS; i++) {
        if (s_db[i].is_active &&
            s_db[i].has_pin &&
            memcmp(s_db[i].pin_hash, pin_hash, SL_PIN_HASH_LEN) == 0) {
            memcpy(out, &s_db[i], sizeof(sl_user_t));
            return SL_OK;
        }
    }
    return SL_ERR_NOT_FOUND;
}


uint8_t sl_userdb_count(void)   { return s_count; }

bool    sl_userdb_is_full(void) { return s_count >= SL_MAX_USERS; }


bool sl_userdb_has_admin(void) {
    for (int i = 0; i < SL_MAX_USERS; i++) {
        if (s_db[i].is_active && s_db[i].role == ROLE_ADMIN)
            return true;
    }
    return false;
}

/*Truyền thông tin của tất cả mọi người ở trong s_db vào out_arr mục đích để hiển thị lên màn hình*/
sl_err_t sl_userdb_get_all(sl_user_t *out_arr, uint8_t *out_count) {
    if (!s_inited || !out_arr || !out_count) return SL_ERR_INVALID_ARG;
    uint8_t n = 0;
    for (int i = 0; i < SL_MAX_USERS; i++) {
        if (s_db[i].is_active) {
            memcpy(&out_arr[n++], &s_db[i], sizeof(sl_user_t));
        }
    }
    *out_count = n;
    return SL_OK;
}

// Cập nhật lịch sử ra vào
sl_err_t sl_userdb_record_access(uint8_t id, bool success,
                                   uint32_t timestamp) {
    if (!s_inited || id >= SL_MAX_USERS || !s_db[id].is_active)
        return SL_ERR_NOT_FOUND;

    if (success) {
        s_db[id].access_count++;
        s_db[id].last_access_time = timestamp;
        s_db[id].fail_count = 0;
    } else {
        s_db[id].fail_count++;
    }

    /* Chỉ ghi slot này, không ghi lại toàn bộ DB */
    return _write_slot(id);
}

//Hiển thị thông tin tất cả mọi người lên Monitor đẻ debug
void sl_userdb_dump(void) {
    ESP_LOGI(TAG, "=== UserDB dump (%d users) ===", s_count);
    for (int i = 0; i < SL_MAX_USERS; i++) {
        if (!s_db[i].is_active) continue;
        ESP_LOGI(TAG, "[%02d] name=%-20s role=%d fp=%d rfid=%d pin=%d",
                 i,
                 s_db[i].name,
                 s_db[i].role,
                 s_db[i].has_fingerprint,
                 s_db[i].has_rfid,
                 s_db[i].has_pin);
    }
}