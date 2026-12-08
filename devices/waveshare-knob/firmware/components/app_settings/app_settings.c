/*
 * app_settings - device status and brightness.
 * Turn the knob to change brightness; the arc shows it.
 * Tap to set a new combination for the boot lock.
 */
#include <stdio.h>
#include "esp_app_desc.h"
#include "knob_app.h"
#include "knob_ui.h"

#define ACCENT 0xB0B0B0

static lv_obj_t *s_arc, *s_pct, *s_info;
static lv_timer_t *s_timer;

static void refresh_info(lv_timer_t *t)
{
    char buf[160];
    const char *ip = knob_wifi_ip();
    int pct = knob_battery_percent();
    snprintf(buf, sizeof buf, "Wi-Fi: %s\nBattery: %.2f V%s%d%%\nVersion %s",
             ip[0] ? ip : "not connected",
             knob_battery_volts(), pct >= 0 ? ", " : "", pct >= 0 ? pct : 0,
             esp_app_get_description()->version);
    lv_label_set_text(s_info, buf);
}

static void show_brightness(void)
{
    uint8_t b = knob_display_get_brightness();
    lv_arc_set_value(s_arc, b);
    lv_label_set_text_fmt(s_pct, "%u%%", b);
}

static void enter(lv_obj_t *root)
{
    knob_ui_title(root, LV_SYMBOL_SETTINGS "  Settings", ACCENT);

    s_arc = lv_arc_create(root);
    lv_obj_set_size(s_arc, 330, 330);
    lv_obj_center(s_arc);
    lv_arc_set_rotation(s_arc, 315);   /* gap at the top, where the title sits */
    lv_arc_set_bg_angles(s_arc, 0, 270);
    lv_arc_set_range(s_arc, 5, 100);
    lv_obj_remove_flag(s_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(s_arc, 10, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0x262626), LV_PART_MAIN);
    lv_obj_set_style_arc_width(s_arc, 10, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(s_arc, lv_color_hex(0xF5D76E), LV_PART_INDICATOR);
    lv_obj_set_style_opa(s_arc, LV_OPA_TRANSP, LV_PART_KNOB);

    lv_obj_t *lbl = lv_label_create(root);
    lv_label_set_text(lbl, LV_SYMBOL_EYE_OPEN " Brightness");
    lv_obj_set_style_text_color(lbl, lv_color_hex(0x909090), 0);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_align(lbl, LV_ALIGN_CENTER, 0, -70);

    s_pct = lv_label_create(root);
    lv_obj_set_style_text_font(s_pct, &lv_font_montserrat_40, 0);
    lv_obj_align(s_pct, LV_ALIGN_CENTER, 0, -30);

    s_info = lv_label_create(root);
    lv_obj_set_style_text_font(s_info, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_info, lv_color_hex(0xB0B0B0), 0);
    lv_obj_set_style_text_align(s_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_info, LV_ALIGN_CENTER, 0, 50);

    lv_obj_t *tip = lv_label_create(root);
    lv_label_set_text(tip, LV_SYMBOL_EYE_CLOSE " tap: change lock code");
    lv_obj_set_style_text_font(tip, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(tip, lv_color_hex(0x707070), 0);
    lv_obj_align(tip, LV_ALIGN_CENTER, 0, 112);

    knob_wifi_wait_connected(0);   /* so the IP shows up here */
    show_brightness();
    refresh_info(NULL);
    s_timer = lv_timer_create(refresh_info, 2000, NULL);
}

static bool input(const knob_input_t *in)
{
    if (in->kind == KNOB_IN_TAP) {
        knob_haptic_click();
        knob_lock_change_combination();
        return true;
    }
    if (in->kind != KNOB_IN_ROTATE) return false;
    int b = knob_display_get_brightness() + in->delta * 5;
    if (b < 5) b = 5;
    if (b > 100) b = 100;
    knob_display_set_brightness((uint8_t)b);
    knob_haptic_click();
    show_brightness();
    return true;
}

static void leave(void)
{
    lv_timer_delete(s_timer);
    s_timer = NULL;
}

const knob_app_t app_settings = {
    .id = "settings",
    .name = "Settings",
    .icon = LV_SYMBOL_SETTINGS,
    .needs = 0,
    .accent_rgb = ACCENT,
    .enter = enter,
    .input = input,
    .leave = leave,
};
