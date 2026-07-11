#include "sl_iristest.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_spiffs.h"
#include "jpeg_decoder.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "lvgl.h"
#include "esp_lvgl_port.h"
#include "sl_ui.h"
#include "iris_pipeline.h"
#include "iris_matcher.h"
#include "iris_gabor_kernels.h"
#include "sl_irisdb.h"
#include "esp_timer.h"

static const char *TAG = "IRISTEST";

/* ── Cấu hình hiển thị ─────────────────────────────────────────────────── */
#define UI_W            240
#define UI_H            320
#define THUMB_W         112      /* 4:3 -> 112x84, dùng cho chế độ 2 ảnh */
#define THUMB_H         84
#define BIG_W           232      /* overlay lớn cho chế độ 1 ảnh (4:3)   */
#define BIG_H           174
#define MAX_IMAGES      16

#define COL_BG_HEX      0x0A1020
#define COL_PANEL_HEX   0x162038
#define COL_OK_HEX      0x39E06B
#define COL_NO_HEX      0xE94560
#define COL_TXT_HEX     0xE0E0E0
#define COL_SUB_HEX     0x93A1B5

#define TINT_IRIS_HEX   0x7A4DFF   /* tím  */
#define TINT_PUPIL_HEX  0x42FF27   /* xanh */
#define TINT_LASH_HEX   0xFF3018   /* đỏ   */

/* ── Danh sách ảnh trong /spiffs ───────────────────────────────────────── */
static char  s_paths[MAX_IMAGES][96];
static char  s_names[MAX_IMAGES][48];
static int   s_count = 0;

static volatile bool s_busy = false;

/* ════════════════════════════════════════════════════════════════════════
 *  MOUNT SPIFFS + QUÉT DANH SÁCH ẢNH
 * ════════════════════════════════════════════════════════════════════════*/
static bool ends_with_jpg(const char *name)
{
    size_t n = strlen(name);
    if (n < 4) return false;
    const char *e = name + n - 4;
    return (strcasecmp(e, ".jpg") == 0) ||
           (n >= 5 && strcasecmp(name + n - 5, ".jpeg") == 0);
}

void sl_iristest_init(void)
{
    esp_vfs_spiffs_conf_t conf = {
        .base_path              = "/spiffs",
        .partition_label        = "storage",
        .max_files              = 8,
        .format_if_mount_failed = false,
    };
    esp_err_t r = esp_vfs_spiffs_register(&conf);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "mount SPIFFS that bai: %s", esp_err_to_name(r));
        return;
    }

    s_count = 0;
    DIR *d = opendir("/spiffs");
    if (!d) { ESP_LOGE(TAG, "opendir /spiffs that bai"); return; }

    struct dirent *de;
    while ((de = readdir(d)) != NULL && s_count < MAX_IMAGES) {
        if (de->d_type == DT_DIR) continue;
        if (!ends_with_jpg(de->d_name)) continue;
        if (strncmp(de->d_name, "enr_", 4) == 0) continue;
        
        snprintf(s_paths[s_count], sizeof(s_paths[0]), "/spiffs/%.80s", de->d_name);
        snprintf(s_names[s_count], sizeof(s_names[0]), "%.47s", de->d_name);
        char *dot = strrchr(s_names[s_count], '.');
        if (dot) *dot = '\0';
        s_count++;
    }
    closedir(d);
    ESP_LOGI(TAG, "Tim thay %d anh JPG trong /spiffs", s_count);
}

int         sl_iristest_count(void)      { return s_count; }
const char *sl_iristest_name(int idx)
{ return (idx >= 0 && idx < s_count) ? s_names[idx] : ""; }

/* ════════════════════════════════════════════════════════════════════════
 *  GIẢI MÃ JPEG -> ẢNH XÁM 384x288
 * ════════════════════════════════════════════════════════════════════════*/
static void *psram_or_internal(size_t sz)
{
    void *p = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM);
    return p ? p : malloc(sz);
}

/* Đọc ảnh từ path được lấy từ khởi tạo bên trên*/
static uint8_t *read_file(const char *path, size_t *out_size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) { fclose(f); return NULL; }
    uint8_t *buf = psram_or_internal((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz) { free(buf); return NULL; }
    *out_size = (size_t)sz;
    return buf;
}

/* Resize song tuyến ảnh xám sW x sH -> dW x dH  */
static void bilinear_gray(const uint8_t *src, int sW, int sH,
                          uint8_t *dst, int dW, int dH)
{
    float fx = (float)sW / dW;
    float fy = (float)sH / dH;
    for (int y = 0; y < dH; y++) {
        float sy = (y + 0.5f) * fy - 0.5f;
        int   y0 = (int)sy; float wy = sy - y0;
        if (y0 < 0) { y0 = 0; wy = 0; }
        if (y0 >= sH - 1) { y0 = sH - 2; wy = 1; }
        if (sH == 1) { y0 = 0; wy = 0; }
        for (int x = 0; x < dW; x++) {
            float sx = (x + 0.5f) * fx - 0.5f;
            int   x0 = (int)sx; float wx = sx - x0;
            if (x0 < 0) { x0 = 0; wx = 0; }
            if (x0 >= sW - 1) { x0 = sW - 2; wx = 1; }
            const uint8_t *r0 = src + (size_t)y0 * sW;
            const uint8_t *r1 = r0 + sW;
            float top = r0[x0] * (1 - wx) + r0[x0 + 1] * wx;
            float bot = r1[x0] * (1 - wx) + r1[x0 + 1] * wx;
            dst[(size_t)y * dW + x] = (uint8_t)(top * (1 - wy) + bot * wy + 0.5f);
        }
    }
}

/*Đọc -> giải mã -> convert sang gray -> resize */
static esp_err_t decode_jpg_gray(const char *path, uint8_t *out_gray /*288*384*/)
{
    size_t jsz = 0;
    uint8_t *jbuf = read_file(path, &jsz);
    if (!jbuf) return ESP_FAIL;

    esp_jpeg_image_cfg_t cfg = {
        .indata      = jbuf,
        .indata_size = jsz,
        .out_format  = JPEG_IMAGE_FORMAT_RGB888,
        .out_scale   = JPEG_IMAGE_SCALE_0,
        .flags       = { .swap_color_bytes = 0 },
    };
    esp_jpeg_image_output_t info;
    if (esp_jpeg_get_image_info(&cfg, &info) != ESP_OK) { free(jbuf); return ESP_FAIL; }

    size_t outsz  = (size_t)info.width * info.height * 3;
    uint8_t *rgb  = psram_or_internal(outsz);
    if (!rgb) { free(jbuf); return ESP_ERR_NO_MEM; }
    cfg.outbuf      = rgb;
    cfg.outbuf_size = outsz;

    esp_jpeg_image_output_t out;
    esp_err_t r = esp_jpeg_decode(&cfg, &out);
    free(jbuf);
    if (r != ESP_OK) { free(rgb); return r; }

    int W = out.width, H = out.height;
    uint8_t *gray = psram_or_internal((size_t)W * H);
    if (!gray) { free(rgb); return ESP_ERR_NO_MEM; }

    // const uint16_t *p = (const uint16_t *)rgb;
    // ESP_LOGE(TAG,"bat dau doc");
    // for (int i = 0; i < W * H; i++) {
    //     uint16_t c = p[i];
    //     int R = ((c >> 11) & 0x1F) * 255 / 31;
    //     int G = ((c >> 5)  & 0x3F) * 255 / 63;
    //     int B = ( c        & 0x1F) * 255 / 31;
    //     gray[i] = (uint8_t)((R * 299 + G * 587 + B * 114) / 1000);
    // }
    // ESP_LOGE(TAG,"Doc xong");

    const uint8_t *p = rgb;                  // doc tung byte, KHONG ep uint16
    for (int i = 0; i < W * H; i++) {
        int R = p[i*3 + 0];
        int G = p[i*3 + 1];
        int B = p[i*3 + 2];
        gray[i] = (uint8_t)((R * 299 + G * 587 + B * 114) / 1000);
    }
    free(rgb);

    bilinear_gray(gray, W, H, out_gray, IRIS_SEG_W, IRIS_SEG_H);
    free(gray);
    return ESP_OK;
}

/* ════════════════════════════════════════════════════════════════════════
 *  GABOR KERNELS (1 lần)
 * ════════════════════════════════════════════════════════════════════════*/
static iris_gabor_kernel_t s_kernels[IRIS_N_FILTERS];
static bool s_kernels_ready = false;

/*Load các tham số đã tạo sẵn bằng python được lưu trong "iris_gabor_kernels.h"
của filter gabor vào buffer s_kernal trên*/
static void ensure_kernels(void)
{
    if (s_kernels_ready) return;
    iris_gabor_kernel_from_q15(&s_kernels[0], IRIS_GK0_ROWS, IRIS_GK0_COLS,
                               iris_gk0_re, iris_gk0_im);
    iris_gabor_kernel_from_q15(&s_kernels[1], IRIS_GK1_ROWS, IRIS_GK1_COLS,
                               iris_gk1_re, iris_gk1_im);
    s_kernels_ready = true;
}

/* ════════════════════════════════════════════════════════════════════════
 *  OVERLAY: ảnh xám 384x288 + tô màu mask -> RGB565 dstW x dstH (nearest)
 *  masks = NULL nếu chỉ vẽ ảnh xám.
 * ════════════════════════════════════════════════════════════════════════*/
static uint16_t rgb565(int r, int g, int b)
{     lv_color_t c = lv_color_make((uint8_t)r, (uint8_t)g, (uint8_t)b);
    return c.full; }

// vẽ chồng kết quả phân đoạn lên ảnh
static void make_overlay(const uint8_t *gray /*288*384*/,
                         uint8_t masks[4][IRIS_SEG_PX] /*hoặc NULL*/,
                         uint16_t *dst, int dstW, int dstH)
{
    for (int y = 0; y < dstH; y++) {
        int sy = y * IRIS_SEG_H / dstH;
        for (int x = 0; x < dstW; x++) {
            int sx = x * IRIS_SEG_W / dstW;
            size_t si = (size_t)sy * IRIS_SEG_W + sx;
            int v = gray[si];
            int R = v, G = v, B = v;
            if (masks) {
                /* iris -> pupil -> lông mi vẽ chồng dần lên trên */
                if (masks[1][si]) { R = (R + 0x7A) / 2; G = (G + 0x4D) / 2; B = (B + 0xFF) / 2; }
                if (masks[2][si]) { R = (R + 0x42) / 2; G = (G + 0xFF) / 2; B = (B + 0x27) / 2; }
                if (masks[3][si]) { R = (R + 0xFF) / 2; G = (G + 0x30) / 2; B = (B + 0x18) / 2; }
            }
            dst[(size_t)y * dstW + x] = rgb565(R, G, B);
        }
    }
}

/* ════════════════════════════════════════════════════════════════════════
 *  MÀN HÌNH KẾT QUẢ
 * ════════════════════════════════════════════════════════════════════════*/
typedef struct {
    lv_img_dsc_t dsc_a, dsc_b;
    uint16_t    *buf_a, *buf_b;   /* buf_b = NULL ở chế độ 1 ảnh */
} result_ctx_t;


// Giải phóng bộ nhớ; gọi khi đã out màn hình xem kết quả
static void result_del_cb(lv_event_t *e)
{
    result_ctx_t *c = (result_ctx_t *)lv_event_get_user_data(e);
    if (!c) return;
    free(c->buf_a);
    free(c->buf_b);
    free(c);
}

//Đang từ màn hình xem kết quả; trở về màn hình test các ảnh
static void back_to_list_cb(lv_event_t *e)
{
    (void)e;
    ui_nav_to(SCREEN_IRIS_TEST, LV_SCR_LOAD_ANIM_NONE);
}


static void wrap_dsc(lv_img_dsc_t *d, uint16_t *buf, int w, int h)
{
    d->header.always_zero = 0;
    d->header.w  = w;
    d->header.h  = h;
    d->header.cf = LV_IMG_CF_TRUE_COLOR;
    d->data_size = (uint32_t)w * h * 2;
    d->data      = (const uint8_t *)buf;
}

static void add_back_btn(lv_obj_t *scr)
{
    lv_obj_t *btn = lv_btn_create(scr);
    lv_obj_set_size(btn, 26, 24);
    lv_obj_align(btn, LV_ALIGN_TOP_LEFT, 4, 6);
    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, LV_SYMBOL_LEFT);
    lv_obj_center(l);
    lv_obj_add_event_cb(btn, back_to_list_cb, LV_EVENT_CLICKED, NULL);
}

//Hiển thị  1 ảnh đã được phân đoạn ở còn trỏ buf lên màn hình
static void show_single(const char *name, uint16_t *buf,
                        bool has_seg, int n_iris, int n_pupil, int n_lash)
{
    if (!lvgl_port_lock(0)) { free(buf); return; }

    result_ctx_t *ctx = calloc(1, sizeof(result_ctx_t));
    ctx->buf_a = buf;
    ctx->buf_b = NULL;
    wrap_dsc(&ctx->dsc_a, buf, BIG_W, BIG_H);

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG_HEX), LV_PART_MAIN);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, result_del_cb, LV_EVENT_DELETE, ctx);

    lv_obj_t *t = lv_label_create(scr);
    lv_label_set_text_fmt(t, "Phan doan: %s", name);
    lv_obj_set_style_text_color(t, lv_color_hex(COL_SUB_HEX), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 14, 10);

    lv_obj_t *img = lv_img_create(scr);
    lv_img_set_src(img, &ctx->dsc_a);
    lv_obj_align(img, LV_ALIGN_TOP_MID, 0, 40);

    static const char *leg_txt[3] = { "iris", "pupil", "mi" };
    static const uint32_t leg_col[3] = { TINT_IRIS_HEX, TINT_PUPIL_HEX, TINT_LASH_HEX };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *lb = lv_label_create(scr);
        lv_label_set_text(lb, leg_txt[i]);
        lv_obj_set_style_text_color(lb, lv_color_hex(leg_col[i]), 0);
        lv_obj_align(lb, LV_ALIGN_TOP_LEFT, 18 + i * 70, 226);
    }

    lv_obj_t *cnt = lv_label_create(scr);
    if (has_seg)
        lv_label_set_text_fmt(cnt, "px  iris=%d  pupil=%d  mi=%d",
                              n_iris, n_pupil, n_lash);
    else
        lv_label_set_text(cnt, "Phan doan that bai (mask rong)");
    lv_obj_set_style_text_color(cnt, lv_color_hex(COL_TXT_HEX), 0);
    lv_obj_align(cnt, LV_ALIGN_TOP_MID, 0, 256);

    add_back_btn(scr);
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, true);
    lvgl_port_unlock();
}

// Hiển thị Kết quả so sánh mống mắt của 2 người lên màn hình. trong đó thum_a và thumb là con trỏ
// trỏ đến buffer đã vẽ chồng lên
static void show_pair(const char *name_a, const char *name_b,
                      uint16_t *thumb_a, uint16_t *thumb_b,
                      bool has_seg, float score, bool match, float threshold)
{
    if (!lvgl_port_lock(0)) { free(thumb_a); free(thumb_b); return; }

    result_ctx_t *ctx = calloc(1, sizeof(result_ctx_t));
    ctx->buf_a = thumb_a;
    ctx->buf_b = thumb_b;
    wrap_dsc(&ctx->dsc_a, thumb_a, THUMB_W, THUMB_H);
    wrap_dsc(&ctx->dsc_b, thumb_b, THUMB_W, THUMB_H);

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr,
        (has_seg && match) ? lv_color_hex(0x0E2A1E) : lv_color_hex(COL_BG_HEX),
        LV_PART_MAIN);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, result_del_cb, LV_EVENT_DELETE, ctx);

    lv_obj_t *t = lv_label_create(scr);
    lv_label_set_text_fmt(t, "%s  vs  %s", name_a, name_b);
    lv_obj_set_style_text_color(t, lv_color_hex(COL_SUB_HEX), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 14, 10);

    lv_obj_t *ia = lv_img_create(scr);
    lv_img_set_src(ia, &ctx->dsc_a);
    lv_obj_align(ia, LV_ALIGN_TOP_LEFT, 6, 40);

    lv_obj_t *ib = lv_img_create(scr);
    lv_img_set_src(ib, &ctx->dsc_b);
    lv_obj_align(ib, LV_ALIGN_TOP_RIGHT, -6, 40);

    if (!has_seg) {
        lv_obj_t *w = lv_label_create(scr);
        lv_label_set_text(w, "Phan doan / pipeline that bai");
        lv_obj_set_style_text_color(w, lv_color_hex(COL_NO_HEX), 0);
        lv_obj_align(w, LV_ALIGN_CENTER, 0, 40);
    } else {
        lv_obj_t *v = lv_label_create(scr);
        lv_label_set_text(v, match ? "MATCH" : "NO MATCH");
        lv_obj_set_style_text_color(v,
            match ? lv_color_hex(COL_OK_HEX) : lv_color_hex(COL_NO_HEX), 0);
        lv_obj_align(v, LV_ALIGN_CENTER, 0, 20);

        char buf[64];
        snprintf(buf, sizeof(buf), "HD = %.4f  (nguong %.2f)", score, threshold);
        lv_obj_t *s = lv_label_create(scr);
        lv_label_set_text(s, buf);
        lv_obj_set_style_text_color(s, lv_color_hex(COL_TXT_HEX), 0);
        lv_obj_align(s, LV_ALIGN_CENTER, 0, 48);

        lv_obj_t *bar = lv_bar_create(scr);
        lv_obj_set_size(bar, 200, 12);
        lv_obj_align(bar, LV_ALIGN_CENTER, 0, 74);
        lv_bar_set_range(bar, 0, 100);
        int pct = (int)(score / 0.60f * 100.0f);
        if (pct > 100) pct = 100;
        if (pct < 0)   pct = 0;
        lv_bar_set_value(bar, pct, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(bar,
            match ? lv_color_hex(COL_OK_HEX) : lv_color_hex(COL_NO_HEX),
            LV_PART_INDICATOR);
    }

    add_back_btn(scr);
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, true);
    lvgl_port_unlock();
}

/* ════════════════════════════════════════════════════════════════════════
 *  TASK CHẠY TEST
 *  arg.b < 0  -> chế độ 1 ảnh (chỉ phân đoạn)
 * ════════════════════════════════════════════════════════════════════════*/
typedef struct { int a, b; } run_arg_t;

// đếm số điểm ảnh đã dự đoán được của mỗi vùng
static int count_mask(uint8_t *m)
{ int s = 0; for (int i = 0; i < IRIS_SEG_PX; i++) s += m[i]; return s; }

/*
1:lấy đường dẫn từ index được bọc trong "run_arg_t"
2:Nếu tồn tại 1 index thì chạy chế độ single;
3: Cấp phát bộ nhớ cần dùng; nạp bộ lọc gabor
4: Giải mã ảnh 
5: Chạy phân đoạn
6: Nếu phân đoạn thành công thì đưa qua pipeline trích xuất đặc trưng
7: Nếu như như "param" có một index thì vẽ kết quả ra; nếu có 2 thì so sánh 2 kết quả và cũng vẽ ra
*/
static void run_task(void *param)
{
    run_arg_t arg = *(run_arg_t *)param;
    free(param);
    bool single = (arg.b < 0);

    char name_a[48], name_b[48] = {0};
    snprintf(name_a, sizeof name_a, "%s", s_names[arg.a]);
    if (!single) snprintf(name_b, sizeof name_b, "%s", s_names[arg.b]);

    ensure_kernels();

    uint8_t *grayA = psram_or_internal(IRIS_SEG_PX);
    uint8_t *grayB = single ? NULL : psram_or_internal(IRIS_SEG_PX);
    uint8_t (*maskA)[IRIS_SEG_PX] = psram_or_internal(4 * IRIS_SEG_PX);
    uint8_t (*maskB)[IRIS_SEG_PX] = single ? NULL : psram_or_internal(4 * IRIS_SEG_PX);

    bool ok_decode = grayA && maskA
                  && decode_jpg_gray(s_paths[arg.a], grayA) == ESP_OK
                  && (single || (grayB && maskB
                                 && decode_jpg_gray(s_paths[arg.b], grayB) == ESP_OK));
    bool  has_seg = false;
    float score = 0; bool match = false; float thr = 0.37f;
    int   nI = 0, nP = 0, nL = 0;

    if (ok_decode) {
        ESP_LOGE(TAG, "Decode ok");
        esp_err_t sa = sl_iris_segment_u8(grayA, maskA);
        esp_err_t sb = single ? ESP_OK : sl_iris_segment_u8(grayB, maskB);
        has_seg = (sa == ESP_OK && sb == ESP_OK);

        if (has_seg) {
            /* CHẨN ĐOÁN: gần 0 hoặc gần 110592 = phân đoạn sai, không phải pipeline */
            ESP_LOGI(TAG, "A eyeball=%d iris=%d pupil=%d lash=%d",
                     count_mask(maskA[0]), count_mask(maskA[1]),
                     count_mask(maskA[2]), count_mask(maskA[3]));
            nI = count_mask(maskA[1]); nP = count_mask(maskA[2]); nL = count_mask(maskA[3]);
            if (!single)
                ESP_LOGI(TAG, "B eyeball=%d iris=%d pupil=%d lash=%d",
                         count_mask(maskB[0]), count_mask(maskB[1]),
                         count_mask(maskB[2]), count_mask(maskB[3]));
        }

        if (has_seg && !single) {
            iris_template_t *tplA = psram_or_internal(sizeof(iris_template_t));
            iris_template_t *tplB = psram_or_internal(sizeof(iris_template_t));
            if (tplA && tplB) {
                /* ánh xạ kênh: 0=eyeball 1=iris 2=pupil 3=eyelashes */
                int rA = iris_pipeline_extract(grayA, maskA[2], maskA[1], maskA[0],
                                               maskA[3], IRIS_SEG_H, IRIS_SEG_W,
                                               s_kernels, tplA);
                int rB = iris_pipeline_extract(grayB, maskB[2], maskB[1], maskB[0],
                                               maskB[3], IRIS_SEG_H, IRIS_SEG_W,
                                               s_kernels, tplB);
                if (rA == 0 && rB == 0) {
                    iris_matcher_cfg_t mcfg; iris_matcher_default_cfg(&mcfg);
                    iris_match_result_t res;
                    int64_t start=esp_timer_get_time();
                    iris_hamming_match(tplA, tplB, NULL, &mcfg, &res);
                    float second=(float)(esp_timer_get_time()-start)/1000000.0f;
                    score = res.score; match = res.verdict; thr = res.threshold;
                    ESP_LOGE("Match","Thoi gian la: %.6f, score: %f",second,score);
                } else {
                    ESP_LOGW(TAG, "pipeline that bai rA=%d rB=%d", rA, rB);
                    has_seg = false;
                }
            } else {
                ESP_LOGE(TAG, "Khong cap phat duoc template");
                has_seg = false;
            }
            free(tplA);
            free(tplB);
        }
    }

    if (single) {
        uint16_t *ov = malloc(BIG_W * BIG_H * 2);
        if (ov && ok_decode) {
            make_overlay(grayA, has_seg ? maskA : NULL, ov, BIG_W, BIG_H);
            show_single(name_a, ov, has_seg, nI, nP, nL);
        } else {
            free(ov);
            ESP_LOGE(TAG, "Khong tao duoc overlay / giai ma that bai");
        }
    } else {
        uint16_t *ta = malloc(THUMB_W * THUMB_H * 2);
        uint16_t *tb = malloc(THUMB_W * THUMB_H * 2);
        if (ta && tb && ok_decode) {
            make_overlay(grayA, has_seg ? maskA : NULL, ta, THUMB_W, THUMB_H);
            make_overlay(grayB, has_seg ? maskB : NULL, tb, THUMB_W, THUMB_H);
            show_pair(name_a, name_b, ta, tb, has_seg, score, match, thr);
        } else {
            free(ta); free(tb);
            ESP_LOGE(TAG, "Khong tao duoc thumbnail / giai ma that bai");
        }
    }

    free(grayA); free(grayB); free(maskA); free(maskB);
    s_busy = false;
    vTaskDelete(NULL);
}

/*Hàm này để khởi tạo task run_task; mục đích chính là chạy hàm run_task với từng đầu vào cụ thể
1: 0< idxA < số ảnh và 0< idxB < số ảnh thì chạy so sánh 2 ảnh
2: 0< idxA < số ảnh và idxB < 0 thì chạy phân đoạn ảnh idxA

*/
bool sl_iristest_run_async(int idxA, int idxB)
{
    if (s_busy) return false;
    if (idxA < 0 || idxA >= s_count) return false;
    if (idxB >= s_count) return false;          /* idxB < 0 hợp lệ = chế độ 1 ảnh */

    run_arg_t *arg = malloc(sizeof(run_arg_t));
    if (!arg) return false;
    arg->a = idxA; arg->b = idxB;

    s_busy = true;
    if (xTaskCreate(run_task, "iristest", 32768, arg, 4, NULL) != pdPASS) {
        s_busy = false;
        free(arg);
        return false;
    }
    return true;
}

// Hiển thị kết quả lên màn hình ảnh được lưu trong địa chỉ buf lên màn hình
static void show_view(const char *name, uint16_t *buf)
{
    if (!lvgl_port_lock(0)) { free(buf); return; }

    result_ctx_t *ctx = calloc(1, sizeof(result_ctx_t));
    ctx->buf_a = buf;
    ctx->buf_b = NULL;
    wrap_dsc(&ctx->dsc_a, buf, BIG_W, BIG_H);

    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(COL_BG_HEX), LV_PART_MAIN);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, result_del_cb, LV_EVENT_DELETE, ctx);

    lv_obj_t *t = lv_label_create(scr);
    lv_label_set_text_fmt(t, "Xem anh: %s", name);
    lv_obj_set_style_text_color(t, lv_color_hex(COL_SUB_HEX), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 14, 10);

    lv_obj_t *img = lv_img_create(scr);
    lv_img_set_src(img, &ctx->dsc_a);
    lv_obj_align(img, LV_ALIGN_TOP_MID, 0, 40);

    lv_obj_t *info = lv_label_create(scr);
    lv_label_set_text_fmt(info, "Da giai ma %dx%d (anh xam, kiem tra loang)",
                          IRIS_SEG_W, IRIS_SEG_H);
    lv_obj_set_style_text_color(info, lv_color_hex(COL_TXT_HEX), 0);
    lv_obj_align(info, LV_ALIGN_TOP_MID, 0, 252);

    add_back_btn(scr);
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, true);
    lvgl_port_unlock();
}

// Để xem ảnh decode; xác định xem ảnh đầu vào mô hình có chuẩn không
// Phục vụ debug
static void view_task(void *param)
{
    int idx = *(int *)param;
    free(param);

    uint8_t *gray = psram_or_internal(IRIS_SEG_PX);
    bool ok = gray && decode_jpg_gray(s_paths[idx], gray) == ESP_OK;

    if (ok) {
        ESP_LOGI(TAG, "View decode OK: %s", s_names[idx]);
        uint16_t *ov = malloc(BIG_W * BIG_H * 2);
        if (ov) {
            make_overlay(gray, NULL, ov, BIG_W, BIG_H);   /* masks=NULL -> chi anh xam */
            show_view(s_names[idx], ov);
        } else {
            ESP_LOGE(TAG, "Khong cap phat duoc buffer hien thi");
        }
    } else {
        ESP_LOGE(TAG, "View decode that bai: idx=%d", idx);
    }

    free(gray);
    s_busy = false;
    vTaskDelete(NULL);
}

// Tạo task chạy "view_task" xem ảnh trong spiff có chuẩn không
bool sl_iristest_view_async(int idx)
{
    if (s_busy) return false;
    if (idx < 0 || idx >= s_count) return false;

    int *p = malloc(sizeof(int));
    if (!p) return false;
    *p = idx;

    s_busy = true;
    if (xTaskCreate(view_task, "irisview", 16384, p, 4, NULL) != pdPASS) {
        s_busy = false;
        free(p);
        return false;
    }
    return true;
}

/*============================================================================
 * sl_iristest.c — Đăng ký và nhận dạng mống mắt với database
 * Quy ước nguồn ảnh ĐĂNG KÝ (tách khỏi ảnh test):
 *      file JPG trong /spiffs có tên bắt đầu bằng "enr_"  (vd: enr_A.jpg)
 * ==========================================================================*/

/* ── Danh sách ảnh đăng ký (tách khỏi s_paths của test) ─────────────────── */
#define MAX_ENROLL_IMAGES 16
static char s_enr_paths[MAX_ENROLL_IMAGES][96];
static char s_enr_names[MAX_ENROLL_IMAGES][48];
static int  s_enr_count = 0;

/*
Quét biến toàn cục "s_enr_paths" để xác định xem có bao nhiêu ảnh có tên bắt đầu là enr_
*/
void sl_iris_enroll_scan(void)
{
    s_enr_count = 0;
    DIR *d = opendir("/spiffs");
    if (!d) { ESP_LOGE(TAG, "opendir /spiffs that bai (enroll)"); return; }

    struct dirent *de;
    while ((de = readdir(d)) != NULL && s_enr_count < MAX_ENROLL_IMAGES) {
        if (strncmp(de->d_name, "enr_", 4) != 0) continue;   /* chỉ lấy enr_*  */
        if (!ends_with_jpg(de->d_name))          continue;

        snprintf(s_enr_paths[s_enr_count], sizeof(s_enr_paths[0]),
                 "/spiffs/%.80s", de->d_name);

        /* Tên hiển thị: bỏ tiền tố "enr_" và phần đuôi mở rộng. */
        snprintf(s_enr_names[s_enr_count], sizeof(s_enr_names[0]),
                 "%.40s", de->d_name + 4);
        char *dot = strrchr(s_enr_names[s_enr_count], '.');
        if (dot) *dot = '\0';

        s_enr_count++;
    }
    closedir(d);
    ESP_LOGI(TAG, "Tim thay %d anh dang ky (enr_*.jpg)", s_enr_count);
}

int         sl_iris_enroll_count(void) { return s_enr_count; }

// Lấy tên hiển thị lên màn hình
const char *sl_iris_enroll_name(int idx)
{
    return (idx >= 0 && idx < s_enr_count) ? s_enr_names[idx] : "";
}

/* ── Callback báo kết quả: weak no-op, tầng UI sẽ override để hiện thông báo ── */
__attribute__((weak))
void sl_iris_op_report(sl_iris_op_result_t res, int matched_id, float score)
{
    (void)res; (void)matched_id; (void)score;
}

/*
Trích xuất ra mã code từ đường dẫn đầu vào path; vàu lưu ở dịa chỉ out
*/
static int extract_template_from_path(const char *path, iris_template_t *out)
{
    ensure_kernels();

    uint8_t *gray = psram_or_internal(IRIS_SEG_PX);
    uint8_t (*mask)[IRIS_SEG_PX] = psram_or_internal(4 * IRIS_SEG_PX);

    int rc = -100;   /* mặc định: lỗi cấp phát / giải mã / phân đoạn */
    if (gray && mask &&
        decode_jpg_gray(path, gray) == ESP_OK &&
        sl_iris_segment_u8(gray, mask) == ESP_OK) {
        /* ánh xạ kênh: pupil=mask[2], iris=mask[1], eyeball=mask[0], lash=mask[3] */
        rc = iris_pipeline_extract(gray, mask[2], mask[1], mask[0], mask[3],
                                   IRIS_SEG_H, IRIS_SEG_W, s_kernels, out);
    }

    free(gray);
    free(mask);
    return rc;   /* 0 = OK */
}


typedef struct { uint8_t user_id; int idx; bool is_enroll; } iris_op_arg_t;

/*
1: cấp phát bộ nhớ
2: Lấy path từ biến toàn cục "s_enr_paths" hoặc "s_paths"
3: Trích xuất đặc trưng từ path và lưu vào tpl
4: Nếu thất bại thì hiển thị lên màn hình
5:  nếu thành công thì mã tpl đó đi so sánh bằng hàm "sl_irisdb_identify" ở bên sl_irisdb.c
6: Sau đó hiển thị lên màn hình
Vừa có thể chạy đăng ký; vừa có thể chạy tìm kiếm trong database
*/
static void iris_op_task(void *param)
{
    iris_op_arg_t a = *(iris_op_arg_t *)param;
    free(param);

    iris_template_t *tpl = psram_or_internal(sizeof(iris_template_t));
    if (!tpl) {
        sl_iris_op_report(a.is_enroll ? IRIS_OP_ENROLL_FAIL : IRIS_OP_IDENTIFY_FAIL,
                          -1, 0.0f);
        s_busy = false; vTaskDelete(NULL); return;
    }

    const char *path = a.is_enroll ? s_enr_paths[a.idx] : s_paths[a.idx];
    int rc = extract_template_from_path(path, tpl);
    if (rc != 0) {
        ESP_LOGW(TAG, "Trich template that bai rc=%d", rc);
        sl_iris_op_report(a.is_enroll ? IRIS_OP_ENROLL_FAIL : IRIS_OP_IDENTIFY_FAIL,
                          -1, 0.0f);
        free(tpl); s_busy = false; vTaskDelete(NULL); return;
    }

    /* So 1:N với toàn bộ người đã đăng ký mống mắt. */
    iris_match_result_t res;
    int64_t start= esp_timer_get_time();
    int hit = sl_irisdb_identify(tpl, &res);
    float second=(float)(esp_timer_get_time()-start)/1000000.0f;
    ESP_LOGE("Match","Thoi gian la: %.6f",second);

    if (a.is_enroll) {
        //Kiểm tra trùng:
        if (hit >= 0 && hit != (int)a.user_id) {
            ESP_LOGW(TAG, "Mong mat trung voi user %d -> tu choi", hit);
            sl_iris_op_report(IRIS_OP_ENROLL_DUP, hit, res.score);
        } else {
            sl_err_t e = sl_irisdb_store(a.user_id, tpl);
            sl_iris_op_report(e == SL_OK ? IRIS_OP_ENROLL_OK : IRIS_OP_ENROLL_FAIL,
                              (int)a.user_id, res.score);
        }
    } else {
        if (hit >= 0) sl_iris_op_report(IRIS_OP_IDENTIFY_MATCH, hit, res.score);
        else          sl_iris_op_report(IRIS_OP_IDENTIFY_NONE, -1, res.score);
    }

    free(tpl);
    s_busy = false;
    vTaskDelete(NULL);
}

/*Khởi tạo task đăng ký mống mắt */
bool sl_iris_enroll_async(uint8_t user_id, int enroll_idx)
{
    if (s_busy) return false;
    if (enroll_idx < 0 || enroll_idx >= s_enr_count) return false;

    iris_op_arg_t *arg = malloc(sizeof(*arg));
    if (!arg) return false;
    arg->user_id = user_id; arg->idx = enroll_idx; arg->is_enroll = true;

    s_busy = true;
    if (xTaskCreate(iris_op_task, "iris_enr", 32768, arg, 4, NULL) != pdPASS) {
        s_busy = false; free(arg); return false;
    }
    return true;
}
/* Khởi tạo task tìm kiếm trong database*/
bool sl_iris_identify_async(int test_idx)
{
    if (s_busy) return false;
    if (test_idx < 0 || test_idx >= s_count) return false;

    iris_op_arg_t *arg = malloc(sizeof(*arg));
    if (!arg) return false;
    arg->user_id = 0xFF; arg->idx = test_idx; arg->is_enroll = false;

    s_busy = true;
    if (xTaskCreate(iris_op_task, "iris_idf", 32768, arg, 4, NULL) != pdPASS) {
        s_busy = false; free(arg); return false;
    }
    return true;
}