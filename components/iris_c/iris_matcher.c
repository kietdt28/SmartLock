/* ============================================================================
 * iris_matcher.c  —  Module 3: Hamming distance matching
 * ========================================================================== */

#include "iris_matcher.h"
#include <math.h>


/* floor-mod cho số nguyên: kết quả luôn trong [0, m). */
static inline int floor_mod(int a, int m)
{
    int r = a % m;
    if (r < 0) r += m;
    return r;
}


void iris_matcher_default_cfg(iris_matcher_cfg_t *cfg)
{
    cfg->rotation_shift    = 15;
    cfg->normalise         = true;
    cfg->norm_mean         = 0.45f;
    cfg->norm_gradient     = 0.00005f;
    cfg->separate_half     = true;
    cfg->verdict_threshold = 0.37f;
}


static float normalized_hd(double iris_bits, double mask_bits,
                            float norm_mean, float norm_gradient)
{
    if (mask_bits == 0.0) return norm_mean;
    double raw   = iris_bits / mask_bits;
    double scale = (double)norm_gradient * mask_bits + 0.5;
    double v     = (double)norm_mean - ((double)norm_mean - raw) * scale;
    if (v < 0.0) v = 0.0;
    return (float)v;
}


static void count_bits_at_shift(
        const iris_template_t *probe,
        const iris_template_t *gallery,
        const int32_t (*weights)[IRIS_BITS_PER_FILTER],
        int shift, bool separate_half,
        double out_iris[2], double out_mask[2])  /* [0]=upper, [1]=lower */
{
    const int C    = IRIS_PROBE_COLS;
    const int R    = IRIS_PROBE_ROWS;
    const int half = R / 2;

    out_iris[0] = out_iris[1] = 0.0;
    out_mask[0] = out_mask[1] = 0.0;

    /* Cần tổng weight & tổng size để áp scale cuối cùng . */
    double w_sum_total  = 0.0;
    double w_size_total = 0.0;

    for (int f = 0; f < IRIS_N_FILTERS; ++f) {
        const uint8_t *p_ic = probe->iris_code[f];
        const uint8_t *p_mc = probe->mask_code[f];
        const uint8_t *g_ic = gallery->iris_code[f];
        const uint8_t *g_mc = gallery->mask_code[f];
        const int32_t *w    = (weights != NULL) ? weights[f] : NULL;

        for (int r = 0; r < R; ++r) {
            int half_sel = (r < half) ? 0 : 1;  /* upper=0, lower=1 */
            for (int c = 0; c < C; ++c) {
                int pc = floor_mod(c - shift, C);  /* cột probe sau roll */
                for (int b = 0; b < IRIS_N_BITS; ++b) {
                    int gi = iris_idx3(r, c,  b, C);  /* index gallery */
                    int pi = iris_idx3(r, pc, b, C);  /* index probe (đã shift) */

                    uint8_t xor_bit  = (p_ic[pi] != g_ic[gi]) ? 1 : 0;
                    uint8_t and_mask = (p_mc[pi] & g_mc[gi]);

                    double wv = (w != NULL) ? (double)w[gi] : 1.0;

                    /* iris_count chỉ ở nơi cùng valid (and_mask) và non-match. */
                    double iris_inc = (double)(xor_bit & and_mask) * wv;
                    double mask_inc = (double)and_mask * wv;

                    if (separate_half) {
                        out_iris[half_sel] += iris_inc;
                        out_mask[half_sel] += mask_inc;
                    } else {
                        out_iris[0] += iris_inc;
                        out_mask[0] += mask_inc;
                    }
                }
            }
        }

        if (w != NULL) {
            for (int k = 0; k < IRIS_BITS_PER_FILTER; ++k) w_sum_total += (double)w[k];
            w_size_total += (double)IRIS_BITS_PER_FILTER;
        }
    }

    if (separate_half) {
        /* Mỗi nửa nhân *2 theo open-iris. */
        out_iris[0] *= 2.0; out_iris[1] *= 2.0;
        out_mask[0] *= 2.0; out_mask[1] *= 2.0;
    }

    /* Hệ số scale tổng cho trường hợp weighted. */
    if (weights != NULL && w_sum_total > 0.0) {
        double scale = w_size_total / w_sum_total;
        out_iris[0] *= scale; out_iris[1] *= scale;
        out_mask[0] *= scale; out_mask[1] *= scale;
    }
}


void iris_hamming_match(const iris_template_t *probe,
                        const iris_template_t *gallery,
                        const int32_t (*weights)[IRIS_BITS_PER_FILTER],
                        const iris_matcher_cfg_t *cfg,
                        iris_match_result_t *out)
{
    double best_dist = 1.0;
    int    best_rot  = 0;

    const int max_shift = cfg->rotation_shift;

    /* Duyệt shift theo thứ tự [0, -1, +1, -2, +2, ...]. */
    for (int s = 0; s <= 2 * max_shift; ++s) {
        int shift;
        if (s == 0) {
            shift = 0;
        } else {
            int x = (s + 1) / 2;             /* 1, 1, 2, 2, 3, 3, ... */
            shift = (s % 2 == 1) ? -x : x;   /* -1, +1, -2, +2, ... */
        }

        double ti[2], tm[2];
        count_bits_at_shift(probe, gallery, weights, shift,
                            cfg->separate_half, ti, tm);

        double dist;

        if (cfg->separate_half) {
            double total_mask_sum = tm[0] + tm[1];
            if (total_mask_sum == 0.0) continue;

            if (cfg->normalise) {
                double norm_full  = normalized_hd(ti[0] + ti[1], total_mask_sum,
                                                  cfg->norm_mean, cfg->norm_gradient);
                double norm_upper = (tm[0] > 0.0)
                    ? normalized_hd(ti[0], tm[0], cfg->norm_mean, cfg->norm_gradient)
                    : cfg->norm_mean;

                double norm_lower = (tm[0] > 0.0)
                    ? normalized_hd(ti[1], tm[1], cfg->norm_mean, cfg->norm_gradient)
                    : cfg->norm_mean;
                double weighted_half =
                    (norm_upper * tm[0] + norm_lower * tm[1]) / total_mask_sum;
                dist = 0.5 * (norm_full + weighted_half);  /* np.mean của 2 phần tử */
            } else {
                dist = (ti[0] + ti[1]) / total_mask_sum;
            }
        } else {
            double total_mask = tm[0];
            if (total_mask == 0.0) continue;
            if (cfg->normalise)
                dist = normalized_hd(ti[0], total_mask, cfg->norm_mean, cfg->norm_gradient);
            else
                dist = ti[0] / total_mask;
        }

        if (dist < best_dist) {
            best_dist = dist;
            best_rot  = shift;
        }
    }

    out->score     = (float)best_dist;
    out->rotation  = best_rot;
    out->verdict   = (best_dist < cfg->verdict_threshold);
    out->threshold = cfg->verdict_threshold;
}
