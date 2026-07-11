#include "sl_irisdb.h"
#include "sl_userdb.h"
#include "esp_log.h"
#include "esp_heap_caps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "irisdb";

/* --------------------------------------------------------------------------
 * Tiện ích
 * ------------------------------------------------------------------------*/

/* Dựng đường dẫn file template của một người dùng. SPIFFS là hệ thống file
 * phẳng nên dùng tên có tiền tố thay cho thư mục con. */
static void iris_path(uint8_t id, char *buf, size_t n)
{
    snprintf(buf, n, "/spiffs/iris_%02u.bin", (unsigned)id);
}

/* Cấp phát ưu tiên PSRAM, dự phòng RAM nội nếu PSRAM hết. */
static void *iris_alloc(size_t sz)
{
    void *p = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM);
    if (!p) p = malloc(sz);
    return p;
}

/* --------------------------------------------------------------------------
 * Khởi tạo
 * ------------------------------------------------------------------------*/
void sl_irisdb_init(void)
{
    /* SPIFFS đã được sl_iristest_init() mount tại /spiffs. Ở đây chỉ thử ghi
     * một file tạm để xác nhận phân vùng dùng được rồi xoá ngay. */
    FILE *probe = fopen("/spiffs/.irisdb", "wb");
    if (probe) {
        fclose(probe);
        remove("/spiffs/.irisdb");
        ESP_LOGI(TAG, "irisdb san sang (SPIFFS ghi duoc)");
    } else {
        ESP_LOGW(TAG, "Khong ghi duoc /spiffs — kiem tra SPIFFS da mount chua");
    }
}

/* --------------------------------------------------------------------------
 * Kiểm tra tồn tại
 * ------------------------------------------------------------------------*/\

bool sl_irisdb_has(uint8_t user_id)
{
    char path[48];
    iris_path(user_id, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

/* --------------------------------------------------------------------------
 * Lưu template + bật cờ has_iris
 * ------------------------------------------------------------------------*/

//Lưu tên mã code tpl vào trong phân vùng spiffs với tên là use_id.bin
sl_err_t sl_irisdb_store(uint8_t user_id, const iris_template_t *tpl)
{
    if (!tpl) return SL_ERR_INVALID_ARG;

    char path[48];
    iris_path(user_id, path, sizeof path);

    FILE *f = fopen(path, "wb");
    if (!f) {
        ESP_LOGE(TAG, "Khong mo duoc %s de ghi", path);
        return SL_ERR_NVS;
    }
    size_t n = fwrite(tpl, 1, sizeof(*tpl), f);
    fclose(f);

    if (n != sizeof(*tpl)) {
        ESP_LOGE(TAG, "Ghi thieu (%u/%u byte), bo file", (unsigned)n, (unsigned)sizeof(*tpl));
        remove(path);
        return SL_ERR_NVS;
    }

    /* Đồng bộ cờ trong userdb để file template và cờ luôn khớp nhau. */
    sl_user_t u;
    if (sl_userdb_find_by_id(user_id, &u) == SL_OK) {
        if (!u.has_iris) {
            u.has_iris = true;
            sl_userdb_update(&u);
        }
    }

    ESP_LOGI(TAG, "Da luu mong mat cho user %u (%u byte)",
             (unsigned)user_id, (unsigned)sizeof(*tpl));
    return SL_OK;
}

//Load mã code của user_idf từ spiffs/user_idf.bin vào vùng nhớ có địa chỉ out
sl_err_t sl_irisdb_load(uint8_t user_id, iris_template_t *out)
{
    if (!out) return SL_ERR_INVALID_ARG;

    char path[48];
    iris_path(user_id, path, sizeof path);

    FILE *f = fopen(path, "rb");
    if (!f) return SL_ERR_NOT_FOUND;

    size_t n = fread(out, 1, sizeof(*out), f);
    fclose(f);

    if (n != sizeof(*out)) {
        ESP_LOGE(TAG, "Doc thieu %s (%u/%u byte)", path,
                 (unsigned)n, (unsigned)sizeof(*out));
        return SL_ERR_NVS;
    }
    return SL_OK;
}

// Xóa mã code của người user_id
sl_err_t sl_irisdb_delete(uint8_t user_id)
{
    char path[48];
    iris_path(user_id, path, sizeof path);
    remove(path);   /* remove không lỗi nghiêm trọng nếu file không tồn tại */

    sl_user_t u;
    if (sl_userdb_find_by_id(user_id, &u) == SL_OK) {
        if (u.has_iris) {
            u.has_iris = false;
            sl_userdb_update(&u);
        }
    }

    ESP_LOGI(TAG, "Da xoa mong mat cua user %u", (unsigned)user_id);
    return SL_OK;
}

// Tìm người khớp nhất
int sl_irisdb_identify(const iris_template_t *probe, iris_match_result_t *out_best)
{
    iris_matcher_cfg_t mcfg;
    iris_matcher_default_cfg(&mcfg);

    iris_match_result_t best;
    best.score     = 1.0f;                       /* xa nhất có thể */
    best.rotation  = 0;
    best.verdict   = false;
    best.threshold = mcfg.verdict_threshold;
    int best_id = -1;

    if (out_best) *out_best = best;
    if (!probe) return -1;

    /* Lấy danh sách người dùng đang hoạt động từ cache RAM của userdb. */
    sl_user_t users[SL_MAX_USERS];
    uint8_t n = 0;
    if (sl_userdb_get_all(users, &n) != SL_OK) return -1;

    /* Một bộ đệm gallery dùng lại cho mọi người để khỏi cấp phát nhiều lần. */
    iris_template_t *gal = (iris_template_t *)iris_alloc(sizeof(iris_template_t));
    if (!gal) {
        ESP_LOGE(TAG, "Khong cap phat duoc bo dem gallery (%u byte)",
                 (unsigned)sizeof(iris_template_t));
        return -1;
    }

    int compared = 0;
    for (uint8_t i = 0; i < n; ++i) {
        if (!users[i].has_iris) continue;
        if (sl_irisdb_load(users[i].id, gal) != SL_OK) continue;

        iris_match_result_t r;
        iris_hamming_match(probe, gal, NULL, &mcfg, &r);
        compared++;

        /* Điểm Hamming càng nhỏ càng giống; giữ lại người có điểm thấp nhất. */
        if (r.score < best.score) {
            best    = r;
            best_id = users[i].id;
        }
    }

    free(gal);

    /* Khớp khi người gần nhất có điểm dưới ngưỡng kết luận. */
    bool matched = (best_id >= 0) && (best.score < best.threshold);

    ESP_LOGI(TAG, "Identify: so %d nguoi, best_id=%d score=%.4f -> %s",
             compared, best_id, best.score, matched ? "KHOP" : "khong khop");

    if (out_best) {
        *out_best = best;
        out_best->verdict = matched;
    }
    return matched ? best_id : -1;
}
