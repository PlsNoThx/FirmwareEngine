idf_component_register(SRCS "app_pebble.c" "rock.c" INCLUDE_DIRS "." REQUIRES knob_app PRIV_REQUIRES nvs_flash esp_hw_support esp_timer heap)
