idf_component_register(SRCS "app_main.c" "board.c" "co5300.c" "display.c" "audio.c" "feed.c" "os_face.c" "touch.c"
                       INCLUDE_DIRS "." "../include"
                       REQUIRES orbcore esp_lcd esp_driver_i2c esp_driver_i2s esp_driver_uart esp_driver_spi esp_driver_gpio esp_wifi
                                esp_netif esp_event nvs_flash esp_timer esp_http_client app_update json mbedtls lwip esp_app_format)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-misleading-indentation)
