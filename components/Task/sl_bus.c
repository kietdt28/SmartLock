#include "sl_bus.h"
#include "esp_log.h"

static const char *TAG = "sl_bus";

/* Định nghĩa các biến toàn cục đã khai báo extern trong sl_bus.h */
SemaphoreHandle_t        g_i2c_mutex = NULL;
i2c_master_bus_handle_t  g_i2c_bus   = NULL;

esp_err_t sl_bus_init(i2c_master_bus_handle_t *bus) {
    (void)bus;
    g_i2c_mutex = xSemaphoreCreateMutex();
    if (!g_i2c_mutex) {
        ESP_LOGE(TAG, "xSemaphoreCreateMutex failed (out of memory?)");
        return ESP_ERR_NO_MEM;
    }

    /* Cấu hình và tạo I2C master bus */
    i2c_master_bus_config_t bus_cfg = {
        .clk_source                   = I2C_CLK_SRC_DEFAULT,
        .i2c_port                     = SL_I2C_PORT,
        .sda_io_num                   = SL_I2C_SDA,
        .scl_io_num                   = SL_I2C_SCL,
        .glitch_ignore_cnt            = 7,
        .flags.enable_internal_pullup = true,
    };

    esp_err_t err = i2c_new_master_bus(&bus_cfg, &g_i2c_bus);
    *bus = g_i2c_bus;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "i2c_new_master_bus failed: %s", esp_err_to_name(err));
        /* Tạo bus hỏng thì trả lại mutex để không giữ tài nguyên thừa */
        vSemaphoreDelete(g_i2c_mutex);
        g_i2c_mutex = NULL;
        return err;
    }
    ESP_LOGI(TAG, "I2C bus OK  SDA=GPIO%d  SCL=GPIO%d  %dkHz",
             SL_I2C_SDA, SL_I2C_SCL, SL_I2C_FREQ_HZ / 1000);
    return ESP_OK;
}

esp_err_t sl_bus_probe(uint8_t addr) {
    if (!g_i2c_bus) {
        ESP_LOGE(TAG, "probe: bus not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    if (!SL_I2C_LOCK()) {
        ESP_LOGW(TAG, "probe 0x%02X: cannot get mutex", addr);
        return ESP_ERR_TIMEOUT;
    }

    esp_err_t err = i2c_master_probe(g_i2c_bus, addr,
                                     pdMS_TO_TICKS(SL_I2C_MUTEX_TIMEOUT_MS));
    SL_I2C_UNLOCK();

    if (err == ESP_OK) {
        ESP_LOGI(TAG, "probe 0x%02X: FOUND", addr);
    } else {
        ESP_LOGI(TAG, "probe 0x%02X: not found (%s)",
                 addr, esp_err_to_name(err));
    }
    return err;
}

void sl_bus_deinit(void) {
    if (g_i2c_bus) {
        i2c_del_master_bus(g_i2c_bus);
        g_i2c_bus = NULL;
    }
    if (g_i2c_mutex) {
        vSemaphoreDelete(g_i2c_mutex);
        g_i2c_mutex = NULL;
    }
    ESP_LOGI(TAG, "I2C bus released");
}