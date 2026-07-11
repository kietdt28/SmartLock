/* ============================================================================
 * iris_normalize.c  —  Module 1: rubber-sheet normalization
 * ----------------------------------------------------------------------------
 * Port step1.py. Các bước:
 *   1. eyelash_mask | specular(img >= 254)              -> noise_mask
 *   2. fill iris_polygon & eyeball_polygon -> mask      -> iris_mask = iris & eyeball & ~noise
 *   3. oversat: img >= 254                              -> iris_mask = False
 *   4. correct_orientation: roll polygon theo eye_angle
 *   5. build grid Daugman: p(r,θ) = (1-r)*pupil + r*iris, r = linspace(0,1,R)
 *   6. sample nearest-neighbor, out-of-bound            -> 0/False
 * ========================================================================== */

#include "iris_normalize.h"
#include <math.h>
#include <string.h>
#include <stdlib.h>

#ifndef IRIS_PI
#define IRIS_PI 3.14159265358979323846f
#endif


void iris_norm_default_cfg(iris_norm_cfg_t *cfg)
{
    cfg->res_in_r     = IRIS_NORM_ROWS;  /* 128 */
    cfg->specular_thr = 254;
    cfg->oversat_thr  = 254;
}


/* --------------------------------------------------------------------------
 * Scanline polygon fil */
static void draw_line(int x0, int y0, int x1, int y1, int H, int W, uint8_t *mask)
{
    int dx = abs(x1 - x0), dy = abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        if (x0 >= 0 && x0 < W && y0 >= 0 && y0 < H)
            mask[y0 * W + x0] = 1;
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 <  dx) { err += dx; y0 += sy; }
    }
}

static void fill_polygon(const iris_pt_t *poly, int n, int H, int W, uint8_t *mask)
{
    /* Round điểm về int. */
    int *px = (int*)malloc(sizeof(int) * n);
    int *py = (int*)malloc(sizeof(int) * n);
    int ymin = H, ymax = -1;
    for (int i = 0; i < n; ++i) {
        px[i] = (int)lroundf(poly[i].x);
        py[i] = (int)lroundf(poly[i].y);
        if (py[i] < ymin) ymin = py[i];
        if (py[i] > ymax) ymax = py[i];
    }
    if (ymin < 0)     ymin = 0;
    if (ymax > H - 1) ymax = H - 1;

    /* Buffer giao điểm x cho mỗi scanline. */
    float *xint = (float*)malloc(sizeof(float) * (n + 1));

    for (int y = ymin; y <= ymax; ++y) {
        float ys = (float)y;  /* cv2 quét tại y nguyên */
        int cnt = 0;
        for (int i = 0; i < n; ++i) {
            int j = (i + 1) % n;
            float y0 = (float)py[i], y1 = (float)py[j];
            float x0 = (float)px[i], x1 = (float)px[j];
            /* Cạnh cắt scanline nếu ys nằm giữa y0 và y1 (nửa mở). */
            if ((y0 <= ys && y1 > ys) || (y1 <= ys && y0 > ys)) {
                float t = (ys - y0) / (y1 - y0);
                xint[cnt++] = x0 + t * (x1 - x0);
            }
        }
        /* Sắp xếp tăng dần (insertion sort, cnt nhỏ). */
        for (int a = 1; a < cnt; ++a) {
            float key = xint[a];
            int b = a - 1;
            while (b >= 0 && xint[b] > key) {
                xint[b + 1] = xint[b];
                b--;
            }
            xint[b + 1] = key;
        }
        /* Tô các đoạn [xint[2k], xint[2k+1]]*/
        for (int k = 0; k + 1 < cnt; k += 2) {
            int xa = (int)lroundf(xint[k]);
            int xb = (int)lroundf(xint[k + 1]);
            if (xa < 0)     xa = 0;
            if (xb > W - 1) xb = W - 1;
            for (int x = xa; x <= xb; ++x)
                mask[y * W + x] = 1;
        }
    }

    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        draw_line(px[i], py[i], px[j], py[j], H, W, mask);
    }
    free(px); free(py); free(xint);
}

/* Roll mảng điểm theo trục điểm (axis=0) đi `shift`, kiểu np.roll.
 * out[i] = in[(i - shift) mod n]. */
static void roll_points(const iris_pt_t *in, iris_pt_t *out, int n, int shift)
{
    for (int i = 0; i < n; ++i) {
        int s = (i - shift) % n; if (s < 0) s += n;
        out[i] = in[s];
    }
}


int iris_normalize(const uint8_t *img, const uint8_t *eyelash,
                   int H, int W,
                   const iris_pt_t *pupil, const iris_pt_t *iris, int N,
                   const iris_pt_t *eyeball, int M,
                   float eye_angle_rad,
                   const iris_norm_cfg_t *cfg,
                   uint8_t *out_img, uint8_t *out_mask)
{
    const int R = cfg->res_in_r;

    /* Bước 1-3: xây iris_mask = fill(iris) & fill(eyeball) & ~noise & ~oversat. */
    uint8_t *iris_fill    = (uint8_t*)calloc((size_t)H * W, 1);
    uint8_t *eyeball_fill = (uint8_t*)calloc((size_t)H * W, 1);
    if (!iris_fill || !eyeball_fill) { free(iris_fill); free(eyeball_fill); return -1; }

    fill_polygon(iris,    N, H, W, iris_fill);
    fill_polygon(eyeball, M, H, W, eyeball_fill);

    uint8_t *iris_mask = (uint8_t*)malloc((size_t)H * W);
    if (!iris_mask) { free(iris_fill); free(eyeball_fill); return -1; }
    for (int p = 0; p < H * W; ++p) {
        uint8_t noise = eyelash[p] || (img[p] >= cfg->specular_thr);
        uint8_t v = iris_fill[p] & eyeball_fill[p];
        if (noise)                    v = 0;
        if (img[p] >= cfg->oversat_thr) v = 0;
        iris_mask[p] = v;
    }
    free(iris_fill); free(eyeball_fill);

    /* Bước 4: correct_orientation — roll polygon theo eye_angle. */
    iris_pt_t *pupil_c = (iris_pt_t*)malloc(sizeof(iris_pt_t) * N);
    iris_pt_t *iris_c  = (iris_pt_t*)malloc(sizeof(iris_pt_t) * N);
    if (!pupil_c || !iris_c) { free(iris_mask); free(pupil_c); free(iris_c); return -1; }

    float angle_deg = eye_angle_rad * 180.0f / IRIS_PI;
    int shift = -(int)lroundf(angle_deg * (float)N / 360.0f);
    roll_points(pupil, pupil_c, N, shift);
    roll_points(iris,  iris_c,  N, shift);

    /* Bước 5+6: build grid Daugman + sample (gộp để tránh lưu grid lớn). */
    for (int ri = 0; ri < R; ++ri) {
        double r = (R > 1) ? (double)ri / (double)(R - 1) : 0.0;
        for (int j = 0; j < N; ++j) {
            double gx = (1.0 - r) * (double)pupil_c[j].x + r * (double)iris_c[j].x;
            double gy = (1.0 - r) * (double)pupil_c[j].y + r * (double)iris_c[j].y;
            int xi = (int)lround(gx);
            int yi = (int)lround(gy);

            int o = ri * N + j;
            if (xi >= 0 && xi < W && yi >= 0 && yi < H) {
                out_img[o]  = img[yi * W + xi];
                out_mask[o] = iris_mask[yi * W + xi];
            } else {
                out_img[o]  = 0;
                out_mask[o] = 0;
            }
        }
    }

    free(iris_mask); free(pupil_c); free(iris_c);
    return 0;
}
