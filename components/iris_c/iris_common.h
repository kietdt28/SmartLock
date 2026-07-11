/* ============================================================================
 * iris_common.h
 * ========================================================================== */

#ifndef IRIS_COMMON_H
#define IRIS_COMMON_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>


/* --------------------------------------------------------------------------
 * Cấu hình template
 *   PROBE_N_ROWS = 16, PROBE_N_COLS = 256, 2 thành phần (Re, Im)
 *   N_FILTERS    = 2  (hai Gabor filter)
 * -------------------------------------------------------------------------- */
#define IRIS_PROBE_ROWS   16
#define IRIS_PROBE_COLS   256
#define IRIS_N_BITS       2          /* 0 = Real, 1 = Imag */
#define IRIS_N_FILTERS    2

/* Số phần tử bit của MỘT filter: 16 * 256 * 2 = 8192 */
#define IRIS_BITS_PER_FILTER  (IRIS_PROBE_ROWS * IRIS_PROBE_COLS * IRIS_N_BITS)


/* --------------------------------------------------------------------------
 * Cấu hình normalization .
 * -------------------------------------------------------------------------- */
#define IRIS_NORM_ROWS    128        /* res_in_r: số "ring" (chiều cao) */

/* Số cột (chiều phi/angle) của ảnh normalized = số điểm polygon sau
 * extrapolation. open-iris dùng 512 (dphi = 360/512). Đặt làm hằng để cấp
 * phát tĩnh; nếu polygon khác, dùng biến runtime trong hàm tương ứng. */
#define IRIS_NORM_COLS    512


/* --------------------------------------------------------------------------
 * Kiểu số phức đơn giản 
 * -------------------------------------------------------------------------- */
typedef struct {
    float re;
    float im;
} iris_cplx_t;


/* Một template iris đầy đủ cho N_FILTERS filter.
 *   iris_code[f]: bit dấu của Gabor response (Re>0, Im>0)
 *   mask_code[f]: bit "đáng tin" (Re>=thr, Im>=thr) sau fragile-bit refinement
 */
typedef struct {
    uint8_t iris_code[IRIS_N_FILTERS][IRIS_BITS_PER_FILTER];
    uint8_t mask_code[IRIS_N_FILTERS][IRIS_BITS_PER_FILTER];
} iris_template_t;


/* Chỉ số phẳng cho mảng (rows, cols, 2). b thuộc {0, 1}. */
static inline int iris_idx3(int r, int c, int b, int cols)
{
    return (r * cols + c) * IRIS_N_BITS + b;
}

/* Chỉ số phẳng cho mảng (rows, cols). */
static inline int iris_idx2(int r, int c, int cols)
{
    return r * cols + c;
}

#endif /* IRIS_COMMON_H */
