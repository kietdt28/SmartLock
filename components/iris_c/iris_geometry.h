/* ============================================================================
 * iris_geometry.h  —  Module 0: ước lượng hình học iris từ segmentation map
 * ========================================================================== */

#ifndef IRIS_GEOMETRY_H
#define IRIS_GEOMETRY_H

#include "iris_common.h"


typedef struct { float x, y; } iris_geo_pt_t;

/* Polygon động: mảng điểm + số lượng */
typedef struct {
    iris_geo_pt_t *pts;
    int            n;
    int            cap;
} iris_poly_t;

void iris_poly_init(iris_poly_t *p);
void iris_poly_free(iris_poly_t *p);


/* Cấu hình geometry  */
typedef struct {
    int   specular_thr;       /* detect_specular ngưỡng, ví dụ 180 */
    float area_rel_tr;        /* filter_polygon_areas rel_tr = 0.03 */
    float interp_frac;        /* max_dist = 0.01 * iris_diameter */
    float min_dist_frac;      /* filter_contour_points = 0.005 */
    int   num_bisectors;      /* 100 */
    float bisector_min_frac;  /* 0.75 */
    int   bisector_max_iter;  /* 50 */
    int   bisector_seed;      /* 142857 */
    float smooth_dphi_deg;    /* 1.0 */
    float smooth_kernel_deg;  /* 10.0 */
    float smooth_gap_deg;     /* 10.0 */
    float extrap_dphi_deg;    /* 360/512 */
    float ecc_threshold;      /* 0.1 */
} iris_geo_cfg_t;

void iris_geo_default_cfg(iris_geo_cfg_t *cfg);


/* Kết quả ước lượng hình học. */
typedef struct {
    iris_poly_t pupil;     /* đã extrapolate 360° */
    iris_poly_t iris;      /* đã extrapolate 360° */
    iris_poly_t eyeball;   /* nguyên (interpolated) */
    float       eye_angle; /* rad */
    bool        ok;
} iris_geometry_t;

void iris_geometry_init(iris_geometry_t *g);
void iris_geometry_free(iris_geometry_t *g);


/* Hàm tổng: estimate_geometry.
 *   pupil_mask, iris_mask, eyeball_mask, eyelash_mask: (H*W) uint8 (0/1)
 *   img_gray: (H*W) uint8, dùng để dò specular
 * Trả 0 nếu OK (g->ok = true), <0 nếu lỗi. */
int iris_estimate_geometry(const uint8_t *pupil_mask,
                           const uint8_t *iris_mask,
                           const uint8_t *eyeball_mask,
                           const uint8_t *eyelash_mask,
                           const uint8_t *img_gray,
                           int H, int W,
                           const iris_geo_cfg_t *cfg,
                           iris_geometry_t *g);



/* MT19937 . */
typedef struct { uint32_t mt[624]; int idx; } iris_mt19937_t;
void     iris_mt_seed(iris_mt19937_t *s, uint32_t seed);
uint32_t iris_mt_u32(iris_mt19937_t *s);
uint32_t iris_mt_randint(iris_mt19937_t *s, uint32_t n); /* [0, n) */

/* cartesian2polar / polar2cartesian*/
void iris_cart2pol(float x, float y, float cx, float cy, float *rho, float *phi);
void iris_pol2cart(float rho, float phi, float cx, float cy, float *x, float *y);

#endif /* IRIS_GEOMETRY_H */
