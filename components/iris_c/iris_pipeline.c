/* ============================================================================
 * iris_pipeline.c  —  Pipeline tổng
 * ========================================================================== */

#include "iris_pipeline.h"
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"


int iris_pipeline_extract(const uint8_t *img_gray,
                          const uint8_t *pupil_mask,
                          const uint8_t *iris_mask,
                          const uint8_t *eyeball_mask,
                          const uint8_t *eyelash_mask,
                          int H, int W,
                          const iris_gabor_kernel_t kernels[IRIS_N_FILTERS],
                          iris_template_t *out)
{
    /* Bước 1: Geometry. */
    iris_geo_cfg_t gcfg;
    iris_geo_default_cfg(&gcfg);
    iris_geometry_t geo;

    int64_t start = esp_timer_get_time();
    int rc = iris_estimate_geometry(pupil_mask, iris_mask, eyeball_mask,
                                    eyelash_mask, img_gray, H, W, &gcfg, &geo);
    float second = (float)(esp_timer_get_time() - start) / 1000000.0f;
    ESP_LOGE("Geomatry", "thoi gian la %.6f", second);

    if (rc != 0 || !geo.ok) { iris_geometry_free(&geo); return -1; }

    int N = geo.pupil.n < geo.iris.n ? geo.pupil.n : geo.iris.n;
    if (N < 8) { iris_geometry_free(&geo); return -2; }

    const iris_pt_t *pupil_pts = (const iris_pt_t*)geo.pupil.pts;
    const iris_pt_t *iris_pts  = (const iris_pt_t*)geo.iris.pts;
    const iris_pt_t *eye_pts   = (const iris_pt_t*)geo.eyeball.pts;

    /* Bước 2: Normalize. */
    iris_norm_cfg_t ncfg;
    iris_norm_default_cfg(&ncfg);
    int R = ncfg.res_in_r;

    uint8_t *norm_img  = malloc((size_t)R * N);
    uint8_t *norm_mask = malloc((size_t)R * N);
    if (!norm_img || !norm_mask) {
        free(norm_img); free(norm_mask); iris_geometry_free(&geo); return -3;
    }

    int64_t start_n = esp_timer_get_time();
    rc = iris_normalize(img_gray, eyelash_mask, H, W,
                        pupil_pts, iris_pts, N,
                        eye_pts, geo.eyeball.n,
                        geo.eye_angle, &ncfg, norm_img, norm_mask);
    iris_geometry_free(&geo);

    second = (float)(esp_timer_get_time() - start_n) / 1000000.0f;
    ESP_LOGE("Normalize", "thoi gian la %.6f", second);

    if (rc != 0) { free(norm_img); free(norm_mask); return -4; }

    /* Bước 3: Gabor extract. */
    iris_gabor_cfg_t gbcfg;
    iris_gabor_default_cfg(&gbcfg);

    start = esp_timer_get_time();
    rc = iris_gabor_extract(norm_img, norm_mask, N, kernels, &gbcfg, out);
    second = (float)(esp_timer_get_time() - start) / 1000000.0f;
    ESP_LOGE("Extract", "thoi gian la %.6f", second);

    free(norm_img); free(norm_mask);
    return rc;
}
