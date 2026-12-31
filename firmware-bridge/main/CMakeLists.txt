idf_component_register(SRCS "bridge_main.c" "bt_app_core.c" "bridge_audio.c"
                       INCLUDE_DIRS "."
                       REQUIRES orbproto bt nvs_flash esp_driver_uart esp_driver_gpio)
