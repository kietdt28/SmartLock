/* ============================================================================
 * iris_gabor.c  —  Module 2: Gabor feature extraction
 * ========================================================================== */

#include "iris_gabor.h"
#include <math.h>
#include <string.h>


void iris_gabor_default_cfg(iris_gabor_cfg_t *cfg)
{
    cfg->n_rows             = IRIS_PROBE_ROWS;    /* 16 */
    cfg->n_cols             = IRIS_PROBE_COLS;    /* 256 */
    cfg->boundary_rho0      = 0.0f;
    cfg->boundary_rho1      = 0.0625f;
    cfg->fragile_rmin       = 0.0001f;
    cfg->fragile_rmax       = 0.275f;
    cfg->fragile_phi_offset = 0.08726646259971647f;  /* 5 độ */
    cfg->mask_is_duplicated = false;
    cfg->mask_threshold     = 0.93f;
}

void iris_gabor_kernel_from_q15(iris_gabor_kernel_t *k,
                                int krows, int kcols,
                                const int16_t *re_q15,
                                const int16_t *im_q15)
{
    k->krows  = krows;
    k->kcols  = kcols;
    k->re_q15 = re_q15;
    k->im_q15 = im_q15;

    /* kernel_norm: sum(|re|)/2 và sum(|im|)/2 */
    double sre = 0.0, sim = 0.0;
    for (int i = 0; i < krows * kcols; ++i) {
        int re = re_q15[i]; if (re < 0) re = -re;
        int im = im_q15[i]; if (im < 0) im = -im;
        sre += re; sim += im;
    }
    k->norm_re = (float)(sre / 2.0);
    k->norm_im = (float)(sim / 2.0);
}

static void make_probe_schema(const iris_gabor_cfg_t *cfg,
                              float *rhos, float *phis)
{
    int nr = cfg->n_rows, nc = cfg->n_cols;
    float rho_start = cfg->boundary_rho0;
    float rho_end   = 1.0f - cfg->boundary_rho1;

    for (int i = 0; i < nr; ++i) {
        /* linspace endpoint=True: step = (end - start) / (nr - 1) */
        float rho = (nr > 1)
            ? rho_start + (rho_end - rho_start) * (float)i / (float)(nr - 1)
            : rho_start;
        for (int j = 0; j < nc; ++j) {
            /* linspace endpoint=False: phi = j / nc */
            float phi = (float)j / (float)nc;
            rhos[i * nc + j] = rho;
            phis[i * nc + j] = phi;
        }
    }
}


static inline int wrap_col(int c_padded, int p_cols, int W)
{
    int c = c_padded - p_cols;
    c %= W; if (c < 0) c += W;
    return c;
}

static void probe_convolve(const uint8_t *img, const uint8_t *mask,
                           int H, int W,
                           const iris_gabor_kernel_t *k,
                           const float *rhos, const float *phis,
                           int n_rows, int n_cols, bool mask_is_dup,
                           iris_cplx_t *iris_resp, iris_cplx_t *mask_resp)
{
    int k_rows = k->krows;  /* dọc (rho) */
    int k_cols = k->kcols;  /* ngang (phi) */
    int p_rows = k_rows / 2;
    int p_cols = k_cols / 2;

    for (int i = 0; i < n_rows; ++i) {
        int row0 = i * n_cols;

        /* rho không đổi theo j trong một hàng -> tính hình học patch một lần. */
        int r_probe = (int)lroundf(rhos[row0] * (float)H);
        if (r_probe > H - 1) r_probe = H - 1;
        int r_top   = r_probe - p_rows; if (r_top < 0) r_top = 0;
        int r_bot   = r_probe + p_rows + 1; if (r_bot > H - 1) r_bot = H - 1;  /* H-1 */
        int patch_h = r_bot - r_top;
        int k_top   = p_rows - patch_h / 2;

        for (int j = 0; j < n_cols; ++j) {
            int idx = row0 + j;

            if (patch_h <= 0) {
                iris_resp[idx].re = iris_resp[idx].im = 0.0f;
                mask_resp[idx].re = mask_resp[idx].im = 0.0f;
                continue;
            }

            int c_probe = (int)lroundf(phis[idx] * (float)W);
            if (c_probe > W - 1) c_probe = W - 1;

            /* Cột gốc (đã wrap) ứng với cc=0; sau đó chỉ cộng dồn, không modulo. */
            int base = c_probe - p_cols;
            base %= W; if (base < 0) base += W;

            int64_t acc_re = 0, acc_im = 0;
            int64_t sum_abs_re = 0, sum_abs_im = 0;  /* trên kernel_cropped */
            int64_t mp_abs_re  = 0, mp_abs_im  = 0;  /* phần trong mask */
            bool    mask_all = true;

            for (int rr = 0; rr < patch_h; ++rr) {
                int img_r = r_top + rr;
                int ker_r = k_top + rr;
                if (ker_r < 0 || ker_r >= k_rows) continue;  /* an toàn biên */
                const int16_t *kre    = &k->re_q15[ker_r * k_cols];
                const int16_t *kim    = &k->im_q15[ker_r * k_cols];
                const uint8_t *imgrow  = &img[img_r * W];
                const uint8_t *maskrow = &mask[img_r * W];

                int col = base;
                for (int cc = 0; cc < k_cols; ++cc) {
                    int img_c = col;
                    if (++col >= W) col = 0;  /* wrap rẻ thay cho % */

                    int pix = imgrow[img_c];
                    int kr  = kre[cc];
                    int ki  = kim[cc];

                    acc_re += (int64_t)pix * kr;
                    acc_im += (int64_t)pix * ki;

                    int akr = kr < 0 ? -kr : kr;
                    int aki = ki < 0 ? -ki : ki;
                    sum_abs_re += akr;
                    sum_abs_im += aki;

                    if (maskrow[img_c]) { mp_abs_re += akr; mp_abs_im += aki; }
                    else                { mask_all = false; }
                }
            }

            /* iris_response chia cho patch_h * k_cols.
             * Dùng double cho phép chia để tránh mất precision */
            double denom = (double)patch_h * (double)k_cols;
            float ir_re = (float)((double)acc_re / denom);
            float ir_im = (float)((double)acc_im / denom);
            iris_resp[idx].re = ir_re;
            iris_resp[idx].im = ir_im;

            if (ir_re == 0.0f && ir_im == 0.0f) {
                mask_resp[idx].re = 0.0f; mask_resp[idx].im = 0.0f;
            } else if (mask_all) {
                mask_resp[idx].re = 1.0f; mask_resp[idx].im = 1.0f;
            } else {
                if (mask_is_dup) {
                    float v = (sum_abs_im > 0)
                        ? (float)((double)mp_abs_im / (double)sum_abs_im) : 0.0f;
                    mask_resp[idx].re = v; mask_resp[idx].im = v;
                } else {
                    float vr = (sum_abs_re > 0)
                        ? (float)((double)mp_abs_re / (double)sum_abs_re) : 0.0f;
                    float vi = (sum_abs_im > 0)
                        ? (float)((double)mp_abs_im / (double)sum_abs_im) : 0.0f;
                    mask_resp[idx].re = vr; mask_resp[idx].im = vi;
                }
            }
        }
    }

    /* Chuẩn hóa iris_response bằng kernel_norm. */
    for (int idx = 0; idx < n_rows * n_cols; ++idx) {
        if (k->norm_re > 0.0f) iris_resp[idx].re /= k->norm_re;
        if (k->norm_im > 0.0f) iris_resp[idx].im /= k->norm_im;
    }
}


/* --------------------------------------------------------------------------
 * refine_fragile_bits 
 * -------------------------------------------------------------------------- */
static void refine_fragile_bits(const iris_cplx_t *iris_resp,
                                iris_cplx_t *mask_resp,
                                int n, const iris_gabor_cfg_t *cfg)
{
    float r_min    = cfg->fragile_rmin;
    float r_max    = cfg->fragile_rmax;
    float cos_thr  = fabsf(cosf(cfg->fragile_phi_offset));

    for (int idx = 0; idx < n; ++idx) {
        float re = iris_resp[idx].re;
        float im = iris_resp[idx].im;
        float radius = sqrtf(re * re + im * im);
        float angle  = atan2f(im, re);
        bool  radius_ok = (radius >= r_min) && (radius <= r_max);

        if (cfg->mask_is_duplicated) {
            float v = (radius_ok ? 1.0f : 0.0f) * mask_resp[idx].im;
            mask_resp[idx].re = v; mask_resp[idx].im = v;
        } else {
            bool cos_ok = fabsf(cosf(angle)) <= cos_thr;
            bool sin_ok = fabsf(sinf(angle)) <= cos_thr;
            float mr = ((radius_ok && sin_ok) ? 1.0f : 0.0f) * mask_resp[idx].re;
            float mi = ((radius_ok && cos_ok) ? 1.0f : 0.0f) * mask_resp[idx].im;
            mask_resp[idx].re = mr; mask_resp[idx].im = mi;
        }
    }
}


/* --------------------------------------------------------------------------
 * encode_iris — sign(iris) -> iris_code; mask >= thr -> mask_code.
 * Ghi vào out->iris_code[f], out->mask_code[f] với bố cục (n_rows, n_cols, 2).
 * -------------------------------------------------------------------------- */
static void encode_iris(const iris_cplx_t *iris_resp, const iris_cplx_t *mask_resp,
                        int n_rows, int n_cols, float mask_thr,
                        uint8_t *iris_code_out, uint8_t *mask_code_out)
{
    for (int i = 0; i < n_rows; ++i)
        for (int j = 0; j < n_cols; ++j) {
            int idx = i * n_cols + j;
            int o0  = iris_idx3(i, j, 0, n_cols);
            int o1  = iris_idx3(i, j, 1, n_cols);
            iris_code_out[o0] = (iris_resp[idx].re > 0.0f) ? 1 : 0;
            iris_code_out[o1] = (iris_resp[idx].im > 0.0f) ? 1 : 0;
            mask_code_out[o0] = (mask_resp[idx].re >= mask_thr) ? 1 : 0;
            mask_code_out[o1] = (mask_resp[idx].im >= mask_thr) ? 1 : 0;
        }
}


int iris_gabor_extract(const uint8_t *norm_img,
                       const uint8_t *norm_mask,
                       int cols,
                       const iris_gabor_kernel_t kernels[IRIS_N_FILTERS],
                       const iris_gabor_cfg_t *cfg,
                       iris_template_t *out)
{
    const int H  = IRIS_NORM_ROWS;   /* 128 */
    const int W  = cols;
    const int nr = cfg->n_rows;
    const int nc = cfg->n_cols;
    const int n  = nr * nc;

    if (nr * nc != IRIS_BITS_PER_FILTER / IRIS_N_BITS) return -1;

    /* Buffer probe (tĩnh, kích thước cố định 16*256 = 4096 phần tử mỗi mảng) */
    static float       rhos[IRIS_PROBE_ROWS * IRIS_PROBE_COLS];
    static float       phis[IRIS_PROBE_ROWS * IRIS_PROBE_COLS];
    static iris_cplx_t iris_resp[IRIS_PROBE_ROWS * IRIS_PROBE_COLS];
    static iris_cplx_t mask_resp[IRIS_PROBE_ROWS * IRIS_PROBE_COLS];

    make_probe_schema(cfg, rhos, phis);

    for (int f = 0; f < IRIS_N_FILTERS; ++f) {
        probe_convolve(norm_img, norm_mask, H, W, &kernels[f],
                       rhos, phis, nr, nc, cfg->mask_is_duplicated,
                       iris_resp, mask_resp);

        refine_fragile_bits(iris_resp, mask_resp, n, cfg);

        encode_iris(iris_resp, mask_resp, nr, nc, cfg->mask_threshold,
                    out->iris_code[f], out->mask_code[f]);
    }
    return 0;
}
