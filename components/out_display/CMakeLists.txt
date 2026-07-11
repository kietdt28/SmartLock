idf_component_register(
    SRCS "sl_out_display.c"
    INCLUDE_DIRS "."
    REQUIRES  log Task sl_save_data sh1106-esp-idf esp_lcd hsm in_display
)