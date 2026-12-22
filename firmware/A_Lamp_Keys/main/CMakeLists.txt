idf_component_register(SRCS "main.c" "lamp.c" "selftest.c"
    INCLUDE_DIRS "."
    PRIV_REQUIRES esp_wifi esp_netif esp_event esp_system esp_timer nvs_flash
                  freertos log esp_driver_gpio lwip)
