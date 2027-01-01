idf_component_register(
    SRCS "sonos_core.c" "sonos_net.c" "sonos_xml.c" "sonos_plan.c" "sonos_art.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    PRIV_REQUIRES esp_http_client esp-tls mbedtls nvs_flash esp_timer lwip
)
