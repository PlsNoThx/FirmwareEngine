# Every app component listed here is linked in; main/apps.c decides the order.
idf_component_register(
    SRCS "main.c" "apps.c"
    INCLUDE_DIRS "."
    REQUIRES knob_app app_sonos app_muninn app_meshtastic app_espresso app_maps app_share app_pebble app_tumble app_settings app_dailytext
)
