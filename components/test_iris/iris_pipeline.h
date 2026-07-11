/* ============================================================================
 * iris_pipeline.h  —  Header cho pipeline tổng
 * ==========================================================================*/

#ifndef IRIS_PIPELINE_H
#define IRIS_PIPELINE_H

#include "iris_common.h"
#include "iris_geometry.h"
#include "iris_normalize.h"
#include "iris_gabor.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Trích xuất template từ một ảnh đã có sẵn 4 mask nhị phân.
 *   img_gray    : (H*W) uint8, dải [0,255]
 *   pupil_mask  : (H*W) uint8 (0/1)
 *   iris_mask   : (H*W) uint8 (0/1)
 *   eyeball_mask: (H*W) uint8 (0/1)
 *   eyelash_mask: (H*W) uint8 (0/1)
 *   H, W        : kích thước ảnh (ở luồng này là 288 x 384)
 *   kernels     : 2 Gabor kernel đã khởi tạo từ iris_gabor_kernels.h
 *   out         : template kết quả
 * Trả 0 nếu OK, <0 nếu lỗi (xem mã lỗi trong iris_pipeline.c). */
int iris_pipeline_extract(const uint8_t *img_gray,
                          const uint8_t *pupil_mask,
                          const uint8_t *iris_mask,
                          const uint8_t *eyeball_mask,
                          const uint8_t *eyelash_mask,
                          int H, int W,
                          const iris_gabor_kernel_t kernels[IRIS_N_FILTERS],
                          iris_template_t *out);

#ifdef __cplusplus
}
#endif

#endif /* IRIS_PIPELINE_H */
