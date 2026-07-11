/* ============================================================================
 * iris_gabor.h  —  Module 2: trích xuất iris code bằng Gabor filter
 * ========================================================================== */

#ifndef IRIS_GABOR_H
#define IRIS_GABOR_H

#include "iris_common.h"


/* Cấu hình một Gabor filter — khớp GABOR_FILTER_1/2 trong step2.py. */
typedef struct {
    int   k_h_phi;         /* kernel_size[0] (theo tham số gốc) */
    int   k_w_rho;         /* kernel_size[1] */
    float sigma_phi;
    float sigma_rho;
    float theta_degrees;
    float lambda_phi;
    bool  dc_correction;
} iris_gabor_filter_cfg_t;


typedef struct {
    int      krows;         /* = w_rho */
    int      kcols;         /* = h_phi */

    const int16_t *re_q15;  /* nếu dùng kernel Q15 nhúng sẵn */
    const int16_t *im_q15;

    float norm_re;          /* sum|re|/2 (theo đơn vị Q15) */
    float norm_im;          /* sum|im|/2 */
} iris_gabor_kernel_t;


/* Cấu hình probe  */
typedef struct {
    int   n_rows;               /* PROBE_N_ROWS = 16 */
    int   n_cols;               /* PROBE_N_COLS = 256 */
    float boundary_rho0;        /* BOUNDARY_RHO[0] = 0.0 */
    float boundary_rho1;        /* BOUNDARY_RHO[1] = 0.0625 */

    float fragile_rmin;         /* FRAGILE_THRESHOLDS[0] */
    float fragile_rmax;         /* FRAGILE_THRESHOLDS[1] */
    float fragile_phi_offset;   /* FRAGILE_THRESHOLDS[2] (rad) */
    bool  mask_is_duplicated;
    float mask_threshold;       /* MASK_THRESHOLD = 0.93 */
} iris_gabor_cfg_t;

/* Lấy cấu hình mặc định*/
void iris_gabor_default_cfg(iris_gabor_cfg_t *cfg);

/* Khởi tạo kernel từ mảng Q15 nhúng sẵn; tự tính norm_re/norm_im. */
void iris_gabor_kernel_from_q15(iris_gabor_kernel_t *k,
                                int krows, int kcols,
                                const int16_t *re_q15,
                                const int16_t *im_q15);

/* Trích xuất template cho MỘT ảnh normalized với 2 kernel.
 *   norm_img : (IRIS_NORM_ROWS x cols) uint8, phẳng row-major
 *   norm_mask: (IRIS_NORM_ROWS x cols) uint8 (0/1), phẳng row-major
 *   cols     : số cột thực của ảnh normalized, ví dụ 512
 *   kernels  : mảng 2 kernel (IRIS_N_FILTERS)
 *   out      : template kết quả
 * Trả 0 nếu OK, <0 nếu lỗi. */
int iris_gabor_extract(const uint8_t *norm_img,
                       const uint8_t *norm_mask,
                       int cols,
                       const iris_gabor_kernel_t kernels[IRIS_N_FILTERS],
                       const iris_gabor_cfg_t *cfg,
                       iris_template_t *out);

#endif /* IRIS_GABOR_H */
