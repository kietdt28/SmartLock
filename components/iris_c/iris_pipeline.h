/* ============================================================================
 * iris_pipeline.h  —  Pipeline tổng: seg_map -> template, và so khớp.
 * ========================================================================== */

#ifndef IRIS_PIPELINE_H
#define IRIS_PIPELINE_H

#include "iris_common.h"
#include "iris_geometry.h"
#include "iris_normalize.h"
#include "iris_gabor.h"
#include "iris_matcher.h"


/* Trích xuất template từ ảnh xám + 4 mask segmentation.
 *   img_gray   : (H*W) uint8
 *   pupil/iris/eyeball/eyelash_mask: (H*W) uint8 (0/1) từ seg_map đã binarize
 *   kernels    : 2 Gabor kernel (khởi tạo từ iris_gabor_kernels.h)
 *   out        : template kết quả
 * Trả 0 nếu OK. */
int iris_pipeline_extract(const uint8_t *img_gray,
                          const uint8_t *pupil_mask,
                          const uint8_t *iris_mask,
                          const uint8_t *eyeball_mask,
                          const uint8_t *eyelash_mask,
                          int H, int W,
                          const iris_gabor_kernel_t kernels[IRIS_N_FILTERS],
                          iris_template_t *out);

#endif /* IRIS_PIPELINE_H */
