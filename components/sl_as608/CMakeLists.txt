idf_component_register(
    SRCS "sl_as608.c"
    INCLUDE_DIRS "."
    REQUIRES as608 log esp_timer esp_driver_uart sl_save_data
)