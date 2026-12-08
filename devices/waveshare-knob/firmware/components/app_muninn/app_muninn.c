/* app_muninn - placeholder until the real app lands. */
#include "knob_app.h"
#include "knob_ui.h"

#define ACCENT 0x8FB3FF

static void enter(lv_obj_t *root)
{
    knob_ui_placeholder(root, LV_SYMBOL_GPS, "Muninn", "Needs pairing with your Muninn account.", ACCENT);
}

const knob_app_t app_muninn = {
    .id = "muninn",
    .name = "Muninn",
    .icon = LV_SYMBOL_GPS,
    .needs = KNOB_NEEDS_WIFI,
    .accent_rgb = ACCENT,
    .enter = enter,
};
