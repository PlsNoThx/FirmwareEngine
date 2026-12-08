idf_component_register(
    SRCS "app_muninn.c" "globe.c" "world_data.c"
    INCLUDE_DIRS "."
    REQUIRES knob_app
    PRIV_REQUIRES esp_http_client esp-tls mbedtls json nvs_flash esp_timer lwip)
