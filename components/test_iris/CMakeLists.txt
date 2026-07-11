idf_component_register(
    SRCS "sl_irisdb.c" "sl_iristest.c" "seg.cpp" "sl_irisdb.c"
    INCLUDE_DIRS "."
    REQUIRES iris_c lvgl spiffs esp_lvgl_port freertos log heap esp_jpeg esp-dl in_display
    EMBED_FILES "model.espdl"
)