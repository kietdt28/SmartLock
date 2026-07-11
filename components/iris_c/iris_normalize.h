/* ============================================================================
 * iris_normalize.h  —  Module 1: rubber-sheet normalization (Daugman)
 * ========================================================================== */

#ifndef IRIS_NORMALIZE_H
#define IRIS_NORMALIZE_H

#include "iris_common.h"


/* Một điểm 2D float (x, y). */
typedef struct { float x, y; } iris_pt_t;


typedef struct {
    int   res_in_r;       /* số ring, mặc định 128 */
    int   specular_thr;   /* ngưỡng specular, mặc định 254 */
    int   oversat_thr;    /* ngưỡng oversaturation, mặc định 254 */
} iris_norm_cfg_t;

void iris_norm_default_cfg(iris_norm_cfg_t *cfg);


/* Chạy normalization.*/
int iris_normalize(const uint8_t *img, const uint8_t *eyelash,
                   int H, int W,
                   const iris_pt_t *pupil, const iris_pt_t *iris, int N,
                   const iris_pt_t *eyeball, int M,
                   float eye_angle_rad,
                   const iris_norm_cfg_t *cfg,
                   uint8_t *out_img, uint8_t *out_mask);

#endif /* IRIS_NORMALIZE_H */
