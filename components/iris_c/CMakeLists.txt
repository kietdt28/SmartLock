idf_component_register(
    SRCS
        "iris_geometry.c"
        "iris_normalize.c"
        "iris_gabor.c"
        "iris_matcher.c"
        "iris_pipeline.c"
    INCLUDE_DIRS
        "."
    REQUIRES
        log iris_c lvgl spiffs esp_lvgl_port freertos log heap esp_jpeg esp-dl in_display
) 

target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -ffast-math)
