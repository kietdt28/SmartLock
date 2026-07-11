/* ============================================================================
 * iris_geometry.c  —  Module 0: ước lượng hình học iris
 * ========================================================================== */

#include "iris_geometry.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef IRIS_PI
#define IRIS_PI 3.14159265358979323846
#endif


/* ==========================================================================
 * MT19937
 * ========================================================================== */

void iris_mt_seed(iris_mt19937_t *s, uint32_t seed)
{
    s->mt[0] = seed;
    for (int i = 1; i < 624; ++i)
        s->mt[i] = (uint32_t)(1812433253u * (s->mt[i-1] ^ (s->mt[i-1] >> 30)) + (uint32_t)i);
    s->idx = 624;
}

static void mt_generate(iris_mt19937_t *s)
{
    for (int i = 0; i < 624; ++i) {
        uint32_t y = (s->mt[i] & 0x80000000u) + (s->mt[(i+1) % 624] & 0x7fffffffu);
        s->mt[i] = s->mt[(i + 397) % 624] ^ (y >> 1);
        if (y & 1u) s->mt[i] ^= 2567483615u;
    }
    s->idx = 0;
}

uint32_t iris_mt_u32(iris_mt19937_t *s)
{
    if (s->idx >= 624) mt_generate(s);
    uint32_t y = s->mt[s->idx++];
    y ^= y >> 11;
    y ^= (y << 7)  & 2636928640u;
    y ^= (y << 15) & 4022730752u;
    y ^= y >> 18;
    return y;
}

/* Bounded randint [0, n)*/
uint32_t iris_mt_randint(iris_mt19937_t *s, uint32_t n)
{
    if (n <= 1) return 0;
    uint32_t rng = n - 1;      /* inclusive upper */
    uint32_t mask = rng;
    mask |= mask >> 1; mask |= mask >> 2; mask |= mask >> 4;
    mask |= mask >> 8; mask |= mask >> 16;
    for (;;) {
        uint32_t v = iris_mt_u32(s) & mask;
        if (v <= rng) return v;
    }
}


/* ==========================================================================
 * cartesian2polar / polar2cartesian.
 *   rho = |dx + i·dy|,  phi = angle(dx + i·dy) mod 2π
 * ========================================================================== */

void iris_cart2pol(float x, float y, float cx, float cy, float *rho, float *phi)
{
    float dx = x - cx, dy = y - cy;
    *rho = sqrtf(dx*dx + dy*dy);
    float a = atan2f(dy, dx);
    a = fmodf(a, 2.0f * (float)IRIS_PI);
    if (a < 0.0f) a += 2.0f * (float)IRIS_PI;
    *phi = a;
}

void iris_pol2cart(float rho, float phi, float cx, float cy, float *x, float *y)
{
    *x = cx + rho * cosf(phi);
    *y = cy + rho * sinf(phi);
}


/* ==========================================================================
 * Polygon động.
 * ========================================================================== */

void iris_poly_init(iris_poly_t *p) { p->pts = NULL; p->n = 0; p->cap = 0; }
void iris_poly_free(iris_poly_t *p) { free(p->pts); p->pts = NULL; p->n = p->cap = 0; }


/* ==========================================================================
 * estimate_diameter.
 * ========================================================================== */
static float estimate_diameter(const iris_geo_pt_t *poly, int n)
{
    float maxsq = 0.0f;
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j) {
            float dx = poly[i].x - poly[j].x;
            float dy = poly[i].y - poly[j].y;
            float d = dx*dx + dy*dy;
            if (d > maxsq) maxsq = d;
        }
    return sqrtf(maxsq);
}


/* ==========================================================================
 * lstsq 2x2: giải R·p = q với R đối xứng 2x2 (find_best_intersection).
 * ========================================================================== */

static void solve_2x2(double R[2][2], double q[2], double *px, double *py)
{
    double det = R[0][0]*R[1][1] - R[0][1]*R[1][0];
    if (fabs(det) < 1e-12) {
        /* Suy biến: trả tâm 0. Hiếm khi xảy ra khi có đủ bisector. */
        *px = 0.0; *py = 0.0; return;
    }
    double inv00 =  R[1][1] / det;
    double inv01 = -R[0][1] / det;
    double inv10 = -R[1][0] / det;
    double inv11 =  R[0][0] / det;
    *px = inv00 * q[0] + inv01 * q[1];
    *py = inv10 * q[0] + inv11 * q[1];
}


/* ==========================================================================
 * find_contour — Moore-neighbor border following cho thành phần lớn nhất.
 * ========================================================================== */

static const int MOORE_DX[8] = {-1,-1, 0, 1, 1, 1, 0,-1};
static const int MOORE_DY[8] = { 0,-1,-1,-1, 0, 1, 1, 1};


static long flood_area(const uint8_t *bin, uint8_t *visited, int H, int W,
                       int sx, int sy, int *bx, int *by, int *stack)
{
    /* Trả diện tích; *bx, *by = pixel trên-trái nhất (điểm bắt đầu trace). */
    int top = 0;
    stack[top++] = sy * W + sx;
    visited[sy*W+sx] = 1;

    long area = 0;
    int best = sy * W + sx;

    while (top > 0) {
        int p = stack[--top];
        int y = p / W, x = p % W;
        area++;
        if (y < best / W || (y == best / W && x < best % W)) best = p;

        const int nx4[4] = {x-1, x+1, x,   x  };
        const int ny4[4] = {y,   y,   y-1, y+1};
        for (int k = 0; k < 4; ++k) {
            int xx = nx4[k], yy = ny4[k];
            if (xx>=0 && xx<W && yy>=0 && yy<H && bin[yy*W+xx] && !visited[yy*W+xx]) {
                visited[yy*W+xx] = 1;
                stack[top++] = yy*W+xx;
            }
        }
    }
    *bx = best % W; *by = best / W;
    return area;
}

/* Trace biên ngoài bắt đầu từ (sx, sy) (pixel trên-trái nhất của blob). */
static int trace_border(const uint8_t *bin, int H, int W, int sx, int sy,
                        iris_geo_pt_t **out_pts)
{
    int cap = 1024, n = 0;
    iris_geo_pt_t *pts = malloc(sizeof(iris_geo_pt_t) * cap);
    if (!pts) { *out_pts = NULL; return 0; }

    int cx = sx, cy = sy, b_dir = 0;
    int first_x = cx, first_y = cy, second_x = -1, second_y = -1;
    int steps = 0;
    long max_steps = (long)H * W * 8;  /* long để tránh tràn */

    for (;;) {
        int found = 0, search = (b_dir + 1) & 7;
        for (int k = 0; k < 8; ++k) {
            int d = (search + k) & 7;
            int nx = cx + MOORE_DX[d], ny = cy + MOORE_DY[d];
            if (nx>=0 && nx<W && ny>=0 && ny<H && bin[ny*W+nx]) {
                if (n >= cap) {
                    cap *= 2;
                    iris_geo_pt_t *tmp = realloc(pts, sizeof(iris_geo_pt_t)*cap);
                    if (!tmp) { free(pts); *out_pts = NULL; return 0; }
                    pts = tmp;
                }
                pts[n].x = (float)cx; pts[n].y = (float)cy; n++;
                b_dir = (d + 4) & 7; cx = nx; cy = ny; found = 1; break;
            }
        }

        if (!found) {
            pts[n].x = (float)cx; pts[n].y = (float)cy; n++;
            break;
        }

        if (second_x < 0) { second_x = cx; second_y = cy; }

        /* Jacob's criterion: dừng khi lặp lại đúng S -> 2nd như lúc đầu. */
        if (cx==second_x && cy==second_y && n>1 &&
            pts[n-1].x==(float)first_x && pts[n-1].y==(float)first_y) {
            n--;   /* bỏ điểm S bị ghi trùng */
            break;
        }

        if (++steps > max_steps) break;
    }

    *out_pts = pts;
    return n;
}

static int find_contour(const uint8_t *mask, int H, int W,
                        float area_rel_tr, iris_geo_pt_t **out_pts)
{
    (void)area_rel_tr;
    uint8_t *visited = calloc((size_t)H * W, 1);
    int     *stack   = malloc(sizeof(int) * (size_t)H * W);  /* cấp 1 lần */
    if (!visited || !stack) { free(visited); free(stack); *out_pts = NULL; return 0; }

    long best_area = 0; int best_sx = -1, best_sy = -1;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            if (mask[y*W+x] && !visited[y*W+x]) {
                int bx, by;
                long a = flood_area(mask, visited, H, W, x, y, &bx, &by, stack);
                if (a > best_area) { best_area = a; best_sx = bx; best_sy = by; }
            }

    free(visited); free(stack);
    if (best_sx < 0) { *out_pts = NULL; return 0; }
    return trace_border(mask, H, W, best_sx, best_sy, out_pts);
}


/* ==========================================================================
 * interpolate_polygon — chèn điểm giữa cặp liền kề cách > max_dist.
 * ========================================================================== */

static int interpolate_polygon(const iris_geo_pt_t *poly, int n, float max_dist,
                               iris_geo_pt_t **out)
{
    int cap = n * 4 + 16, m = 0;
    iris_geo_pt_t *res = malloc(sizeof(iris_geo_pt_t) * cap);

    for (int i = 0; i < n; ++i) {
        int prev = (i - 1 + n) % n;
        float x1 = poly[prev].x, y1 = poly[prev].y;
        float x2 = poly[i].x,    y2 = poly[i].y;
        float dist = sqrtf((x2-x1)*(x2-x1) + (y2-y1)*(y2-y1));
        int num = (int)ceilf(dist / max_dist);
        if (num < 1) num = 1;

        /* linspace(x1, x2, num, endpoint=False) */
        for (int k = 0; k < num; ++k) {
            float t = (float)k / (float)num;
            float xx = x1 + (x2 - x1) * t;
            float yy = y1 + (y2 - y1) * t;
            if (m >= cap) { cap *= 2; res = realloc(res, sizeof(iris_geo_pt_t)*cap); }
            res[m].x = xx; res[m].y = yy; m++;
        }
    }

    int w = 0;
    for (int i = 0; i < m; ++i) {
        int dup = 0;
        for (int j = 0; j < w; ++j)
            if (res[j].x == res[i].x && res[j].y == res[i].y) { dup = 1; break; }
        if (!dup) res[w++] = res[i];
    }
    *out = res; return w;
}


/* ==========================================================================
 * box_dilate (thay thế cv2.blur) cho filter_contour_points.
 * Kernel (ks x ks), border = BORDER_REFLECT_101. Trả uint8.
 * ========================================================================== */

static void box_dilate(const uint8_t *in, uint8_t *out, int H, int W, int ks)
{
    int r = ks / 2;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            uint8_t hit = 0;
            for (int dy = -r; dy <= r && !hit; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    int yy = y + dy, xx = x + dx;
                    /* BORDER_REFLECT_101 */
                    if (yy < 0)  yy = -yy;
                    if (yy >= H) yy = 2*H - 2 - yy;
                    if (xx < 0)  xx = -xx;
                    if (xx >= W) xx = 2*W - 2 - xx;
                    if (yy < 0)  yy = 0;
                    if (yy >= H) yy = H - 1;
                    if (xx < 0)  xx = 0;
                    if (xx >= W) xx = W - 1;
                    if (in[yy*W+xx]) { hit = 1; break; }
                }
            out[y*W+x] = hit;
        }
}

static int filter_contour_points(const iris_geo_pt_t *poly, int n,
                                 const iris_geo_pt_t *eyeball, int m,
                                 const uint8_t *noise, int H, int W,
                                 float iris_diameter, float min_dist_frac,
                                 iris_geo_pt_t **out)
{
    uint8_t *forbidden = calloc((size_t)H * W, 1);
    if (!forbidden) { *out = NULL; return 0; }

    for (int p = 0; p < H*W; ++p) forbidden[p] = noise[p] ? 1 : 0;
    for (int i = 0; i < m; ++i) {
        int x = (int)lroundf(eyeball[i].x);
        int y = (int)lroundf(eyeball[i].y);
        if (x>=0 && x<W && y>=0 && y<H) forbidden[y*W+x] = 1;
    }

    int k  = (int)lroundf(min_dist_frac * iris_diameter);
    int ks = 2 * k + 1;
    uint8_t *dil = malloc((size_t)H * W);
    if (!dil) { free(forbidden); *out = NULL; return 0; }
    box_dilate(forbidden, dil, H, W, ks);

    iris_geo_pt_t *res = malloc(sizeof(iris_geo_pt_t) * n);
    int w = 0;
    for (int i = 0; i < n; ++i) {
        int x = (int)lroundf(poly[i].x);
        int y = (int)lroundf(poly[i].y);
        bool forb = false;
        if (x>=0 && x<W && y>=0 && y<H) forb = (dil[y*W+x] != 0);
        if (!forb) res[w++] = poly[i];
    }
    free(forbidden); free(dil);
    *out = res; return w;
}


/* ==========================================================================
 * compute_eye_angle — moments của polygon
 * ========================================================================== */

static float compute_eye_angle(const iris_geo_pt_t *poly, int n, float ecc_thr)
{
    /* Moments thô m00, m10, m01 theo công thức polygon (Green's theorem). */
    double m00=0, m10=0, m01=0, m20=0, m11=0, m02=0;
    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        double xi=poly[i].x, yi=poly[i].y, xj=poly[j].x, yj=poly[j].y;
        double cross = xi*yj - xj*yi;
        m00 += cross;
        m10 += (xi + xj) * cross;
        m01 += (yi + yj) * cross;
        m20 += (xi*xi + xi*xj + xj*xj) * cross;
        m11 += (2*xi*yi + xi*yj + xj*yi + 2*xj*yj) * cross;
        m02 += (yi*yi + yi*yj + yj*yj) * cross;
    }
    m00 /= 2.0;  m10 /= 6.0;  m01 /= 6.0;
    m20 /= 12.0; m11 /= 24.0; m02 /= 12.0;

    if (fabs(m00) < 1e-12) return 0.0f;
    double cx = m10 / m00, cy = m01 / m00;
    double mu20 = m20 - cx*m10;
    double mu02 = m02 - cy*m01;
    double mu11 = m11 - cx*m01;

    double angle = 0.5 * atan2(2.0*mu11, mu20 - mu02);
    /* Về khoảng [-pi/2, pi/2) */
    angle = fmod(angle + IRIS_PI/2.0, IRIS_PI);
    if (angle < 0) angle += IRIS_PI;
    angle -= IRIS_PI/2.0;
    return (float)angle;
}


/* ==========================================================================
 * find_center_one — bisectors method, phần tính tâm iris/pupil.
 * ========================================================================== */

static void find_center_one(const iris_geo_pt_t *poly, int n, float diameter,
                            int num_bisectors, float min_dist_frac,
                            int max_iter, uint32_t seed,
                            double *out_cx, double *out_cy)
{
    iris_mt19937_t rng; iris_mt_seed(&rng, seed);
    float min_d = min_dist_frac * diameter;
    min_d = min_d * min_d;  /* so sánh bình phương để tránh sqrt */

    double (*fst)[2] = malloc(sizeof(double[2]) * (num_bisectors + 256));
    double (*sec)[2] = malloc(sizeof(double[2]) * (num_bisectors + 256));
    int cnt = 0;

    for (int it = 0; it < max_iter && cnt < num_bisectors; ++it) {
        /* numpy: idx = rng.choice(n, size=(num_bisectors, 2)).
         * Sinh theo hàng: mỗi bisector lấy 2 chỉ số liên tiếp. */
        for (int b = 0; b < num_bisectors; ++b) {
            uint32_t i0 = iris_mt_randint(&rng, (uint32_t)n);
            uint32_t i1 = iris_mt_randint(&rng, (uint32_t)n);
            float x1 = poly[i0].x, y1 = poly[i0].y;
            float x2 = poly[i1].x, y2 = poly[i1].y;
            float dx = x1 - x2, dy = y1 - y2;
            float d = dx*dx + dy*dy;  /* so sánh bình phương */
            if (d > min_d && cnt < num_bisectors) {
                double mcx = (x1 + x2) / 2.0, mcy = (y1 + y2) / 2.0;
                /* np.fliplr(p2-p1) rồi đổi dấu thành phần thứ 2:
                 *   v = (vx, vy) -> fliplr -> (vy, vx) -> inv[:,1]*=-1 -> (vy, -vx) */
                double vx = x2 - x1, vy = y2 - y1;
                double ix = vy, iy = -vx;
                double nrm = sqrt(ix*ix + iy*iy);
                if (nrm < 1e-12) continue;
                ix /= nrm; iy /= nrm;
                fst[cnt][0] = mcx - ix; fst[cnt][1] = mcy - iy;
                sec[cnt][0] = mcx + ix; sec[cnt][1] = mcy + iy;
                cnt++;
            }
        }
    }

    /* find_best_intersection: R = sum(I - n·nᵀ), q = sum((I - n·nᵀ)·fst) */
    double R[2][2] = {{0,0},{0,0}}, q[2] = {0,0};
    for (int i = 0; i < cnt; ++i) {
        double nx = sec[i][0] - fst[i][0];
        double ny = sec[i][1] - fst[i][1];
        double nn = sqrt(nx*nx + ny*ny);
        if (nn < 1e-12) continue;
        nx /= nn; ny /= nn;
        double p00 = 1 - nx*nx, p01 = -nx*ny;
        double p10 = -ny*nx,    p11 = 1 - ny*ny;
        R[0][0] += p00; R[0][1] += p01;
        R[1][0] += p10; R[1][1] += p11;
        q[0] += p00*fst[i][0] + p01*fst[i][1];
        q[1] += p10*fst[i][0] + p11*fst[i][1];
    }
    solve_2x2(R, q, out_cx, out_cy);
    free(fst); free(sec);
}


/* ==========================================================================
 * linear_extrapolation — mở rộng polygon thành lưới phi đều 360°.
 * ========================================================================== */

static int linear_extrapolation(const iris_geo_pt_t *poly, int n,
                                double cx, double cy, float dphi_deg,
                                iris_geo_pt_t **out)
{
    float *rho = malloc(sizeof(float)*n), *phi = malloc(sizeof(float)*n);
    for (int i=0;i<n;++i)
        iris_cart2pol(poly[i].x, poly[i].y, (float)cx, (float)cy, &rho[i], &phi[i]);

    /* Sắp xếp theo phi để interp đúng thứ tự. */
    int *order = malloc(sizeof(int)*n);
    for (int i=0;i<n;++i) order[i]=i;
    for (int a=1;a<n;++a){int key=order[a];float kp=phi[key];int b=a-1;
        while(b>=0&&phi[order[b]]>kp){order[b+1]=order[b];b--;}order[b+1]=key;}
    float *sphi=malloc(sizeof(float)*n), *srho=malloc(sizeof(float)*n);
    for(int i=0;i<n;++i){sphi[i]=phi[order[i]];srho[i]=rho[order[i]];}

    /* Pad 3 chu kỳ để interp tuần hoàn. */
    int P=3*n;
    float *ppad=malloc(sizeof(float)*P), *rpad=malloc(sizeof(float)*P);
    float twopi=2.0f*(float)IRIS_PI;
    for(int i=0;i<n;++i){
        ppad[i]=sphi[i]-twopi;     rpad[i]=srho[i];
        ppad[i+n]=sphi[i];         rpad[i+n]=srho[i];
        ppad[i+2*n]=sphi[i]+twopi; rpad[i+2*n]=srho[i];
    }

    float dphi=dphi_deg*(float)IRIS_PI/180.0f;
    float pmin=ppad[0], pmax=ppad[P-1];
    int U=(int)((pmax-pmin)/dphi); if(U<1)U=1;
    iris_geo_pt_t *res=malloc(sizeof(iris_geo_pt_t)*U); int w=0;
    for(int i=0;i<U;++i){
        float pv=pmin+i*dphi;
        if(!(pv>=0.0f && pv<twopi)) continue;
        float rv;
        if(pv<=ppad[0]) rv=rpad[0];
        else if(pv>=ppad[P-1]) rv=rpad[P-1];
        else{
            int lo=0,hi=P-1;
            while(hi-lo>1){int mid=(lo+hi)/2;if(ppad[mid]<=pv)lo=mid;else hi=mid;}
            float t=(pv-ppad[lo])/(ppad[hi]-ppad[lo]+1e-20f);
            rv=rpad[lo]+t*(rpad[hi]-rpad[lo]);
        }
        float xx,yy; iris_pol2cart(rv,pv,(float)cx,(float)cy,&xx,&yy);
        res[w].x=xx; res[w].y=yy; w++;
    }
    free(rho);free(phi);free(order);free(sphi);free(srho);free(ppad);free(rpad);
    *out=res; return w;
}


/* ==========================================================================
 * Hàm tổng: estimate_geometry.
 * ========================================================================== */

void iris_geo_default_cfg(iris_geo_cfg_t *cfg)
{
    cfg->specular_thr      = 180;
    cfg->area_rel_tr       = 0.03f;
    cfg->interp_frac       = 0.01f;
    cfg->min_dist_frac     = 0.005f;
    cfg->num_bisectors     = 100;
    cfg->bisector_min_frac = 0.75f;
    cfg->bisector_max_iter = 50;
    cfg->bisector_seed     = 142857;
    cfg->smooth_dphi_deg   = 1.0f;
    cfg->smooth_kernel_deg = 10.0f;
    cfg->smooth_gap_deg    = 10.0f;
    cfg->extrap_dphi_deg   = 360.0f/512.0f;
    cfg->ecc_threshold     = 0.1f;
}

void iris_geometry_init(iris_geometry_t *g)
{
    iris_poly_init(&g->pupil); iris_poly_init(&g->iris); iris_poly_init(&g->eyeball);
    g->eye_angle = 0.0f; g->ok = false;
}

void iris_geometry_free(iris_geometry_t *g)
{
    iris_poly_free(&g->pupil); iris_poly_free(&g->iris); iris_poly_free(&g->eyeball);
}

static void adopt(iris_poly_t *p, iris_geo_pt_t *pts, int n)
{
    iris_poly_free(p); p->pts = pts; p->n = n; p->cap = n;
}

int iris_estimate_geometry(const uint8_t *pupil_mask,
                           const uint8_t *iris_mask_in,
                           const uint8_t *eyeball_mask,
                           const uint8_t *eyelash_mask,
                           const uint8_t *img_gray,
                           int H, int W,
                           const iris_geo_cfg_t *cfg,
                           iris_geometry_t *g)
{
    iris_geometry_init(g);

    /* Bước K.2: fill holes — iris = pupil | iris_ring, eyeball = pupil | iris | eyeball. */
    uint8_t *filled_iris    = malloc((size_t)H*W);
    uint8_t *filled_eyeball = malloc((size_t)H*W);
    for (int p=0;p<H*W;++p){
        filled_iris[p]    = pupil_mask[p] | iris_mask_in[p];
        filled_eyeball[p] = pupil_mask[p] | iris_mask_in[p] | eyeball_mask[p];
    }

    /* Bước K.3: tìm contour blob lớn nhất của từng mask. */
    iris_geo_pt_t *pupil_raw=NULL, *iris_raw=NULL, *eyeball_raw=NULL;
    int n_pupil   = find_contour(pupil_mask,     H, W, cfg->area_rel_tr, &pupil_raw);
    int n_iris    = find_contour(filled_iris,    H, W, cfg->area_rel_tr, &iris_raw);
    int n_eyeball = find_contour(filled_eyeball, H, W, cfg->area_rel_tr, &eyeball_raw);
    free(filled_iris); free(filled_eyeball);
    if (n_pupil<3 || n_iris<3 || n_eyeball<3) {
        free(pupil_raw); free(iris_raw); free(eyeball_raw); return -1;
    }

    float iris_d   = estimate_diameter(iris_raw, n_iris);
    float max_dist = cfg->interp_frac * iris_d;

    /* Bước K.4: nội suy thêm điểm giữa các cặp cách nhau > max_dist. */
    iris_geo_pt_t *pupil_int, *iris_int, *eyeball_int;
    int np2 = interpolate_polygon(pupil_raw,   n_pupil,   max_dist, &pupil_int);
    int ni2 = interpolate_polygon(iris_raw,    n_iris,    max_dist, &iris_int);
    int ne2 = interpolate_polygon(eyeball_raw, n_eyeball, max_dist, &eyeball_int);
    free(pupil_raw); free(iris_raw); free(eyeball_raw);

    /* Bước K.5: loại điểm gần eyelash / specular / biên eyeball. */
    uint8_t *noise = malloc((size_t)H*W);
    for (int p=0;p<H*W;++p)
        noise[p] = eyelash_mask[p] || (img_gray[p] >= cfg->specular_thr);
    iris_geo_pt_t *pupil_filt, *iris_filt;
    int npf = filter_contour_points(pupil_int, np2, eyeball_int, ne2, noise,
                                    H, W, iris_d, cfg->min_dist_frac, &pupil_filt);
    int nif = filter_contour_points(iris_int,  ni2, eyeball_int, ne2, noise,
                                    H, W, iris_d, cfg->min_dist_frac, &iris_filt);
    free(noise); free(pupil_int); free(iris_int);
    if (npf<3 || nif<3) {
        free(pupil_filt); free(iris_filt); free(eyeball_int); return -1;
    }

    /* Bước K.6: góc xoay mắt từ moments của eyeball. */
    g->eye_angle = compute_eye_angle(eyeball_int, ne2, cfg->ecc_threshold);

    /* Bước K.7: tâm iris/pupil bằng phương pháp bisectors. */
    float pupil_d = estimate_diameter(pupil_filt, npf);
    float iris_df = estimate_diameter(iris_filt,  nif);
    double pcx, pcy, icx, icy;
    find_center_one(pupil_filt, npf, pupil_d, cfg->num_bisectors,
                    cfg->bisector_min_frac, cfg->bisector_max_iter,
                    (uint32_t)cfg->bisector_seed, &pcx, &pcy);
    find_center_one(iris_filt, nif, iris_df, cfg->num_bisectors,
                    cfg->bisector_min_frac, cfg->bisector_max_iter,
                    (uint32_t)cfg->bisector_seed, &icx, &icy);

    /* Bước K.9: extrapolate 360° trên lưới phi đều. */
    iris_geo_pt_t *pupil_final, *iris_final;
    int npF = linear_extrapolation(pupil_filt, npf, pcx, pcy, cfg->extrap_dphi_deg, &pupil_final);
    int niF = linear_extrapolation(iris_filt,  nif, icx, icy, cfg->extrap_dphi_deg, &iris_final);
    free(pupil_filt); free(iris_filt);

    adopt(&g->pupil,   pupil_final, npF);
    adopt(&g->iris,    iris_final,  niF);
    adopt(&g->eyeball, eyeball_int, ne2);
    g->ok = true;
    return 0;
}
