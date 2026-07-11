#ifndef SL_IRISDB_H
#define SL_IRISDB_H

#include "iris_common.h"    /* iris_template_t            */
#include "iris_matcher.h"   /* iris_match_result_t        */
#include "sl_types.h"       /* sl_err_t, SL_MAX_USERS     */

#ifdef __cplusplus
extern "C" {
#endif

/* Khởi tạo module. Gọi MỘT LẦN lúc boot, SAU khi SPIFFS đã mount. */
void sl_irisdb_init(void);

/* Người dùng id đã có template mống mắt lưu trên SPIFFS chưa. */
bool sl_irisdb_has(uint8_t user_id);

/* Lưu template cho user_id (ghi đè nếu đã có) và bật cờ has_iris. */
sl_err_t sl_irisdb_store(uint8_t user_id, const iris_template_t *tpl);

/* Nạp template của user_id vào out. Trả SL_ERR_NOT_FOUND nếu chưa đăng ký. */
sl_err_t sl_irisdb_load(uint8_t user_id, iris_template_t *out);

/* Xoá template của user_id và hạ cờ has_iris. Không lỗi nếu chưa có file. */
sl_err_t sl_irisdb_delete(uint8_t user_id);
int sl_irisdb_identify(const iris_template_t *probe, iris_match_result_t *out_best);

#ifdef __cplusplus
}
#endif

#endif /* SL_IRISDB_H */
