idf_component_register(SRCS "app_main.cpp" "wifi.cpp" "eth.cpp" "battery.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES esp_adc nvs_flash esp_wifi esp_eth esp_driver_spi esp_driver_gpio app_update esp_netif esp_event esp_coex esp_timer json bt radio core settings web captive screen peripheral)
