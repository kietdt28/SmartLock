#include "sl_nvs.h"
#include "sl_userdb.h"
#include "sl_db_modules.h"
#include "sl_bus.h"
#include "sl_power.h"
#include "sl_sensor_task.h"
#include "sl_hsm.h"
#include "wrap_indoor_display.h"
#include "sl_out_display.h"
#include "sl_ui.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "sl_iristest.h"
#include "sl_irisdb.h"

static const char *TAG = "MAIN";
void app_main(void)
{
    //Khởi tạo; load; các biến dữ liệu
    if (sl_nvs_init() != SL_OK) { ESP_LOGE("app", "NVS init failed"); return; }

    // Đọc từ bộ nhớ NVS đê xem thành viên, nếu chưa từng được lưu thì tạo
    // vùng trên nvs với namspace là "userdb"
    sl_userdb_init();
    

    // Đọc các cài đặt mặc định của hệ thống nếu có; không thì khởi tạo vùng nhớ nvs cho lần đầu tiên
    // với các giá trị mặc định
    sl_settings_init();

    // Đọc log hiện có trong NVS
    sl_auditlog_init();

    // Đọc trạng thái cũ của hệ thống; nếu chưa có thì tạo mới và khởi tạo mặc đinh là "locked"
    sl_sysstate_init();

    //Xem các file được lưu trong phân vùng spiffs có định dạng tên là .jpg. Những
    // file hợp lệ thì được lưu vào buffer chuyên chứa đường dẫn tới các file này
    // Hàm này chỉ đọc những file ảnh dùng để chạy test mống mắt(không phải đăng kí) 
    sl_iristest_init();

    //Kiểm tra thử xem phân vùng này có lưu xóa được không; mục đihcs xác định xem có lưu
    // dược mã mống mắt hay không
    sl_irisdb_init();

    //đọc tên file từ phần vùng spiffs dùng để đăng ký mống mắt với tên file có dạng là enr_...
    // cũng lưu đường dẫn vào một buffer path
    sl_iris_enroll_scan();


    //Khởi tạo buss i2c dùng chung
    i2c_master_bus_handle_t bus = NULL;
    sl_bus_init(&bus);

    //Khởi tạo màn hình ngoài (phải ở sau BUS i2c )
    sl_out_display_init();

    // Tạo queue HSM các task cần liên kết đến hệ thống máy sẽ gửi event vào đây
    QueueHandle_t evt_q = xQueueCreate(16, sizeof(sl_event_t));
    configASSERT(evt_q);

    // Khởi tạo GPIO liên quan đến loa; phát hiện người đến gần; relay; phát hiện đóng mở cánh cửa
    sl_power_init(evt_q);

    // Khởi tạo các ngoại vi trong đó: thẻ từ với bàn phím dùng chung BUS i2c ở trên; khởi tạo uart as608
    sl_sensor_system_init(evt_q);

    // Khởi tạo trạng thái máy khởi tạo các timer và lấy biến hệ thống được nạp vào từ NVS ở bên trên
    // Và bắt đầu chạy từ trạng thái đó
    sl_hsm_init(evt_q);

    // Khởi tạo spi cho màn hình trong; Sau đó khởi tạo bộ điều phối lvgl (tạo task; cấp phát bộ nhớ; tốc độ phải hồi)
    // Sau đó cung cấp chiều dài chiều rộng màn hình; cung cấp buffer để vẽ 
    //Tiếp đến mới gán một số hàm wrap của màn hình trong bằng con trỏ hàm để lvgl điều khiển
    // Ví dụ như: đẩy lên màn hình __flushcb; đọc dữ liệu từ màn hình __touchcb trong file "wrap_indổ_display.c"
    indoor_display_init();
    const lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));
    indoor_display_lvgl_setup();
    
    // Khởi tạo màn hình trong (vẽ lên màn hình menu chính, khởi tạo task enroll vân tay, thẻ từ )
    if (lvgl_port_lock(0)) {
        ui_init();
        ui_hooks_init();
        lvgl_port_unlock();
    }

    // Khởi động các task phát hiện người; task buzzer để bật tắt loa khi có event gửi tới
    sl_power_start_tasks();

    // Khởi tạo các task quét bàn phím; vân tay; thẻ từ. 
    sl_sensor_tasks_start(evt_q);

    // Khởi taoja máy trạng thái quản lý logic của toàn bộ khóa
    sl_hsm_start_task();

    ESP_LOGI("app", "Smart Lock up");

    while (1)
    {   
        // gpio_set_level(SL_DOOR_GPIO,1);
        ESP_LOGI(TAG, "Chan 45 la: %d trang thai la %d",gpio_get_level(SL_DOOR_GPIO), sl_hsm_get_state());
        ESP_LOGI(TAG, "Free heap: %lu B",(unsigned long)esp_get_free_heap_size());
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
    
}




