/* app_espresso - placeholder. Plan: wireless display for a GaggiMate-style PID board in the Lelit PL041. */
#include "knob_app.h"
#include "knob_ui.h"

#define ACCENT 0xC08A5B

static void enter(lv_obj_t *root)
{
    knob_ui_placeholder(root, LV_SYMBOL_CHARGE, "Espresso", "Lelit PL041 display. Pairs with the PID board inside the machine.", ACCENT);
}

const knob_app_t app_espresso = {
    .id = "espresso",
    .name = "Espresso",
    .icon = LV_SYMBOL_CHARGE,
    .needs = 0,
    .accent_rgb = ACCENT,
    .enter = enter,
};
