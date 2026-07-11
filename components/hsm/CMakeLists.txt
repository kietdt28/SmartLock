idf_component_register(
    SRCS "sl_hsm.c"
    INCLUDE_DIRS "."
    REQUIRES  log Task sl_save_data in_display
)