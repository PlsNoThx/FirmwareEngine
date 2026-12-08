/* app_sonos - placeholder until the real app lands. */
#include "knob_app.h"
#include "knob_ui.h"

#define ACCENT 0xF2A23A

static void enter(lv_obj_t *root)
{
    knob_ui_placeholder(root, LV_SYMBOL_AUDIO, "Sonos", "Coming next: rooms, volume, now playing.", ACCENT);
}

const knob_app_t app_sonos = {
    .id = "sonos",
    .name = "Sonos",
    .icon = LV_SYMBOL_AUDIO,
    .needs = KNOB_NEEDS_WIFI,
    .accent_rgb = ACCENT,
    .enter = enter,
};
