idf_component_register(SRCS "main.c" "gateway.c" "selftest.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_wifi esp_netif esp_event esp_system esp_timer nvs_flash
                  freertos log esp_driver_uart lwip)
