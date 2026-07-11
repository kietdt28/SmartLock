idf_component_register(SRCS "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES esp_wifi nvs_flash esp_driver_i2c 
                    esp_driver_uart esp_driver_spi  esp_driver_gpio sl_as608 sl_save_data in_display hsm out_display
                    test_iris
                    )
spiffs_create_partition_image(storage ../spiffs_image FLASH_IN_PROJECT)

