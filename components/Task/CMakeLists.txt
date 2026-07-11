idf_component_register(
    SRCS "sl_bus.c" "sl_power.c" "sl_sensor_task.c"
    INCLUDE_DIRS "."
    REQUIRES log esp_timer esp_driver_uart sl_save_data esp-idf-pn532 esp_driver_i2c sl_as608 pin sl_pn532 hsm
)