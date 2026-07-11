/* ============================================================================
 * iris_matcher.h  —  Module 3: so khớp hai iris template bằng Hamming distance
 * ========================================================================== */

#ifndef IRIS_MATCHER_H
#define IRIS_MATCHER_H

#include "iris_common.h"


/* Cấu hình matcher*/
typedef struct {
    int   rotation_shift;      /* cột shift tối đa mỗi chiều, mặc định 15 */
    bool  normalise;           /* bật normalized HD, mặc định true */
    float norm_mean;           /* μ, mean non-match, mặc định 0.45 */
    float norm_gradient;       /* g, gradient linear, mặc định 0.00005 */
    bool  separate_half;       /* match upper/lower half riêng, mặc định true */
    float verdict_threshold;   /* ngưỡng kết luận same/diff, mặc định 0.37 */
} iris_matcher_cfg_t;


/* Kết quả khớp. */
typedef struct {
    float score;       /* Hamming distance tốt nhất, [0, 1] */
    int   rotation;    /* số cột shift cho score tốt nhất */
    bool  verdict;     /* true nếu score < verdict_threshold (cùng mắt) */
    float threshold;   /* ngưỡng đã dùng */
} iris_match_result_t;


/* Lấy cấu hình mặc định */
void iris_matcher_default_cfg(iris_matcher_cfg_t *cfg);

/* So khớp probe vs gallery.
 * Trả về kết quả qua con trỏ out. */
void iris_hamming_match(const iris_template_t *probe,
                        const iris_template_t *gallery,
                        const int32_t (*weights)[IRIS_BITS_PER_FILTER],
                        const iris_matcher_cfg_t *cfg,
                        iris_match_result_t *out);

#endif /* IRIS_MATCHER_H */
