/* app_meshtastic - placeholder until the real app lands. */
#include "knob_app.h"
#include "knob_ui.h"

#define ACCENT 0x67EA94

static void enter(lv_obj_t *root)
{
    knob_ui_placeholder(root, LV_SYMBOL_ENVELOPE, "Mesh", "Meshtastic over Bluetooth: coming soon.", ACCENT);
}

const knob_app_t app_meshtastic = {
    .id = "meshtastic",
    .name = "Mesh",
    .icon = LV_SYMBOL_ENVELOPE,
    .needs = KNOB_NEEDS_BLE,
    .accent_rgb = ACCENT,
    .enter = enter,
};
