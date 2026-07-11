idf_component_register(
    SRCS "sl_ui.c" "sl_ui_hooks.c" "sl_xpt2046.c" "ili9341.c" "wrap_indoor_display.c" "./ili9341.c"
    INCLUDE_DIRS "./"
    REQUIRES esp_driver_gpio log esp_lcd_touch_xpt2046 esp_lcd esp_lcd_touch lvgl esp_lvgl_port sl_as608 Task sl_pn532 pin hsm
    test_iris
            )