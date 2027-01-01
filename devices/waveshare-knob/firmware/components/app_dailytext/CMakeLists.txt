idf_component_register(SRCS "app_dailytext.c" "dtext.c"
                       INCLUDE_DIRS "."
                       REQUIRES knob_app
                       PRIV_REQUIRES esp_partition esp_http_client mbedtls esp_rom nvs_flash lwip esp_netif heap)
