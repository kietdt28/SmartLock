#include "sl_iristest.h"
#include "dl_model_base.hpp"
#include "esp_log.h"
#include <cmath>
#include "esp_timer.h"

static const char *TAG = "IRIS_SEG";
extern const uint8_t model_espdl[] asm("_binary_model_espdl_start"); 
static dl::Model *s_model = nullptr;
/*================================
Hàm chạy phân đoạn (load tham số được lưu ở flash và chạy)
==================================*/
extern "C" esp_err_t sl_iris_segment_u8(const uint8_t *gray,
                                        uint8_t masks[4][IRIS_SEG_PX])
{
    int64_t start_time = esp_timer_get_time();

    if (!s_model)
        s_model = new dl::Model((const char *)model_espdl,
                                fbs::MODEL_LOCATION_IN_FLASH_RODATA);

    dl::TensorBase *in  = s_model->get_inputs().begin()->second;
    dl::TensorBase *out = s_model->get_outputs().begin()->second;

    // Dau vao: gray [0,255] -> /255 -> luong tu int8 theo scale model
    int8_t *qin = (int8_t *)in->get_element_ptr();
    float in_scale = std::pow(2.0f, in->exponent);
    for (int i = 0; i < IRIS_SEG_PX; i++) {
        int q = lroundf((gray[i] / 255.0f) / in_scale);
        qin[i] = (int8_t)(q > 127 ? 127 : (q < -128 ? -128 : q));
    }

    s_model->run();

    int8_t *qout = (int8_t *)out->get_element_ptr();
    float out_scale = std::pow(2.0f, out->exponent);

    // Tu nhan layout: NCHW=[1,4,288,384] (shape[1]==4); NHWC=[1,288,384,4] (shape[3]==4)
    const std::vector<int> &sh = out->shape;
    bool nhwc = (sh.size() == 4 && sh[3] == 4);

    static bool logged = false;
    if (!logged) {
        ESP_LOGI(TAG, "in_exp=%d out_exp=%d out_shape=[%d,%d,%d,%d] layout=%s",
                 in->exponent, out->exponent, sh[0], sh[1], sh[2],
                 sh.size() > 3 ? sh[3] : 0, nhwc ? "NHWC" : "NCHW");
        logged = true;
    }

    for (int i = 0; i < IRIS_SEG_PX; i++)
        for (int c = 0; c < 4; c++) {
            int idx = nhwc ? (i * 4 + c) : (c * IRIS_SEG_PX + i);
            masks[c][i] = (qout[idx] * out_scale > 0.5f) ? 1 : 0;
        }

    int64_t current_us = esp_timer_get_time()-start_time;
    float current_seconds = (float)current_us / 1000000.0f;
    ESP_LOGE("SEG","thoi gian phan doan la %.6f",current_seconds);
    return ESP_OK;
}