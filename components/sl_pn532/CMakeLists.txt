idf_component_register(
    SRCS "sl_pn532.c"
    INCLUDE_DIRS "."
    REQUIRES log esp_timer esp_driver_uart sl_save_data esp-idf-pn532 esp_driver_i2c Task
)