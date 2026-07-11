/* ============================================================================
 * sl_iristest.h  —  Khối TEST_IRIS: chạy thử pipeline mống mắt trên thiết bị
 * ==========================================================================*/

#ifndef SL_IRISTEST_H
#define SL_IRISTEST_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Kích thước đầu vào của model phân đoạn (W=384, H=288). */
#define IRIS_SEG_W   384
#define IRIS_SEG_H   288
#define IRIS_SEG_PX  (IRIS_SEG_W * IRIS_SEG_H)


/* ── Đăng ký & nhận dạng mống mắt với database ─────────────────────────── */
typedef enum {
    IRIS_OP_ENROLL_OK = 0,    /* đăng ký thành công                       */
    IRIS_OP_ENROLL_DUP,       /* trùng người khác, đã từ chối             */
    IRIS_OP_ENROLL_FAIL,      /* lỗi giải mã / phân đoạn / pipeline / lưu  */
    IRIS_OP_IDENTIFY_MATCH,   /* nhận dạng ra một người                   */
    IRIS_OP_IDENTIFY_NONE,    /* không khớp ai trong database             */
    IRIS_OP_IDENTIFY_FAIL,    /* lỗi                                       */
} sl_iris_op_result_t;

void        sl_iris_enroll_scan(void);
int         sl_iris_enroll_count(void);
const char *sl_iris_enroll_name(int idx);

bool sl_iris_enroll_async(uint8_t user_id, int enroll_idx);
bool sl_iris_identify_async(int test_idx);

/* Tầng UI override hàm yếu này để hiển thị kết quả lên màn hình.
 * matched_id: đăng ký trả user_id; trùng/nhận dạng trả id người khớp; -1 nếu không có. */
void sl_iris_op_report(sl_iris_op_result_t res, int matched_id, float score);

void sl_iristest_init(void);

/* Số ảnh .jpg tìm thấy trong /spiffs. */
int sl_iristest_count(void);

/* Tên hiển thị (basename, không kèm đuôi) của ảnh thứ idx. */
const char *sl_iristest_name(int idx);

bool sl_iristest_run_async(int idxA, int idxB);
bool sl_iristest_view_async(int idx);

esp_err_t sl_iris_segment_u8(const uint8_t *gray_288x384,
                             uint8_t masks[4][IRIS_SEG_PX]);

#ifdef __cplusplus
}
#endif

#endif /* SL_IRISTEST_H */
