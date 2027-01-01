idf_component_register(
    SRCS "launcher.c" "ui.c" "board.c" "wifi.c" "lock.c" "wallpaper_img.c" "prefs.c" "ble.c" "update.c" "crash.c" "phone.c" "ancs_parse.c" "fonts.c"
         "fonts/knob_latin_14.c" "fonts/knob_latin_16.c" "fonts/knob_latin_20.c"
         "fonts/knob_latin_28.c" "fonts/knob_latin_40.c"
    INCLUDE_DIRS "include"
    REQUIRES lvgl esp_lvgl_port esp_wifi esp_netif esp_event nvs_flash
    PRIV_REQUIRES bt esp_lcd esp_lcd_st77916 esp_driver_i2c esp_driver_ledc
                  esp_driver_spi esp_driver_gpio esp_adc esp_timer
                  app_update esp_app_format esp_http_server esp_http_client
                  esp_https_ota mbedtls mdns
)

# crash.c records panics before the normal handler runs
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
