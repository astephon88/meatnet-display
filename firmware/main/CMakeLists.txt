idf_component_register(SRCS "app_main.cpp" "wifi.cpp" "eth.cpp" "battery.cpp" "reset_log.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES esp_adc nvs_flash esp_wifi esp_eth esp_driver_spi esp_driver_gpio app_update esp_netif esp_event esp_coex esp_timer json bt radio core settings web captive screen peripheral)
# reset_log.cpp notes a crash in RTC memory before the panic handler runs.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
