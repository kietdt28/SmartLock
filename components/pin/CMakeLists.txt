idf_component_register(
    SRCS "sl_pin.c"
    INCLUDE_DIRS "."
    REQUIRES mpr121 esp_driver_i2c esp_driver_gpio sl_save_data mbedtls esp_timer sl_save_data Task
)