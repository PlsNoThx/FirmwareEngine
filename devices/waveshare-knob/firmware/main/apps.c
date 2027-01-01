/*
 * apps.c - the apps on the knob, in ring order.
 *
 * To add an app: make components/app_<name>/ exporting `const knob_app_t app_<name>`,
 * add it to REQUIRES in main/CMakeLists.txt, and add one line below.
 */
#include "knob_app.h"

extern const knob_app_t app_maps;
extern const knob_app_t app_sonos;
extern const knob_app_t app_muninn;
extern const knob_app_t app_meshtastic;
extern const knob_app_t app_espresso;
extern const knob_app_t app_share;
extern const knob_app_t app_pebble;
extern const knob_app_t app_tumble;
extern const knob_app_t app_settings;
extern const knob_app_t app_sleep;
extern const knob_app_t app_dailytext;

const knob_app_t *const knob_apps[] = {
    &app_sonos,
    &app_dailytext,
    &app_muninn,
    &app_meshtastic,
    &app_espresso,
    &app_maps,
    &app_share,
    &app_pebble,
    &app_tumble,
    &app_settings,
    &app_sleep,
};

const size_t knob_app_count = sizeof knob_apps / sizeof knob_apps[0];
